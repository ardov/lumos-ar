package dev.ardov.lumosar;

import java.util.List;
import java.util.Set;

/** Calls can run at the same time on different background threads. */
public interface LightProvider {
    int UNKNOWN = -1, OFF = 0, WHITE = 0xffda99;

    /** Keep each ID stable so the app can restore the light's position. */
    record Light(String id, String name, boolean colorable) {}

    List<Light> discover() throws Exception;

    /** Return UNKNOWN, OFF or a positive RGB value. Use WHITE for an on/off light that is on. */
    int read(String id) throws Exception;

    /** Use 0 for off and a positive RGB value for on. Set the color if supported.
     * Return only the IDs that the provider confirmed. Home checks each light again. */
    Set<String> apply(List<String> ids, int rgb) throws Exception;
}
