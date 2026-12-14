package dev.ardov.lumosar;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;
import static dev.ardov.lumosar.LightProvider.*;

final class Home implements AutoCloseable {
    static final int PENDING = -2;

    static final class Lamp {
        final Light light;
        int state = UNKNOWN;
        long seen;
        boolean pending, offAccepted;
        int expectedOffMs = 360;

        Lamp(Light light) { this.light = light; }
    }

    private final LightProvider provider;
    private final ScheduledExecutorService io = Executors.newScheduledThreadPool(3);
    volatile Lamp[] lamps;
    volatile boolean active;
    private volatile long lastFrame, warningUntil;
    private volatile boolean unavailable;

    Home(LightProvider provider) {
        this.provider = provider;
        io.execute(this::discover);
    }

    public void close() { io.shutdownNow(); }

    private static long now() { return TimeUnit.NANOSECONDS.toMillis(System.nanoTime()); }

    private void discover() {
        List<Light> found;
        try {
            found = provider.discover();
            if (found.isEmpty()) throw new IllegalStateException("No lights");
        } catch (Exception e) {
            unavailable = true;
            if (!io.isShutdown()) io.schedule(this::discover, 8, TimeUnit.SECONDS);
            return;
        }
        Lamp[] result = new Lamp[found.size()];
        for (int i = 0; i < result.length; i++) {
            Lamp lamp = new Lamp(found.get(i));
            result[i] = lamp;
            io.scheduleWithFixedDelay(() -> poll(lamp), i * 180L, 6500, TimeUnit.MILLISECONDS);
        }
        lamps = result;
        unavailable = false;
    }

    private void poll(Lamp lamp) {
        long before;
        synchronized (this) {
            if (lamp.pending || (lamp.seen != 0 && (!active || now() - lastFrame >= 8000))) return;
            before = lamp.seen;
        }
        int state;
        try {
            state = provider.read(lamp.light.id());
        } catch (Exception e) {
            state = UNKNOWN;
        }
        synchronized (this) {
            // Ignore stale reads that overlap a command.
            if (!lamp.pending && before == lamp.seen) {
                lamp.state = state;
                lamp.seen = now();
            }
        }
    }

    synchronized int state(int i) {
        Lamp lamp = lamps[i];
        if (lamp.pending) return PENDING;
        return now() - lamp.seen < 16000 ? lamp.state : UNKNOWN;
    }

    // Return the estimated delay in ms, 0 to release the orb, or -1 on failure.
    synchronized int pullSignal(int i) {
        if (!active) return -1;
        Lamp lamp = lamps[i];
        if (lamp.pending) return lamp.offAccepted ? 0 : lamp.expectedOffMs;
        return lamp.state == OFF ? 0 : -1;
    }

    synchronized void change(int[] indices, int rgb) {
        if (!active) return;
        List<Lamp> group = new ArrayList<>();
        for (int i : indices) {
            Lamp lamp = lamps[i];
            if (state(i) < 0 || (rgb == OFF && lamp.state == OFF)) continue;
            lamp.pending = true;
            lamp.offAccepted = false;
            group.add(lamp);
        }
        if (!group.isEmpty()) {
            long started = now();
            io.execute(() -> send(group, rgb, started));
        }
    }

    private void send(List<Lamp> group, int rgb, long started) {
        List<String> ids = new ArrayList<>();
        for (Lamp lamp : group) ids.add(lamp.light.id());
        Set<String> accepted;
        try {
            accepted = provider.apply(ids, rgb);
        } catch (Exception e) {
            accepted = java.util.Collections.emptySet(); // Check the light state even if the reply was lost.
        }
        long ms = now() - started;
        for (Lamp lamp : group) {
            boolean ok = accepted.contains(lamp.light.id());
            if (ok && rgb == OFF) {
                synchronized (this) {
                    lamp.offAccepted = true;
                    lamp.expectedOffMs = (3 * lamp.expectedOffMs + (int)Math.max(120, Math.min(800, ms))) / 4;
                }
            }
            if (!io.isShutdown()) io.execute(() -> verify(lamp, rgb, ok));
        }
    }

    static boolean matches(Light light, int actual, int wanted) {
        if (actual < 0 || (actual == OFF) != (wanted == OFF)) return false;
        if (wanted == OFF || !light.colorable()) return true;
        for (int shift = 0; shift <= 16; shift += 8)
            if (Math.abs(((actual >> shift) & 255) - ((wanted >> shift) & 255)) > 42) return false;
        return true;
    }

    private void verify(Lamp lamp, int rgb, boolean accepted) {
        int actual = UNKNOWN;
        try {
            for (int n = 1; n <= 3; n++) {
                Thread.sleep(350L * n);
                actual = provider.read(lamp.light.id());
                if (matches(lamp.light, actual, rgb)) break;
            }
        } catch (Exception e) {
            actual = UNKNOWN;
        }
        synchronized (this) {
            lamp.state = actual;
            lamp.seen = now();
            if (!accepted || !matches(lamp.light, actual, rgb)) warningUntil = lamp.seen + 4000;
            lamp.pending = false;
        }
    }

    int notice() {
        lastFrame = now();
        if (unavailable) return 2;
        return lastFrame < warningUntil ? 1 : 0;
    }
}
