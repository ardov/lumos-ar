#include <jni.h>
#include <android/log.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

void check(XrResult result, const char* operation) {
    if (XR_FAILED(result))
        throw std::runtime_error(std::string(operation) + " (" + std::to_string(result) + ")");
}
#define XR(expr) check((expr), #expr)
template <class T> T extension(XrInstance instance, const char* name) {
    PFN_xrVoidFunction function = nullptr;
    XR(xrGetInstanceProcAddr(instance, name, &function));
    return reinterpret_cast<T>(function);
}
const XrPosef identity = {{0, 0, 0, 1}, {0, 0, 0}};
#include "gesture.h"
#include "stretch_audio.h"
#define FN(name) extension<PFN_##name>(instance, #name)
#define LOG_ERROR(...) __android_log_print(ANDROID_LOG_ERROR, "Lumos AR", __VA_ARGS__)
V pos(XrPosef p) {
    return {p.position.x, p.position.y, p.position.z};
}
V rotate(XrPosef pose, V v) {
    auto q = pose.orientation;
    V axis{q.x, q.y, q.z};
    return v + axis.cross(v * q.w + axis.cross(v)) * 2;
}
#include "draw.h"
#include "anchors.h"
#include "editor.h"

struct LumosAR {
    JNIEnv* env;
    jobject activity;
    jclass type;
    jfieldID closing;
    jmethodID count, state, pullSignal, name, notice, anchor, save, change, colorable, label, hidden,
        setHidden, savePrimaryRight;
    XrInstance instance{};
    XrSystemId system{};
    XrSession session{};
    XrSpace local{}, view{};
    XrPassthroughFB pass{};
    XrPassthroughLayerFB layer{};
    XrHandTrackerEXT trackers[2]{};
    PFN_xrLocateHandJointsEXT locateJoints{};
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface pbuffer = EGL_NO_SURFACE;
    struct Eye {
        XrSwapchain chain{};
        int w, h;
        std::vector<XrSwapchainImageOpenGLESKHR> images;
    } eyes[2];
    bool active = false, quit = false, focused = false;
    Draw draw;
    Anchors anchors;
    Gesture gesture;
    std::vector<Light> lights;
    std::vector<std::string> names;
    V head, forward, right, up;
    Hands hands;
    float t = 0, lastSync = -1;
    XrTime first = 0;
    bool setup = false;
    Editor editor;
    Pocket pocket;
    ModePinch modePinch;
    int homeStatus = 0;
    int saved = -1;
    float savedAt = -1;
    float errorUntil = 0;
    Flight flight;
    ParticleFlow flow;
    AimArc aimArc;
    float flightSeed = 0;
    Afterglow afterglow;
    StretchAudio sound;
    struct Burst {
        V center;
        float time = -1;
        int color = 0;
        struct End {
            V pos;
            int color;
            float seed;
        };
        std::vector<End> ends;
    } burst;

    LumosAR(JNIEnv* e, jobject a) : env(e), activity(a) {
        type = env->GetObjectClass(a);
        auto primaryRight = env->GetMethodID(type, "primaryRight", "(Z)Z");
        savePrimaryRight = env->GetMethodID(type, "savePrimaryRight", "(Z)V");
        bool rightHanded = env->CallBooleanMethod(a, primaryRight, Config::dominantHand == HandSide::Right);
        hands.dominant = rightHanded ? HandSide::Right : HandSide::Left;
        closing = env->GetFieldID(type, "closing", "Z");
        count = env->GetMethodID(type, "count", "()I");
        pullSignal = env->GetMethodID(type, "pullSignal", "(I)I");
        state = env->GetMethodID(type, "state", "(I)I");
        name = env->GetMethodID(type, "name", "(I)Ljava/lang/String;");
        notice = env->GetMethodID(type, "notice", "()I");
        anchor = env->GetMethodID(type, "anchor", "(I)Ljava/lang/String;");
        save = env->GetMethodID(type, "save", "(ILjava/lang/String;)Z");
        change = env->GetMethodID(type, "change", "([II)V");
        colorable = env->GetMethodID(type, "colorable", "(I)Z");
        hidden = env->GetMethodID(type, "hidden", "(I)Z");
        setHidden = env->GetMethodID(type, "setHidden", "(IZ)V");
        label = env->GetMethodID(type, "label", "(Ljava/lang/String;Z)Landroid/graphics/Bitmap;");
    }
    ~LumosAR() {
        if (session)
            xrDestroySession(session);
        if (instance)
            xrDestroyInstance(instance);
        if (display != EGL_NO_DISPLAY) {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (context != EGL_NO_CONTEXT)
                eglDestroyContext(display, context);
            if (pbuffer != EGL_NO_SURFACE)
                eglDestroySurface(display, pbuffer);
            eglTerminate(display);
        }
    }
    void init() {
        JavaVM* vm = nullptr;
        env->GetJavaVM(&vm);
        XrLoaderInitInfoAndroidKHR loader{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
        loader.applicationVM = vm;
        loader.applicationContext = activity;
        XR(extension<PFN_xrInitializeLoaderKHR>(XR_NULL_HANDLE, "xrInitializeLoaderKHR")(
            reinterpret_cast<XrLoaderInitInfoBaseHeaderKHR*>(&loader)));
        XrInstanceCreateInfoAndroidKHR android{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
        android.applicationVM = vm;
        android.applicationActivity = activity;
        const char* exts[] = {
            "XR_KHR_android_create_instance", "XR_KHR_opengl_es_enable",   "XR_EXT_hand_tracking",
            "XR_FB_hand_tracking_aim",        "XR_FB_passthrough",         "XR_FB_spatial_entity",
            "XR_FB_spatial_entity_storage",   "XR_FB_spatial_entity_query"};
        XrInstanceCreateInfo app{XR_TYPE_INSTANCE_CREATE_INFO, &android};
        std::snprintf(app.applicationInfo.applicationName, XR_MAX_APPLICATION_NAME_SIZE, "Lumos AR");
        app.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
        app.enabledExtensionCount = sizeof(exts) / sizeof(exts[0]);
        app.enabledExtensionNames = exts;
        XR(xrCreateInstance(&app, &instance));
        XrSystemGetInfo sys{XR_TYPE_SYSTEM_GET_INFO};
        sys.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        XR(xrGetSystem(instance, &sys, &system));
        XrGraphicsRequirementsOpenGLESKHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
        XR(extension<PFN_xrGetOpenGLESGraphicsRequirementsKHR>(
            instance, "xrGetOpenGLESGraphicsRequirementsKHR")(instance, system, &req));

        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (!eglInitialize(display, nullptr, nullptr))
            throw std::runtime_error("eglInitialize");
        EGLint attrs[] = {EGL_RENDERABLE_TYPE,
                          EGL_OPENGL_ES3_BIT,
                          EGL_SURFACE_TYPE,
                          EGL_PBUFFER_BIT | EGL_WINDOW_BIT,
                          EGL_RED_SIZE,
                          8,
                          EGL_GREEN_SIZE,
                          8,
                          EGL_BLUE_SIZE,
                          8,
                          EGL_ALPHA_SIZE,
                          8,
                          EGL_SAMPLES,
                          0,
                          EGL_NONE};
        EGLint count = 0;
        EGLConfig config = nullptr;
        if (!eglChooseConfig(display, attrs, &config, 1, &count) || !count)
            throw std::runtime_error("eglChooseConfig");
        EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE},
               size[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
        pbuffer = eglCreatePbufferSurface(display, config, size);
        if (!eglMakeCurrent(display, pbuffer, pbuffer, context))
            throw std::runtime_error("eglMakeCurrent");
        XrGraphicsBindingOpenGLESAndroidKHR gl{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
        gl.display = display;
        gl.config = config;
        gl.context = context;
        XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO, &gl};
        sessionInfo.systemId = system;
        XR(xrCreateSession(instance, &sessionInfo, &session));
        XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        space.poseInReferenceSpace = identity;
        space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        XR(xrCreateReferenceSpace(session, &space, &local));
        space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        XR(xrCreateReferenceSpace(session, &space, &view));
        XrPassthroughCreateInfoFB info{XR_TYPE_PASSTHROUGH_CREATE_INFO_FB};
        info.flags = XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB;
        XR(FN(xrCreatePassthroughFB)(session, &info, &pass));
        XrPassthroughLayerCreateInfoFB li{XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB};
        li.passthrough = pass;
        li.flags = info.flags;
        li.purpose = XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB;
        XR(FN(xrCreatePassthroughLayerFB)(session, &li, &layer));
        locateJoints = FN(xrLocateHandJointsEXT);
        uint32_t n = 0;
        XrViewConfigurationView views[2] = {{XR_TYPE_VIEW_CONFIGURATION_VIEW},
                                            {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
        XR(xrEnumerateViewConfigurationViews(instance, system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2,
                                             &n, views));
        for (int i = 0; i < 2; i++) {
            XrHandTrackerCreateInfoEXT h{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
            h.hand = i ? XR_HAND_RIGHT_EXT : XR_HAND_LEFT_EXT;
            h.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
            XR(FN(xrCreateHandTrackerEXT)(session, &h, &trackers[i]));
            auto& eye = eyes[i];
            XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};
            sc.width = eye.w = views[i].recommendedImageRectWidth;
            sc.height = eye.h = views[i].recommendedImageRectHeight;
            sc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
            sc.format = GL_SRGB8_ALPHA8;
            sc.arraySize = sc.sampleCount = sc.faceCount = sc.mipCount = 1;
            XR(xrCreateSwapchain(session, &sc, &eye.chain));
            XR(xrEnumerateSwapchainImages(eye.chain, 0, &n, nullptr));
            eye.images.resize(n, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
            XR(xrEnumerateSwapchainImages(eye.chain, n, &n, (XrSwapchainImageBaseHeader*)eye.images.data()));
        }
        draw.init();
        anchors.instance = instance;
        anchors.session = session;
        anchors.local = local;
        anchors.remember = [&](int i, std::string id) {
            jstring s = env->NewStringUTF(id.c_str());
            bool ok = env->CallBooleanMethod(activity, save, i, s);
            env->DeleteLocalRef(s);
            return ok;
        };
        anchors.done = [&](bool ok) {
            if (ok)
                savedAt = t;
            else {
                saved = -1;
                errorUntil = t + 1.6f;
            }
        };
    }
    void events() {
        for (;;) {
            XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
            auto result = xrPollEvent(instance, &event);
            if (result == XR_EVENT_UNAVAILABLE)
                return;
            check(result, "xrPollEvent");
            anchors.event(event);
            if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
                quit = true;
                return;
            }
            if (event.type != XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
                continue;
            auto state = reinterpret_cast<XrEventDataSessionStateChanged*>(&event)->state;
            focused = state == XR_SESSION_STATE_FOCUSED;
            if (state == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                XR(xrBeginSession(session, &begin));
                active = true;
            }
            if (!focused)
                cancel();
            if (state == XR_SESSION_STATE_STOPPING) {
                XR(xrEndSession(session));
                active = false;
            }
            if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING)
                quit = true;
        }
    }
    void cancel() {
        gesture.reset();
        editor.cancel();
        pocket = {};
        modePinch = {};
        hands.pose[0] = hands.pose[1] = {};
        flight = {};
        burst = {};
        afterglow = {};
        aimArc = {};
        sound.pitch = -1;
    }
    Hand track(int i, XrTime time) {
        XrHandJointsLocateInfoEXT info{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
        info.baseSpace = local;
        info.time = time;
        XrHandJointLocationEXT loc[XR_HAND_JOINT_COUNT_EXT]{};
        XrHandTrackingAimStateFB aim{XR_TYPE_HAND_TRACKING_AIM_STATE_FB};
        XrHandJointLocationsEXT result{XR_TYPE_HAND_JOINT_LOCATIONS_EXT, &aim};
        result.jointCount = XR_HAND_JOINT_COUNT_EXT;
        result.jointLocations = loc;
        if (locateJoints(trackers[i], &info, &result) != XR_SUCCESS || !result.isActive)
            return {};
        V joints[XR_HAND_JOINT_COUNT_EXT]{};
        float radii[XR_HAND_JOINT_COUNT_EXT]{};
        for (int j = 0; j < XR_HAND_JOINT_COUNT_EXT; j++) {
            if (!(loc[j].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT))
                continue;
            joints[j] = pos(loc[j].pose);
            radii[j] = std::clamp(loc[j].radius, .006f, j == 1 ? .032f : .018f);
        }
        if (!radii[0])
            return {};
        if (!(loc[0].locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) ||
            !(loc[0].locationFlags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT))
            return {};
        V normal = rotate(loc[0].pose, {0, -1, 0});
        draw.mask.add(joints, radii, normal);
        if (aim.status & XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB)
            return {};
        for (int j : {5, 7, 10, 15, 20, 22, 25})
            if (!radii[j])
                return {};
        Hand h = recognize(joints, normal, hands.pose[i].pinch);
        if (aim.status & XR_HAND_TRACKING_AIM_VALID_BIT_FB) {
            if ((i != hands.primaryIndex() || setup || !h.fist) &&
                (aim.status & XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB)) {
                h.pinch = true;
                h.fist = false;
            }
            h.ray = rotate(aim.aimPose, {0, 0, -1});
            h.origin = pos(aim.aimPose);
        } else {
            h.ray = (h.tip - head).unit();
            h.origin = h.tip;
        }
        if (hands.pose[i].valid) {
            h.ray = mix(hands.pose[i].ray, h.ray, .26f).unit();
            h.normal = mix(hands.pose[i].normal, h.normal, .42f).unit();
        }
        return h;
    }
    std::string read(jmethodID method, int index) {
        jstring s = (jstring)env->CallObjectMethod(activity, method, index);
        const char* data = env->GetStringUTFChars(s, nullptr);
        std::string result = data;
        env->ReleaseStringUTFChars(s, data);
        env->DeleteLocalRef(s);
        return result;
    }
    void sync() {
        if (t - lastSync < .16f)
            return;
        lastSync = t;
        homeStatus = env->CallIntMethod(activity, notice);
        if (lights.empty()) {
            int n = env->CallIntMethod(activity, count);
            if (!n)
                return;
            lights.resize(n);
            for (int i = 0; i < n; i++) {
                names.push_back(read(name, i));
                lights[i].colorable = env->CallBooleanMethod(activity, colorable, i);
                lights[i].hidden = env->CallBooleanMethod(activity, hidden, i);
                anchors.slots.push_back({read(anchor, i)});
            }
            anchors.restore();
        }
        for (int i = 0; i < (int)lights.size(); i++)
            lights[i].rgb = env->CallIntMethod(activity, state, i);
    }
    void statusIcon(Draw::Icon icon) {
        draw.icon(head + forward * .83f - up * .23f, head, .031f, icon,
                  icon == Draw::Pending ? 0x8dffde : 0xff9a67);
    }
    void store(int i, bool value) {
        lights[i].hidden = value;
        env->CallVoidMethod(activity, setHidden, i, value);
        saved = value ? -1 : i;
        savedAt = t;
        pocket = {};
        editor.cancel();
    }
    void drawPocket() {
        for (int i = 0; i < (int)pocket.slots.size(); i++) {
            auto slot = pocket.slots[i];
            bool hot = i == pocket.hover;
            bool empty = slot.lamp < 0;
            V p = slot.pos;
            auto axes = facing(p, head);
            draw.quad(p, axes.right * .032f, axes.up * .032f, 0x102033, .82f, 3);
            draw.quad(p, axes.right * .033f, axes.up * .033f,
                      hot     ? 0xffffff
                      : empty ? 0x8dffde
                              : 0x9cadc9,
                      hot ? 1 : .75f, 2);
            if (empty) {
                for (auto axis : {axes.up, axes.right})
                    draw.quad(p, axis * .012f, axes.normal.cross(axis) * .0018f, 0x8dffde, 1, 0);
            } else {
                int rgb = lights[slot.lamp].rgb;
                draw.firefly(p, .011f, rgb > 0 ? rgb : 0xcddfff, 1, i, false);
                if (hot) {
                    int kind = draw.caption(env, activity, label, names[slot.lamp], true);
                    draw.quad(p + axes.up * .046f, axes.right * .074f, axes.up * .016f, 0xffffff, 1, kind);
                }
            }
        }
    }
    void edit(XrTime time) {
        const Hand& hand = hands.primary();
        bool dragging = editor.grab >= 0;
        bool wasOver = dragging && pocket.hover >= 0;
        int restore = pocket.step(hand, hands.secondary(), head, lights, dragging, hands.mirror());
        bool over = dragging && pocket.hover >= 0;
        if (restore >= 0 && anchors.pending < 0) {
            modePinch = {};
            store(restore, false);
        } else if (wasOver && !over && (!hand.pinch || pocket.slots.empty()))
            editor.cancel();
        else if (over && !hand.pinch)
            store(editor.grab, true);
        else {
            int drop =
                editor.step(t, hand, head, lights, anchors.pending >= 0 || (!dragging && pocket.hover >= 0));
            if (drop >= 0) {
                saved = drop;
                anchors.place(drop, editor.preview, time);
            }
        }
        for (int i = 0; i < (int)lights.size(); i++) {
            auto& lamp = lights[i];
            if (lamp.hidden)
                continue;
            bool grabbed = editor.grab == i;
            bool pending = anchors.pending == i;
            bool hot = editor.hover == i || grabbed;
            bool fresh = saved == i && t - savedAt < .6f;
            V p = grabbed || pending ? editor.preview : editor.point(i, lights);
            if (grabbed && over)
                p = pocket.slots[pocket.hover].pos;
            Nameplate plate(p, head);
            float scale = plate.scale;
            float alpha = editor.grab >= 0 && !grabbed ? .28f : 1;
            int color = lamp.rgb > 0 ? lamp.rgb : lamp.rgb == -1 ? 0xff796d : 0xcddfff;
            if (lamp.rgb > 0)
                draw.firefly(p, .012f * scale, color, alpha, i, false);
            if (pending || lamp.rgb == -2)
                draw.icon(p, head, .024f * scale, Draw::Pending, 0x95ffe1);
            else if (lamp.rgb == -1)
                draw.icon(p, head, .024f * scale, Draw::Offline, 0xff9268);
            else
                draw.sprite(p, (hot ? .036f : .025f) * scale, hot ? 0x8dffde : color, alpha, 2);
            if (fresh) {
                float k = (t - savedAt) / .6f;
                draw.sprite(p, (.026f + .046f * k) * scale, 0x95ffe1, 1 - k, 2);
            }
            int kind = draw.caption(env, activity, label, names[i], hot || fresh);
            draw.quad(plate.center, plate.axes.right * (.119f * scale), plate.axes.up * (.026f * scale),
                      0xffffff, alpha, kind);
            if (hot && hand.valid && !over) {
                draw.rayA = hand.tip;
                draw.rayB = p;
                draw.line(hand.tip, p, .002f, 0x89ffdb, grabbed ? .76f : .46f, 6);
            }
        }
        if (pocket.hover < 0 && hand.valid && editor.hover < 0 && editor.grab < 0 && anchors.pending < 0) {
            V cursor = hand.origin + hand.ray * .38f;
            draw.rayA = hand.tip;
            draw.rayB = cursor + hand.ray * .12f;
            draw.line(hand.tip, cursor, .0015f, 0xa7ffeb, .48f, 6);
            draw.sprite(cursor, .009f, 0x94ffde);
        }
        drawPocket();
    }
    void sendColor(const std::vector<jint>& targets, int color) {
        auto indices = env->NewIntArray(targets.size());
        env->SetIntArrayRegion(indices, 0, targets.size(), targets.data());
        env->CallVoidMethod(activity, change, indices, color);
        env->DeleteLocalRef(indices);
        for (int i : targets)
            lights[i].rgb = -2;
    }
    void play() {
        const auto& primary = hands.primary();
        V launch = gesture.held ? gesture.orb.pos : primary.pos;
        if (flight.waiting() && flight.failedAt < 0) {
            int ms = env->CallIntMethod(activity, pullSignal, flight.index);
            flight.signal(t, ms);
        }
        if (flight.failedAt >= 0 && t - flight.failedAt >= .16f) {
            gesture.reset();
            flight = {};
        }
        V velocity = gesture.orb.velocity;
        Action cmd = gesture.step(t, hands, head, forward, lights, flight.receiving(t));
        if (primary.pinch && gesture.pickedAt == t)
            modePinch = {};
        if (cmd.index == Action::Shed)
            afterglow = {cmd.origin, velocity, cmd.value, t, t};
        if (afterglow.color && t - afterglow.start < .6f) {
            float strength = afterglow.step(t, primary);
            draw.firefly(afterglow.position, .021f * sqrtf(strength), afterglow.color, strength, 1.2f);
        }
        if (gesture.palette.nearby || !primary.valid)
            aimArc = {};
        if (flight.receiving(t) && !gesture.held)
            flight = {};
        auto& palette = gesture.palette;
        for (int i = 0; i < paletteSize; i++) {
            float glow = palette.glow[i];
            if (glow < .002f)
                continue;
            float radius = .012f * Config::paletteScale * palette.scale[i] * (1 + .45f * palette.focus[i]);
            draw.firefly(palette.position[i], radius, colors[i], glow, i * 2.39f);
            if (palette.focus[i] > .02f)
                draw.sprite(palette.position[i], .028f * Config::paletteScale, 0xffffff, palette.focus[i], 2);
        }
        auto& stretch = gesture.stretch;
        sound.pitch = stretch.active && (!stretch.absorbing || stretch.tension > 0) ? stretch.tension : -1;
        if (stretch.active) {
            modePinch = {};
            aimArc = {};
            if (stretch.absorbing) {
                if (stretch.tension <= 0)
                    return;
                float reach = smooth(stretch.tension / .35f);
                for (int i = 0; i < (int)lights.size(); ++i) {
                    const auto& lamp = lights[i];
                    if (Stretch::lit(lamp))
                        draw.arc(lamp.pos, stretch.center, lamp.rgb, t, stretch.started + i * 2.4f, -1,
                                 .2f + .8f * stretch.tension, 1 - reach, -1, {}, reach);
                }
            }
            draw.stretched(stretch, stretch.origin, stretch.absorbing ? blackHole : gesture.held);
            return;
        }
        if (cmd.index == Action::Burst) {
            burst = {cmd.origin, t, cmd.value, {}};
            bool absorb = cmd.value == blackHole;
            std::vector<jint> targets;
            for (int i = 0; i < (int)lights.size(); i++) {
                if (!(absorb ? Stretch::lit(lights[i]) : Stretch::eligible(lights[i])))
                    continue;
                targets.push_back(i);
                burst.ends.push_back({lights[i].pos, lights[i].rgb, cmd.seed + i * 2.4f});
            }
            sendColor(targets, absorb ? 0 : cmd.value);
            sound.pop = true;
            flight = {};
        } else if (cmd.index >= 0) {
            auto& lamp = lights[cmd.index];
            flightSeed = aimArc.seed;
            flight = {t, cmd.value ? launch : lamp.pos, cmd.value ? cmd.value : lamp.rgb, cmd.index,
                      cmd.value != 0};
            sendColor({cmd.index}, cmd.value);
            if (!flight.giving)
                flight.tension = 1;
        }
        gesture.gather(t, primary, head, flight);
        auto& orb = gesture.orb;
        auto& gathering = orb.gathering;
        float strength = flight.waiting() ? 1 : gesture.attraction;
        float dust = flow.advance(t, strength);
        float wave = (t - burst.time) / .52f;
        if (wave < 1.45f && burst.color) {
            bool absorb = burst.color == blackHole;
            for (const auto& end : burst.ends) {
                if (absorb) {
                    draw.arc(end.pos, burst.center, end.color, t, end.seed, wave);
                } else {
                    draw.arc(burst.center, end.pos, burst.color, t, end.seed, wave);
                    if (wave > 1)
                        draw.sprite(end.pos, .025f + .23f * (wave - 1), burst.color,
                                    1 - smooth((wave - 1) / .4f), 2);
                }
            }
            if (absorb) {
                float collapse = smooth((wave - .76f) / .33f);
                draw.firefly(burst.center, .15f * (1 - collapse), blackHole, 1 - collapse, 0);
            } else {
                float k = smooth(wave / .41f);
                draw.pollen(burst.center, .15f * (1 - k), burst.color, 1 - k, 1.2f);
                draw.sprite(burst.center, .16f + .15f * k, burst.color, 1 - k, 2);
                draw.scatter(burst.center, burst.color, wave / 1.45f);
            }
        }
        draw.pullIntoOrb = smooth(gathering.glow / .18f);
        V palm = mix(primary.pos, orb.pos, draw.pullIntoOrb);
        float u = flight.progress(t);
        bool flying = u < 1.32f && flight.index >= 0;
        if (flying && (flight.giving || primary.valid)) {
            V end = flight.giving ? lights[flight.index].pos : palm;
            float fade = flight.failedAt < 0 ? 0 : smooth((t - flight.failedAt) / .16f);
            if (!flight.giving && u >= 0 && u < 1)
                draw.arc(flight.start, end, flight.color, t, flightSeed, -1, 1 - u, smooth(u), dust,
                         primary.normal, 1, t - gesture.since);
            draw.arc(flight.start, end, flight.color, t, flightSeed, u, flight.tension, fade, dust,
                     flight.giving ? V{} : primary.normal, flight.waiting() ? aimArc.growth(t) : 1,
                     t - gesture.since);
        }
        if (!primary.valid)
            return;
        if (!flying && gesture.target >= 0 && lights[gesture.target].placed) {
            auto& lamp = lights[gesture.target];
            bool giving = gesture.phase == Gesture::Armed;
            aimArc.step(t, gesture.target, lamp.pos, giving ? gesture.held : lamp.rgb, giving);
            draw.arc(giving ? primary.pos : aimArc.end, giving ? aimArc.end : palm, aimArc.color, t,
                     aimArc.seed, -1, gesture.attraction, 0, dust, giving ? V{} : primary.normal,
                     aimArc.growth(t));
        } else if (!flying && aimArc.target >= 0 && t - aimArc.last < .10f &&
                   (gesture.phase == Gesture::Idle || gesture.phase == Gesture::Armed) &&
                   aimArc.giving == (gesture.phase == Gesture::Armed)) {
            draw.arc(aimArc.giving ? primary.pos : aimArc.end, aimArc.giving ? aimArc.end : palm,
                     aimArc.color, t, aimArc.seed, -1, 0, smooth((t - aimArc.last) / .10f), -1,
                     aimArc.giving ? V{} : primary.normal, aimArc.growth(aimArc.last));
        }
        if (!gathering.color && (!gesture.held || flight.waiting()))
            return;
        int color = gesture.held ? gesture.held : gathering.color;
        float open = smooth(orb.openness);
        float catchUp = smooth((t - gesture.pickedAt) / .155f);
        float visible = orb.visibility();
        float scale = gathering.color ? gathering.core : 1.f;
        if (gathering.color && scale < 1)
            draw.palmGlow(palm, color, gathering.glow, visible * (1 - smooth(scale)));
        if (visible > .01f && scale > 0) {
            V p = gathering.color ? palm : mix(gesture.pickedFrom, orb.pos, catchUp);
            float radius = (.009f + .012f * open) * scale;
            draw.firefly(p, radius, color, smooth(scale / .45f) * visible, 1.2f, open > .38f);
        }
        // Keep a faint glow visible through the closed fist.
        V spill = primary.pos + primary.knuckles * .023f + (head - primary.pos).unit() * .041f;
        float lit = gathering.color ? gathering.glow : 1.f;
        draw.sphere(spill, .067f, color, lit * catchUp * (1 - visible) * (.33f + .035f * sinf(t * 5)), 8);
    }
    void update(XrTime time, XrPosef pose) {
        if (!first)
            first = time;
        float now = float((time - first) * 1e-9);
        if (now - t > .18f)
            cancel();
        t = now;
        draw.begin();
        draw.time = t;
        head = pos(pose);
        forward = rotate(pose, {0, 0, -1});
        draw.right = right = rotate(pose, {1, 0, 0});
        draw.up = up = rotate(pose, {0, 1, 0});
        sync();
        if (lights.empty()) {
            statusIcon(homeStatus ? Draw::Offline : Draw::Pending);
            return;
        }
        anchors.locate(time, lights);
        if (!focused)
            return;
        for (int i = 0; i < 2; i++)
            hands.pose[i] = track(i, time);
        bool busy = gesture.stretch.active || editor.grab >= 0 || anchors.pending >= 0;
        if (modePinch.step(t, hands, busy)) {
            env->CallVoidMethod(activity, savePrimaryRight, hands.dominant == HandSide::Right);
            setup = !setup;
            gesture.reset();
            editor.cancel();
            pocket = {};
            flight = {};
            burst = {};
            afterglow = {};
            aimArc = {};
            sound.pitch = -1;
            errorUntil = 0;
            if (setup) {
                auto axes = facing(head + forward, head);
                editor.open(head, forward, axes.right, axes.up, lights.size());
            }
        }
        if (setup)
            edit(time);
        else
            play();
        if (homeStatus == 2)
            statusIcon(Draw::Offline);
        else if (homeStatus == 1 || t < errorUntil)
            statusIcon(Draw::Warning);
    }
    void frame() {
        XrFrameState fs{XR_TYPE_FRAME_STATE};
        XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
        XR(xrWaitFrame(session, &wait, &fs));
        XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
        XR(xrBeginFrame(session, &begin));
        XrCompositionLayerPassthroughFB background{XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB};
        background.layerHandle = layer;
        XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        projection.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        projection.space = local;
        XrCompositionLayerProjectionView views[2]{};
        projection.viewCount = 2;
        projection.views = views;
        const XrCompositionLayerBaseHeader* layers[] = {(XrCompositionLayerBaseHeader*)&background,
                                                        (XrCompositionLayerBaseHeader*)&projection};
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
        end.displayTime = fs.predictedDisplayTime;
        end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        end.layers = layers;
        if (fs.shouldRender) {
            end.layerCount = 1;
            XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};
            li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
            li.displayTime = end.displayTime;
            li.space = local;
            XrViewState vs{XR_TYPE_VIEW_STATE};
            XrView v[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
            uint32_t n = 0;
            XR(xrLocateViews(session, &li, &vs, 2, &n, v));
            XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
            XR(xrLocateSpace(view, local, end.displayTime, &loc));
            if (n == 2 && (vs.viewStateFlags & 3) == 3 && (loc.locationFlags & 3) == 3) {
                update(end.displayTime, loc.pose);
                for (int i = 0; i < 2; i++) {
                    auto& eye = eyes[i];
                    uint32_t index;
                    XrSwapchainImageAcquireInfo ac{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
                    XR(xrAcquireSwapchainImage(eye.chain, &ac, &index));
                    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                    wi.timeout = XR_INFINITE_DURATION;
                    XR(xrWaitSwapchainImage(eye.chain, &wi));
                    draw.render(eye.images[index].image, eye.w, eye.h, v[i]);
                    XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                    XR(xrReleaseSwapchainImage(eye.chain, &release));
                    views[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
                    views[i].pose = v[i].pose;
                    views[i].fov = v[i].fov;
                    views[i].subImage = {eye.chain, {{0, 0}, {eye.w, eye.h}}, 0};
                }
                end.layerCount = 2;
            } else
                cancel();
        } else
            cancel();
        XR(xrEndFrame(session, &end));
    }
    void run() {
        init();
        while (!quit && !env->GetBooleanField(activity, closing)) {
            events();
            if (active && !quit)
                frame();
            else
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    }
};

extern "C" JNIEXPORT void JNICALL Java_dev_ardov_lumosar_MainActivity_runXR(JNIEnv* env, jobject activity) {
    std::string error;
    try {
        LumosAR app(env, activity);
        app.run();
    } catch (const std::exception& e) {
        error = e.what();
    }
    auto ended = env->GetMethodID(env->GetObjectClass(activity), "ended", "(Ljava/lang/String;)V");
    env->CallVoidMethod(activity, ended, env->NewStringUTF(error.c_str()));
}
