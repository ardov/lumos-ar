# Lumos AR

Move light between lamps with your hands on Meta Quest 3. Place a marker on each lamp, pull light into your palm, then send it to another lamp.

![A hand pulls purple light from a floor lamp and throws it into a lamp above the sofa.](docs/light-transfer.gif)

The clip shows real lamps. This demo runs offline with three simulated lights. To control your own lamps, [connect a light provider](#connect-your-own-lights).

## Build and run

On macOS or Linux, install the following tools.

- JDK 17 or 21
- Android SDK Platform 35, Build Tools 35.0.0 and Platform Tools
- Android NDK 27.3.13750724 and CMake 3.22.1

Set `JAVA_HOME` and `ANDROID_HOME`. Add `adb` to your `PATH`. The first build needs internet access to download dependencies.

Enable developer mode and hand tracking on your Quest 3. Connect the headset by USB and allow USB debugging. Run this command from the project directory to build, install and start the app.

```sh
./install.sh
```

You can also run each step separately.

```sh
./build.sh
adb -d install -r app/build/outputs/apk/debug/app-debug.apk
adb -d shell am start -n dev.ardov.lumosar/.MainActivity
```

To open the app again, go to **Library → Unknown Sources → Lumos AR**. The app uses passthrough and boundaryless mode. Use a clear, well-lit space.

## Choose your main hand

Your right hand controls the light by default. Your other hand opens the palette.

Pinch and release twice with **either hand** to enter or leave placement mode. The hand that made the double pinch now opens the palette. The other hand controls the light and moves markers. The app saves this choice on the headset.

To switch hands and stay in the same mode, toggle placement twice with the same hand. Pinch away from markers and colors. For left-handed use, double-pinch with your right hand and scoop to the left. The steps below assume right-handed use.

## Move light between two lamps

1. **Enter placement mode.** Pinch and release twice with your left thumb and index finger. Three lamp labels appear.
2. **Place the lamps.** Point your right hand at *Floor lamp*. Pinch, move the marker and release. A ring shows that the app saved the position. Repeat for *Desk lamp*. Double-pinch with your left hand to hide the markers.
3. **Take the light.** Look at *Floor lamp* and reach toward it with your open right hand. When you see an arc, move your hand slightly to the right and turn your palm up. An orb appears above your palm.
4. **Send the light.** Close your right hand into a fist. Aim at *Desk lamp*. When the arc points to it, open your hand.
5. **Check the result.** Enter placement mode again. A solid dot means the lamp is on. An empty ring means it is off.

The headset saves lamp positions as local spatial anchors. Simulated lights reset to their initial colors and power states when the app restarts.

## Change the color

Turn your left palm toward you to open the palette. Move your hand in a circle to spin it. Pinch a color with your right hand, then send it to a lamp.

To apply the color to all placed RGB lamps, hold the orb above your right palm. Pinch it with your left hand and move your hands about 50 cm apart until the orb bursts. Start with an empty palm to turn off all placed lamps. Both gestures skip hidden and unavailable lamps. Release the pinch early to cancel.

## Build settings

Edit [native/config.h](native/config.h) and rebuild the app.

| Setting | Default | Effect |
| --- | --- | --- |
| `dominantHand` | `HandSide::Right` | Sets the main hand until the first double pinch. Saved choices take priority. |
| `stretchDistance` | `0.48` | Distance in meters for a burst. |
| `paletteScale` | `1.0` | Scales the color orbs, their spacing and their selection areas. |
| `aimTolerance` | `1.0` | Increase to allow a wider palm angle when aiming. |
| `paletteColors` | Nine RGB values | Use `0xRRGGBB`. Zero means off. |
| `soundEnabled` | `true` | Enables the stretch and burst sounds. |

## How it works

The app uses OpenXR and OpenGL ES in C++17. Java connects the XR code to the light provider.

As you turn your wrist, particles move toward your palm. The app sends an off command when your palm faces up. The last particles travel to your hand when the provider confirms the command. The app then reads the lamp state. If the reply is lost, an off state also triggers the final animation. The simulated provider waits 360 ms before it replies.

| Code | Purpose |
| --- | --- |
| [Frame loop](native/lumos_ar.cpp) | Read hand poses and draw each frame. |
| [Gestures](native/gesture.h) and [palette](native/fireflies.h) | Select lamps, pick colors and move the orb. |
| [Placement](native/editor.h) and [anchors](native/anchors.h) | Place lamps and restore their positions. |
| [Hand mask](native/hand_mask.h) and [renderer](native/draw.h) | Draw the light effects and hide parts behind the hands. |
| [Audio](native/stretch_audio.h) | Change the pitch as the orb stretches. |
| [Light control](app/src/main/java/dev/ardov/lumosar/Home.java) | Send commands, check replies and read lamp states. |

## Connect your own lights

Implement [LightProvider](app/src/main/java/dev/ardov/lumosar/LightProvider.java). Use [DemoLights](app/src/main/java/dev/ardov/lumosar/DemoLights.java) as an example. In [MainActivity](app/src/main/java/dev/ardov/lumosar/MainActivity.java), replace `new DemoLights()` with your provider.

| Method | What to return |
| --- | --- |
| `discover()` | A list of lamps. Each lamp needs a stable, unique ID, a name and a flag for color support. The list stays fixed for the session. |
| `read(id)` | `UNKNOWN` if unavailable, `OFF` if off, or a positive `0xRRGGBB` value if on. Use `WHITE` for a lamp that only supports on and off. |
| `apply(ids, rgb)` | The IDs of lamps for which the provider confirmed the command. Use zero to turn lamps off. A positive value turns them on and sets the color where supported. |

Calls can run in parallel on background threads. For a network provider, add the Android `INTERNET` permission, use HTTPS and set request timeouts. Keep credentials out of the source code.

For example, a [Home Assistant REST API](https://developers.home-assistant.io/docs/api/rest/) provider could use these requests.

- List lamps with `GET /api/states` and keep entities whose IDs start with `light.`.
- Read a lamp with `GET /api/states/<entity_id>`.
- Send commands with `POST /api/services/light/turn_on` and `POST /api/services/light/turn_off`.

The project includes only the simulated provider.

## Run tests

Run `./tests/check.sh` on a computer with a C++17 compiler and JDK 17 or 21. The tests use simulated hand poses and lights. They check gestures, placement, hand masks, group commands and how the app handles delayed or missing replies.

## License

Lumos AR is available under the [MIT License](LICENSE).
