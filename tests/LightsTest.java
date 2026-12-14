package dev.ardov.lumosar;

import java.io.IOException;
import java.util.List;
import java.util.Set;
import java.util.concurrent.CountDownLatch;
import java.util.function.BooleanSupplier;
import static dev.ardov.lumosar.LightProvider.*;

public class LightsTest {
    private static void await(BooleanSupplier condition) throws Exception {
        long start = System.nanoTime();
        while (!condition.getAsBoolean()) {
            if (System.nanoTime() - start > 4_000_000_000L) throw new AssertionError("Timed out");
            Thread.sleep(10);
        }
    }

    private static void demo() throws Exception {
        try (Home home = new Home(new DemoLights())) {
            home.active = true;
            await(() -> home.lamps != null && home.state(0) > 0 && home.state(1) == OFF && home.state(2) == WHITE);
            home.change(new int[]{0, 2}, OFF);
            await(() -> home.state(0) == OFF && home.state(2) == OFF);
            home.change(new int[]{0, 1, 2}, 0x2266ff);
            await(() -> home.state(0) == 0x2266ff && home.state(1) == 0x2266ff && home.state(2) == WHITE);
            assert home.notice() == 0;
            home.active = false;
            home.change(new int[]{0}, OFF);
            assert home.state(0) == 0x2266ff;
        }
    }

    private static final class TestLights implements LightProvider {
        final CountDownLatch reply = new CountDownLatch(1);
        final CountDownLatch verify = new CountDownLatch(1);
        volatile boolean sent;
        boolean loseReply;

        public List<Light> discover() { return List.of(new Light("a", "Test", true)); }

        public int read(String id) throws InterruptedException {
            if (!sent) return WHITE;
            verify.await();
            return OFF;
        }

        public Set<String> apply(List<String> ids, int rgb) throws Exception {
            sent = true;
            reply.await();
            if (loseReply) throw new IOException("No reply");
            return Set.copyOf(ids);
        }
    }

    private static void release(boolean loseReply) throws Exception {
        TestLights lights = new TestLights();
        lights.loseReply = loseReply;
        try (Home home = new Home(lights)) {
            home.active = true;
            await(() -> home.lamps != null && home.state(0) == WHITE);
            home.change(new int[]{0}, OFF);
            assert home.pullSignal(0) > 0;
            lights.reply.countDown();
            if (!loseReply) {
                await(() -> home.pullSignal(0) == 0);
                assert home.state(0) == Home.PENDING;
            }
            lights.verify.countDown();
            await(() -> home.state(0) == OFF);
            assert home.pullSignal(0) == 0;
            assert home.notice() == (loseReply ? 1 : 0);
        }
    }

    public static void main(String[] args) throws Exception {
        demo();
        release(false);
        release(true);
        System.out.println("Light provider and release timing passed");
    }
}
