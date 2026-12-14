#include "../native/editor.h"
#include "../native/hand_mask.h"
#include "../native/orb.h"
#include <cassert>
#include <cstdio>

static void testHandRoles(Hand open) {
    Hands hands{{open, open}};
    ModePinch mode;
    auto frame = [&](float t, int mask, bool busy = false) {
        hands.pose[0].pinch = mask & 1;
        hands.pose[1].pinch = mask & 2;
        return mode.step(t, hands, busy);
    };
    HandSide initial = hands.dominant;
    assert(!frame(0, 0) && !frame(.1f, 1) && !frame(.2f, 0));
    assert(!frame(.3f, 2) && !frame(.4f, 0));
    assert(!frame(.5f, 2, true) && !frame(.6f, 0));
    assert(!frame(.7f, 3) && !frame(.8f, 0) && !frame(.9f, 3) && !frame(1, 0));
    assert(hands.dominant == initial);

    V front{0, 0, -1}, back{0, 0, 1};
    std::vector<Light> lights = {{{0, 0, -2}, colors[0], true, false, true}};
    for (int secondary : {0, 1, 1, 0}) {
        int primary = 1 - secondary;
        int mask = 1 << secondary;
        hands.pose[0] = hands.pose[1] = open;
        assert(!frame(0, 0) && !frame(.1f, mask) && !frame(.2f, 0));
        assert(!frame(.3f, mask) && frame(.4f, 0));
        assert(&hands.primary() == &hands.pose[primary] && &hands.secondary() == &hands.pose[secondary]);
        auto& main = hands.pose[primary];
        auto& other = hands.pose[secondary];
        float side = primary ? 1.f : -1.f;
        main.pos = {0, 0, -.5f};
        other = {};
        Gesture g;
        auto step = [&](float t) { return g.step(t, hands, {}, front, lights); };
        step(0);
        step(.12f);
        main.normal = V{side * .32f, .25f, -.9f}.unit();
        step(.2f);
        assert(g.phase == Gesture::Pull);
        main.normal = vertical;
        auto off = step(.3f);
        assert(off.index == 0 && off.value == 0);

        g.reset();
        main = {};
        other = open;
        other.pos = {-.22f * side, 0, -.45f};
        other.normal = back;
        step(1);
        step(1.5f);
        assert(g.palette.visible && (g.palette.position[3].x - other.pos.x) * side > 0);
        main = open;
        main.tip = main.pos = g.palette.position[3];
        main.normal = back;
        main.pinch = true;
        step(1.52f);
        assert(g.held == colors[3]);
        main.pinch = false;
        main.open = false;
        main.fist = true;
        main.pos = {0, 0, -.45f};
        main.normal = front;
        step(1.66f);
        main.fist = false;
        main.open = true;
        assert(step(1.7f).index == 0);

        Pocket pocket;
        pocket.step(main, other, {}, lights, false, hands.mirror());
        assert(pocket.slots.size() == 1 && (pocket.slots[0].pos.x - other.pos.x) * side > 0);
    }
}

int main() {
    V joints[26]{};
    joints[7].x = .036f;
    joints[22].x = -.036f;
    for (int i : {10, 15, 20, 25})
        joints[i].y = .135f;
    V front{0, 0, -1}, back{0, 0, 1};
    auto open = recognize(joints, front, false);
    testHandRoles(open);
    assert(open.open && !open.pinch && !open.fist);
    joints[5].y = .12f;
    assert(recognize(joints, front, false).pinch);
    for (int i : {10, 15, 20, 25})
        joints[i].y = .045f;
    auto closed = recognize(joints, front, false);
    assert(closed.fist && !closed.open && !closed.pinch);
    joints[10].y = .145f;
    joints[5].y = .05f;
    auto pointing = recognize(joints, front, false);
    assert(!pointing.fist && !pointing.pinch && !pointing.open);
    Hands hands{{open, {}}, HandSide::Left};
    Hand& left = hands.pose[0];
    left.pos.z = -.55f;
    std::vector<Light> lights = {
        {{.35f, 0, -2}, 0xff5533, true}, {{-.8f, 0, -2}, 0x3355ff, true}, {{0, 0, -1}, 0, true}};
    Gesture g;
    auto step = [&](float t) { return g.step(t, hands, {}, front, lights); };
    step(0);
    assert(g.target == 0);
    step(.12f);
    left.normal = V{-.32f, .25f, -.9f}.unit();
    assert(step(.2f).index == -1 && g.phase == Gesture::Pull);
    float attraction = g.attraction;
    left.normal = V{-.46f, .68f, -.56f}.unit();
    assert(step(.3f).index == -1 && g.attraction > attraction && g.target == 0);
    left.normal = vertical;
    auto off = step(.4f);
    assert(off.index == 0 && off.value == 0 && g.held == 0xff5533);
    assert(g.orb.openness == 1 && g.orb.pos.y > .09f);
    for (int hz : {72, 90, 120}) {
        Hands pair{{open, {}}, HandSide::Left};
        pair.pose[0].pos = {0, 0, -.55f};
        pair.pose[0].knuckles = vertical;
        Gesture turn;
        auto sample = [&](float t) { return turn.step(t, pair, {}, front, lights); };
        sample(0);
        sample(.12f);
        int commands = 0;
        ParticleFlow flow;
        float speed = 0;
        for (int frame = 0; frame <= hz; ++frame) {
            float u = float(frame) / hz;
            float a = std::min(1.f, u * 1.6f) * tau * .25f;
            pair.pose[0].knuckles = {-sinf(a), cosf(a), 0};
            pair.pose[0].normal = {0, sinf(a), -cosf(a)};
            float t = .13f + u;
            Action action = sample(t);
            if (action.index >= 0) {
                assert(action.index == 0 && action.value == 0 && pair.pose[0].normal.y >= .70f);
                commands++;
            }
            if (turn.phase == Gesture::Pull) {
                assert(turn.target == 0);
                float prev = flow.phase;
                float next = (flow.advance(t, turn.attraction) - prev) * hz;
                assert(next + .001f >= speed);
                speed = next;
            }
        }
        assert(commands == 1 && speed > 2 && turn.phase == Gesture::Held);

        turn.reset();
        pair.pose[0] = open;
        pair.pose[0].pos.z = -.55f;
        pair.pose[0].knuckles = vertical;
        sample(0);
        sample(.12f);
        pair.pose[0].normal = V{.96f, 0, -.28f}.unit();
        assert(sample(.16f).index < 0 && turn.target == 0);
        pair.pose[0].pos.x = -.06f;
        pair.pose[0].normal = V{.9f, 0, -.4f}.unit();
        pair.pose[0].open = false;
        pair.pose[0].openness = .57f;
        assert(sample(.20f).index < 0 && turn.phase == Gesture::Pull);
        pair.pose[0].valid = false;
        assert(sample(.24f).index < 0);
        pair.pose[0].valid = true;
        pair.pose[0].openness = .74f;
        pair.pose[0].normal = V{0, .78f, .62f}.unit();
        pair.pose[0].pos.y = -.13f;
        auto catchLight = sample(.32f);
        assert(catchLight.index == 0 && catchLight.value == 0 && turn.phase == Gesture::Held);

        for (int cancel = 0; cancel < 5; ++cancel) {
            turn.reset();
            pair.pose[0] = open;
            pair.pose[0].pos.z = -.55f;
            pair.pose[0].knuckles = vertical;
            sample(0);
            sample(.12f);
            pair.pose[0].knuckles = V{cancel == 0 ? .7f : -.7f, .7f, 0}.unit();
            sample(.2f);
            if (cancel == 0)
                assert(turn.phase == Gesture::Idle);
            else
                assert(turn.phase == Gesture::Pull);
            turn.gather(.2f, pair.pose[0], {}, {});
            turn.gather(.24f, pair.pose[0], {}, {});
            assert((turn.orb.gathering.glow > 0) == (cancel != 0));
            if (cancel == 1)
                pair.pose[0].valid = false;
            if (cancel == 2)
                pair.pose[0].pinch = true;
            if (cancel == 3)
                pair.pose[0].knuckles = vertical;
            if (cancel == 4)
                pair.pose[0] = closed;
            assert(sample(.25f).index < 0);
            if (cancel == 1) {
                assert(turn.phase == Gesture::Pull);
                assert(sample(.41f).index < 0 && turn.phase == Gesture::Idle);
            } else
                assert(turn.phase == Gesture::Idle);
            pair.pose[0].normal = vertical;
            assert(sample(.45f).index < 0 && !turn.held);
            for (int i = 0; i <= hz / 5; ++i)
                turn.gather(.45f + float(i) / hz, pair.pose[0], {}, {});
            assert(!turn.orb.gathering.color && !turn.orb.gathering.glow);
        }
    }
    for (int hz : {72, 90, 120}) {
        for (int reply : {-1, 0, 380, 1600}) {
            Gesture catchLight;
            Flight flight;
            Hands pair{{open, {}}, HandSide::Left};
            auto& h = pair.pose[0];
            h.pos.z = -.55f;
            float peak = 0, previous = 0;
            bool preview = false, arrived = false;
            for (int i = 0; i <= 4 * hz; ++i) {
                float t = float(i) / hz;
                float angle = smooth((t - .5f) / .5f) * tau / 4;
                h.normal = {0, sinf(angle), -cosf(angle)};
                h.knuckles = {-sinf(angle), cosf(angle), 0};
                float delay = reply < 0 ? .4f : reply * .001f;
                if (flight.waiting() && flight.failedAt < 0 && t - flight.time >= delay)
                    flight.signal(t, reply < 0 ? -1 : 0);
                Action command = catchLight.step(t, pair, {}, front, lights, flight.receiving(t));
                if (command.index >= 0) {
                    assert(preview && flight.index < 0 && command.value == 0);
                    flight = {t, lights[0].pos, catchLight.held, 0, false, 1};
                }
                catchLight.gather(t, h, {}, flight);
                auto& seed = catchLight.orb.gathering;
                float size = seed.core;
                if (!catchLight.held || flight.receiving(t))
                    assert(size == 0);
                if (catchLight.phase == Gesture::Idle)
                    assert(!seed.color);
                if (catchLight.phase == Gesture::Pull) {
                    assert(!catchLight.held && seed.color == lights[0].rgb);
                    preview |= seed.glow > .2f;
                }
                if (flight.failedAt >= 0) {
                    if (t - flight.failedAt >= .15f) {
                        assert(!seed.color && seed.glow == 0);
                        break;
                    }
                } else if (flight.waiting()) {
                    assert(seed.glow > .25f && seed.glow < .65f);
                } else if (flight.index >= 0) {
                    if (!seed.color)
                        size = 1;
                    if (!arrived && flight.progress(t) >= 1) {
                        assert(seed.glow > .85f && size < .05f);
                        arrived = true;
                    }
                    if (flight.progress(t) > 1.5f)
                        assert(size > .95f);
                    peak = std::max(peak, size);
                }
                assert(fabsf(size - previous) < .14f);
                previous = size;
            }
            if (reply >= 0)
                assert(arrived && peak > 1.015f && peak < 1.07f && previous == 1);
            else
                assert(flight.failedAt >= 0 && !arrived);
        }
    }
    Flight pull{.4f, lights[0].pos, g.held, 0, false, 1.f};
    Gesture pending = g;
    pull.signal(.60f, 380);
    assert(pull.waiting() && pull.tension == 1);
    Flight earlyReply = pull;
    earlyReply.signal(.78f, 0);
    assert(!earlyReply.waiting() && earlyReply.progress(.78f) == 0 && !earlyReply.receiving(1.09f));
    pull.signal(6.96f, 380);
    assert(pull.tension == 1 && pull.progress(6.96f) < 0);
    assert(pending.step(6.96f, hands, {}, front, lights, pull.receiving(6.96f)).index == -1);
    assert(pending.phase == Gesture::Held && pending.held == g.held);
    Flight failed = pull;
    failed.signal(7, -1);
    assert(failed.failedAt == 7 && failed.progress(7) < 0);
    pull.signal(7, 0);
    assert(!pull.waiting() && pull.progress(7) == 0 && pull.receiving(7.29f) && !pull.receiving(7.31f));
    Flight give{0, {}, g.held, 0, true};
    assert(!give.receiving(.1f) && give.progress(.52f) == 1);
    left = open;
    left.normal = back;
    left.pos.z = -.4f;
    step(.7f);
    assert(g.phase == Gesture::Held);
    left = closed;
    left.normal = back;
    left.pos.z = -.4f;
    step(.9f);
    assert(g.phase == Gesture::Armed);
    left.normal = front;
    assert(step(1.05f).index == -1 && g.target == 2 && g.held);
    left.fist = false;
    left.open = true;
    auto on = step(1.1f);
    assert(on.index == 2 && on.value == 0xff5533 && !g.held);
    hands.pose[1] = open;
    hands.pose[1].normal = back;
    hands.pose[1].pos = {.22f, 0, -.45f};
    left = {};
    step(2);
    assert(g.palette.visible && g.palette.glow[0] == 0);
    step(2.15f);
    assert(g.palette.glow[1] != g.palette.glow[2]);
    step(2.5f);
    for (int i = 0; i < paletteSize; i++) {
        assert(g.palette.glow[i] > .99f);
        for (int j = 0; j < i; j++)
            assert((g.palette.position[i] - g.palette.position[j]).length() > .05f);
    }
    for (int hz : {72, 90, 120}) {
        Hand moving = hands.pose[1];
        Palette cloud = g.palette;
        PalmLight palm;
        for (int n = 0; n <= hz; ++n)
            palm.step(1.5f + float(n) / hz, moving, {});
        V a = cloud.position[6], b = palm.pos;
        moving.pos.x += .04f;
        cloud.step(2.5f + 1.f / hz, {}, moving, {}, true);
        palm.step(2.5f + 1.f / hz, moving, {});
        assert((cloud.position[6] - a).length() < .01f && (palm.pos - b).length() < .01f);
        for (int n = 2; n <= hz / 2; ++n) {
            cloud.step(2.5f + float(n) / hz, {}, moving, {}, true);
            palm.step(2.5f + float(n) / hz, moving, {});
        }
        float shift = cloud.position[6].x - a.x;
        assert(shift > .015f && shift < .03f && palm.pos.x > b.x + .03f);
        Palette sweep = g.palette;
        for (int n = 1; n <= hz; ++n)
            sweep.step(2.5f + float(n) / hz, {}, hands.pose[1], {}, true);
        Palette before = sweep;
        Hand jump = hands.pose[1];
        jump.pos.x += .30f;
        for (int n = 1; n <= hz / 6; ++n)
            sweep.step(3.5f + float(n) / hz, {}, jump, {}, true);
        float slow = 1, fast = 0;
        for (int i = 0; i < paletteSize; ++i) {
            float moved = (sweep.position[i] - before.position[i]).length();
            slow = std::min(slow, moved);
            fast = std::max(fast, moved);
        }
        assert(fast < .20f && fast - slow > .04f);
        for (int n = 1; n <= hz; ++n) {
            jump.pos = hands.pose[1].pos - V{.35f * smooth(float(n) / hz * 4), 0, 0};
            sweep.step(3.7f + float(n) / hz, {}, jump, {}, true);
            for (int i = 0; i < paletteSize; ++i)
                for (int j = 0; j < i; ++j)
                    assert((sweep.position[i] - sweep.position[j]).length() > .032f);
        }
        moving.curl = .65f;
        moving.openness = .94f;
        for (int n = 1; n <= hz / 8; ++n)
            palm.step(3.f + float(n) / hz, moving, {});
        assert(palm.visibility() > .9f);
        moving.openness = .35f;
        moving.open = false;
        moving.curl = .8f;
        moving.knuckles = vertical;
        for (int n = 1; n <= hz / 8; ++n)
            palm.step(3.125f + float(n) / hz, moving, {});
        assert(palm.visibility() == 0 && palm.pos.y > moving.pos.y + .015f);
        moving.curl = 0;
        moving.open = true;
        moving.openness = 1;
        moving.pos.x -= .08f;
        Hand picking = open;
        picking.tip = picking.pos = cloud.position[6];
        picking.pinch = true;
        assert(cloud.step(3.f + 1.f / hz, picking, moving, {}, true) == 6);
        moving.pos.x += .4f;
        palm.step(3.4f, moving, {});
        assert(fabsf(palm.pos.x - moving.pos.x) < .006f);
    }
    for (bool pick : {false, true}) {
        Palette cloud = g.palette;
        Hand hand = hands.pose[1], selecting{};
        if (pick) {
            selecting = open;
            selecting.pinch = true;
            selecting.tip = cloud.position[2];
        } else
            hand.open = false;
        assert(cloud.step(2.51f, selecting, hand, {}, true) == (pick ? 2 : -1));
        assert(!cloud.visible && !cloud.nearby);
        V start = cloud.position[0];
        hand.pos.x += .05f;
        cloud.step(2.665f, {}, hand, {}, true);
        V palm = hand.pos + hand.normal * .025f;
        assert((cloud.position[0] - mix(start, palm, .5f)).length() < .001f);
        assert(cloud.glow[0] > 0 && cloud.glow[0] < 1);
        assert(cloud.scale[0] > cloud.glow[0] && cloud.scale[0] < 1);
        if (pick)
            assert(cloud.glow[2] == 0);
        cloud.step(2.71f, {}, {}, {}, true);
        for (int i = 0; i < paletteSize; ++i)
            assert(cloud.glow[i] == 0 && (cloud.position[i] - palm).length() > .001f);
    }
    V base = g.palette.position[6];
    step(2.85f);
    assert(fabsf(g.palette.position[6].z - base.z) > .0001f);
    left = open;
    left.tip = g.palette.position[6];
    left.pos = left.tip;
    step(2.86f);
    assert(g.palette.hover == 6);
    left.pinch = true;
    step(2.9f);
    assert(g.held == colors[6]);
    left.fist = true;
    left.pinch = false;
    left.open = false;
    left.normal = back;
    step(3.f);
    assert(g.phase == Gesture::Armed);
    left.valid = false;
    step(3.05f);
    assert(g.phase != Gesture::Armed);
    step(6.1f);
    assert(!g.held);
    hands.pose[1] = {};
    left = open;
    left.pos.z = -.5f;
    step(7);
    step(7.2f);
    left = closed;
    left.pos.z = -.5f;
    step(7.3f);
    left.valid = false;
    step(7.4f);
    assert(g.phase == Gesture::Idle);
    left = open;
    left.pos.z = -.5f;
    lights[0].rgb = -1;
    step(8);
    assert(g.target == 1);
    g.reset();
    left = {};
    hands.pose[1] = open;
    hands.pose[1].pos.z = -.55f;
    lights[0].rgb = 0xff8811;
    step(9);
    step(9.2f);
    assert(g.target == -1);
    hands.pose[1] = closed;
    hands.pose[1].pos.z = -.55f;
    step(9.3f);
    hands.pose[1].pos.z = -.35f;
    assert(step(9.5f).index == -1 && !g.held);

    V right{1, 0, 0}, up{0, 1, 0};
    // A fast throw can reach a single light even when the hand points 50 degrees off target.
    lights = {{{0, 0, -2}, 0, true}};
    g.reset();
    left = {};
    hands.pose[1] = open;
    hands.pose[1].pos = {.22f, 0, -.45f};
    hands.pose[1].normal = back;
    step(10);
    step(10.5f);
    left = open;
    left.tip = left.pos = g.palette.position[4];
    left.normal = back;
    step(10.52f);
    int color = g.palette.hover;
    assert(color == 4);
    left.fist = true;
    left.open = false;
    step(10.54f);
    assert(g.held == colors[color] && g.phase == Gesture::Armed);
    left.normal = V{.76f, 0, -.64f}.unit();
    left.pos = {0, 0, -.47f};
    assert(step(10.63f).index == -1 && g.target == 0);
    left.fist = false;
    left.open = true;
    auto fast = step(10.65f);
    assert(fast.index == 0 && fast.value == colors[color]);
    assert(step(10.7f).index == -1);
    hands.pose[1] = {};
    auto tryCast = [&](V normal, V push) {
        g.reset();
        left = closed;
        left.normal = back;
        left.pos = {0, 0, -.4f};
        g.held = 0x4411ff;
        g.arm(11, left);
        left.normal = normal;
        left.pos = left.pos + push;
        assert(step(11.13f).index == -1);
        assert(step(14.f).index == -1);
        left.fist = false;
        left.open = true;
        return step(14.03f);
    };
    assert(tryCast(back, {}).index == -1);
    assert(tryCast(right, {}).index == -1);
    assert(tryCast(V{.99f, 0, -.1f}.unit(), front * .12f).index == 0);
    lights.push_back({{-.5f, 0, -2}, 0, true});
    assert(tryCast({.76f, 0, -.64f}, {}).index == -1);
    assert(tryCast(front, {}).index == 0);
    lights = {{{0, 0, -2}, -1, true}};
    assert(tryCast(front, {}).index == -1);
    left.valid = false;
    step(11.2f);
    lights[0].rgb = 0;
    left.valid = true;
    assert(step(11.3f).index == -1);
    lights = {{{0, 0, -2}, 0xff4433, true}};
    g.reset();
    left = open;
    left.pos.z = -.48f;
    left.normal = {.82f, 0, -.57f};
    step(16);
    assert(g.target == 0);
    lights[0].hidden = true;
    step(16.1f);
    assert(g.target == -1);
    assert(tryCast(front, {}).index == -1);
    lights.push_back({{0, 0, -2}, 0, true});
    Pocket pocket;
    Hand palm = open;
    palm.pos = {.16f, 0, -.5f};
    palm.normal = back;
    left = open;
    pocket.step(left, palm, {}, lights, false);
    assert(pocket.slots.size() == 2);
    left.tip = pocket.slots[0].pos;
    left.pinch = true;
    pocket.step(left, palm, {}, lights, true);
    assert(pocket.hover == 0 && pocket.slots[0].lamp == -1);
    left.pinch = false;
    left.tip = pocket.slots[1].pos;
    pocket.step(left, palm, {}, lights, false);
    left.pinch = true;
    assert(pocket.step(left, palm, {}, lights, false) == 0);
    assert(pocket.step(left, palm, {}, lights, false) == -1);
    pocket.step(left, {}, {}, lights, false);
    assert(pocket.slots.empty());
    // Closing the hand reverses the fade before it finishes.
    PalmLight orb;
    left = closed;
    left.pos.z = -.42f;
    orb.step(0, left, {});
    left.open = true;
    left.fist = false;
    left.normal = back;
    orb.step(.015f, left, {});
    float early = orb.openness;
    assert(early > 0 && early < .4f);
    orb.step(.13f, left, {});
    assert(orb.openness > early && orb.openness < 1);
    float rising = orb.openness;
    left.fist = true;
    orb.step(.15f, left, {});
    assert(orb.openness < rising && orb.openness > 0);
    assert(sphereMesh().size() == 384);
    for (auto p : sphereMesh())
        assert(fabsf(p.length() - 1) < 1e-5f);

    // The label and its hit area follow head position, independent of head tilt.
    V lamp{.42f, .6f, -1.7f};
    Nameplate tag(lamp, {});
    assert(fabsf(tag.axes.right.y) < .00001f);
    assert(tag.axes.normal.dot((V{} - tag.center).unit()) > .9999f);
    assert(tag.axes.up.y > 0);
    assert(Nameplate(lamp, {1, 0, 0}).axes.right.dot(tag.axes.right) < .95f);
    assert(facing({0, 2, 0}, {}).right.length() > .99f);
    Hand aim;
    aim.origin = {-.11f, -.2f, -.36f};
    aim.ray = (tag.center + tag.axes.right * (tag.scale * .106f) - aim.origin).unit();
    assert(tag.miss(aim) < .001f);
    assert(Editor{}.pick(aim, {}, {{lamp, 0, true}}) == 0);
    {
        Gesture glow;
        glow.phase = Gesture::Held;
        glow.held = colors[4];
        Hands pair{{open, open}, HandSide::Left};
        pair.pose[0].pos = {-.25f, -.2f, -.46f};
        pair.pose[0].normal = vertical;
        pair.pose[1].pos = {.18f, -.15f, -.46f};
        auto& pinch = pair.pose[1];
        std::vector<Light> room = {
            {{0, 0, -1}, 0, true, false, true}, {{0, 1, -1}, 0xff0011, true, false, true},
            {{}, 0, true, true, true},          {{}, 0, false, false, true},
            {{}, -1, true, false, true},        {{}, -2, true, false, true},
            {{}, 0, true, false, false}};
        assert(std::count_if(room.begin(), room.end(), Stretch::eligible) == 2);
        float now = 0;
        auto frame = [&](float distance, bool closed) {
            pinch.tip = glow.orb.pos + V{distance, 0, 0};
            pinch.pinch = closed;
            now += 1.f / 90;
            return glow.step(now, pair, {}, front, room);
        };
        for (int i = 0; i < 30; i++)
            frame(.25f, false);
        frame(.25f, true);
        frame(.01f, true);
        assert(!glow.stretch.active);
        frame(.03f, false);
        frame(.03f, true);
        assert(glow.stretch.active);
        for (int i = 0; i < 35; i++)
            assert(frame(.32f, true).index == -1);
        assert(glow.stretch.radius() > .11f && glow.stretch.radius() < .15f);
        assert((glow.stretch.center - glow.orb.pos - V{.16f, 0, 0}).length() < .005f);
        frame(.32f, false);
        assert(!glow.stretch.active && glow.held == colors[4]);
        for (int i = 0; i < 20; i++)
            frame(.02f, false);
        frame(.02f, true);
        pinch.valid = false;
        assert(frame(.65f, true).index == -1 && !glow.stretch.active);
        pinch.valid = true;
        frame(.02f, true);
        assert(!glow.stretch.active && glow.held);
        frame(.02f, false);
        frame(.02f, true);
        assert(frame(.65f, true).index == -1);
        for (int i = 0; i < 34; i++)
            assert(frame(.36f, true).index == -1);
        int bursts = 0;
        for (int i = 0; i < 70; i++) {
            Action result = frame(.54f, true);
            if (result.index == Action::Burst) {
                bursts++;
                assert(result.value == colors[4] && fabsf(result.origin.x - .02f) < .015f);
            } else
                assert(result.index == -1);
        }
        assert(bursts == 1 && !glow.held && !glow.stretch.active);
    }
    {
        Hands pair{{open, open}, HandSide::Left};
        pair.pose[0].pos = {-.1f, 0, -.45f};
        pair.pose[1].pos = {.10f, 0, -.45f};
        pair.pose[0].normal = pair.pose[1].normal = back;
        Gesture hole;
        std::vector<Light> room = {{{0, 0, -1}, 0xffaa44, true, false, false},
                                   {{}, 0, true, false, true},
                                   {{}, 0xffffff, true, true, true},
                                   {{}, 0xffffff, false},
                                   {{}, -2, true}};
        assert(std::count_if(room.begin(), room.end(), Stretch::lit) == 1);
        auto frame = [&](float t) { return hole.step(t, pair, {}, front, room); };
        frame(0);
        frame(.65f);
        static_assert(paletteSize == 9);
        for (int color : colors)
            assert(color != blackHole);
        pair.pose[1].tip = pair.pose[1].pos;
        pair.pose[1].pinch = true;
        frame(.66f);
        pair.pose[1].tip = pair.pose[0].pos;
        frame(.70f);
        assert(!hole.stretch.active);
        pair.pose[1].pinch = false;
        frame(1.10f);
        pair.pose[1].pinch = true;
        frame(1.11f);
        assert(hole.stretch.active && hole.stretch.absorbing && hole.stretch.radius() == 0);
        pair.pose[1].tip.x += .06f;
        assert(frame(1.13f).index == -1 && hole.stretch.radius() == 0);
        pair.pose[1].tip.x += .19f;
        assert(frame(1.15f).index == -1 && hole.stretch.radius() > 0);
        pair.pose[1].pinch = false;
        assert(frame(1.16f).index == -1 && !hole.held && !hole.stretch.active);
        pair.pose[1].tip = pair.pose[0].pos;
        pair.pose[1].pinch = true;
        frame(1.17f);
        pair.pose[1].tip.x += .56f;
        int pops = 0;
        for (int i = 1; i <= 60; ++i) {
            Action act = frame(1.17f + .01f * i);
            if (act.index == -1)
                continue;
            assert(act.index == Action::Burst && act.value == blackHole);
            ++pops;
        }
        assert(pops == 1 && !hole.held);
    }
    for (int hz : {72, 90, 120}) {
        Gesture shake;
        shake.phase = Gesture::Held;
        shake.held = colors[1];
        Hands pair{{open, {}}, HandSide::Left};
        pair.pose[0].pos = {0, 0, -.45f};
        pair.pose[0].normal = vertical;
        for (int n = 0; n <= hz; n++) {
            pair.pose[0].pos.x = float(n) / hz * .4f;
            assert(shake.step(float(n) / hz, pair, {}, front, lights).index == -1);
        }
        Afterglow tail;
        int drops = 0;
        for (int n = 1; n <= hz / 6; n++) {
            pair.pose[0].pos.x += 2.2f / hz;
            V prior = shake.orb.pos, v = shake.orb.velocity;
            Action act = shake.step(1 + float(n) / hz, pair, {}, front, lights);
            if (act.index == -1)
                continue;
            assert(act.index == Action::Shed && act.value == colors[1]);
            assert((act.origin - prior).length() < .0001f);
            tail = {act.origin, v, act.value, 0, 0};
            ++drops;
        }
        assert(drops == 1 && !shake.held);
        V start = tail.position;
        for (int n = 1; n <= hz / 4; ++n)
            tail.step(float(n) / hz, pair.pose[0]);
        assert(tail.position.x > start.x + .05f && tail.position.x < pair.pose[0].pos.x);
        assert(tail.step(.6f, pair.pose[0]) == 0);
    }
    {
        Gesture aim;
        Hands pair{{open, open}, HandSide::Left};
        pair.pose[0].normal = front;
        pair.pose[1].normal = back;
        pair.pose[1].pos = {.12f, 0, -.5f};
        pair.pose[0].pos = pair.pose[0].tip = {0, 0, -.75f};
        std::vector<Light> room = {{{0, 0, -2}, colors[0], true}};
        auto sample = [&](float t) { return aim.step(t, pair, {}, front, room); };
        sample(0);
        sample(.55f);
        assert(aim.target == 0);
        pair.pose[0].tip = aim.palette.position[4] + front * .09f;
        sample(.56f);
        assert(aim.palette.nearby && aim.palette.hover < 0 && aim.target < 0);
        pair.pose[0].tip = aim.palette.position[4] + front * .14f;
        sample(.57f);
        assert(aim.target < 0);
        pair.pose[0].tip = pair.pose[0].pos;
        sample(.58f);
        assert(aim.target == 0);
        pair.pose[0].tip = aim.palette.position[4];
        pair.pose[0].pinch = true;
        assert(sample(.59f).index == -1 && aim.held == colors[4] && aim.target < 0);
    }
    for (bool outbound : {false, true}) {
        AimArc arc;
        arc.step(1, 0, {0, 0, -2}, 0xff0000, outbound);
        assert(arc.growth(1) == 0);
        float seed = arc.seed;
        arc.step(1.02f, 1, {1, 0, -2}, 0x0000ff, outbound);
        assert(arc.end.x == 0 && arc.color == 0xff0000);
        arc.step(1.09f, 1, {1, 0, -2}, 0x0000ff, outbound);
        assert(arc.end.x > .4f && arc.end.x < .6f && (arc.color & 255) > 100);
        V midway = arc.end;
        arc.step(1.1f, 2, {-1, 0, -2}, 0x00ff00, outbound);
        assert((arc.end - midway).length() < .001f);
        arc.step(1.18f, 2, {-1, 0, -2}, 0x00ff00, outbound);
        arc.step(1.24f, 2, {-1, 0, -2}, 0x00ff00, outbound);
        assert(arc.growth(1.24f) > .5f);
        for (int i = 25; i <= 50; ++i)
            arc.step(1 + i * .01f, 2, {-1, 0, -2}, 0x00ff00, outbound);
        arc.step(1.51f, 3, {1, 0, -2}, 0xff0000, outbound);
        assert(arc.growth(1.51f) == 1);
        assert(arc.seed == seed && fabsf(arc.end.x + 1) < .0001f && arc.color == 0x00ff00);
    }
    for (V normal : {front, vertical, V{}}) {
        ArcPath path(front * 2, {}, right * .5f, vertical * .2f, normal);
        float previous = 0;
        for (int i = 1; i <= 50; ++i) {
            float tip = path.reveal(i / 50.f);
            assert(tip > previous && tip <= 1);
            previous = tip;
        }
        assert(previous == 1);
    }
    ArcPath facingHand(front * 2, {}, right * .5f, vertical * .2f, front);
    ArcPath raisedHand(front * 2, {}, right * .5f, vertical * .2f, vertical);
    assert((facingHand.point(.25f) - raisedHand.point(.25f)).length() < .01f);
    assert((facingHand.point(.8f) - raisedHand.point(.8f)).length() > .1f);
    for (int hz : {72, 90, 120}) {
        for (float mirror : {1.f, -1.f}) {
            for (int direction : {-1, 0, 1}) {
                Hand stirring = open;
                stirring.normal = back;
                Palette cloud;
                float travel = 0, previousAngle = 0;
                for (int n = 0; n <= hz * 2; ++n) {
                    float t = float(n) / hz;
                    float angle = tau * t;
                    stirring.pos = {.08f * cosf(angle), .08f * direction * sinf(angle), -.5f};
                    cloud.step(t, {}, stirring, {}, true, mirror);
                    V axis = cloud.position[8] - cloud.position[3];
                    float current = atan2f(axis.y, axis.x);
                    if (n > hz)
                        travel += remainderf(current - previousAngle, tau);
                    previousAngle = current;
                }
                if (direction)
                    assert(travel * direction > .35f * tau);
                if (!direction)
                    assert(fabsf(cloud.swirl) < .001f);
                else
                    assert(cloud.swirl * direction > .35f);
                float atStop = cloud.swirl;
                float backwards = 0;
                for (int n = 1; n <= hz * 2; ++n) {
                    float before = cloud.swirl;
                    cloud.step(2 + float(n) / hz, {}, stirring, {}, true, mirror);
                    assert((cloud.swirl - before) * direction >= 0);
                    V axis = cloud.position[8] - cloud.position[3];
                    float current = atan2f(axis.y, axis.x);
                    backwards += std::max(0.f, -direction * remainderf(current - previousAngle, tau));
                    previousAngle = current;
                }
                assert(backwards < .12f);
                assert(fabsf(cloud.spin) < .01f);
                if (direction)
                    assert((cloud.swirl - atStop) * direction > .1f);
            }
        }
    }
    for (float distance : {.35f, 1.5f, 4.f}) {
        V lamp = front * distance;
        for (int i = 0; i <= 16; ++i) {
            float angle = tau * i / 64;
            V normal = front * cosf(angle) + vertical * sinf(angle);
            ArcPath path(lamp, {}, right * .05f, vertical * .1f, normal);
            assert((path.point(0) - lamp).length() < .0001f && path.point(1).length() < .0001f);
            V entry = path.point(path.split, right * .026f);
            assert(fabsf(entry.length() - std::min(.14f, distance * .16f)) < .0001f);
            assert(entry.unit().dot(normal) > .9999f);
            V before = entry - path.point(path.split - .001f);
            V after = path.point(path.split + .001f) - entry;
            assert((before - after).length() < after.length() * .02f);
            assert(path.spread(path.split) == 0);
        }
        ArcPath other(lamp, {}, right * .05f, vertical * .1f, {});
        assert((other.point(.5f) - (lamp * .5f + (right * .05f + vertical * .1f) * .375f)).length() < .0001f);
    }
    for (int hz : {72, 90, 120}) {
        PalmBend bend;
        bend.step(0, {}, front);
        V end{.1f, 0, 0};
        for (int frame = 1; frame <= hz; ++frame) {
            float t = float(frame) / hz;
            bend.step(t, end, vertical);
            ArcPath path(front * 2, end, {}, {}, vertical, &bend);
            assert((path.point(1) - end).length() < .0001f);
            V entry = (path.point(.999f) - end).unit();
            assert(entry.dot(bend.normal.unit()) > .999f);
            assert((path.point(path.split) - end).unit().dot(entry) > .999f);
            if (frame == 1) {
                assert(entry.dot(front) > .99f);
                assert(bend.position.x < .005f && bend.normal.y < .04f);
                assert(path.point(.5f).y < .015f);
            }
            if (frame == hz / 6)
                assert(entry.y > .65f && entry.y < .90f);
            if (frame == hz / 2)
                assert(entry.y > .999f);
        }
        assert((bend.position - end).length() < .001f && bend.normal.y > .999f);
        bend.step(2, {}, front);
        assert(bend.position.length() == 0 && bend.normal.dot(front) == 1);
    }
    DoublePinch mode;
    auto sample = [&](float t, bool pinch, bool valid = true, bool busy = false) {
        Hand h = open;
        h.pinch = pinch;
        h.valid = valid;
        return mode.step(t, h, busy);
    };
    assert(!sample(0, false));
    assert(!sample(.1f, true) && !sample(.2f, false));
    assert(!sample(.36f, true) && sample(.45f, false));
    assert(!sample(.48f, false) && !sample(.57f, true) && !sample(.67f, false));
    assert(!sample(1.3f, true) && !sample(1.4f, false));
    assert(!sample(1.5f, true) && !sample(2.1f, true) && !sample(2.2f, false));
    assert(!sample(2.3f, true) && !sample(2.4f, false));
    assert(!sample(2.45f, false, false) && !sample(2.56f, true) && !sample(2.65f, false));
    assert(!sample(2.8f, true, true, true) && !sample(2.9f, false));
    assert(!sample(3.f, true) && !sample(3.1f, false));
    assert(!sample(3.2f, true) && sample(3.3f, false));
    Editor editor;
    std::vector<Light> items(7);
    editor.open({}, front, right, up, items.size());
    auto move = [&](float t) { return editor.step(t, left, {}, items, false); };
    left = open;
    left.pos = left.origin = {0, 0, -.4f};
    V initial = editor.slots[1];
    assert(initial.length() < 1);
    left.ray = (initial - left.pos).unit();
    move(1);
    assert(editor.hover == 1);
    left.pinch = true;
    left.ray = front;
    move(1.05f);
    assert(editor.grab == 1 && (editor.preview - initial).length() < .001f);
    move(1.1f);
    move(1.2f);
    left.pinch = false;
    assert(move(1.3f) == -1);
    items[1] = {V{0, 0, -3.3f}, 0, true};
    move(2);
    left.pinch = true;
    move(2.04f);
    move(2.16f);
    assert(editor.grab == 1 && (editor.preview - items[1].pos).length() < .001f);
    left.ray = V{.4f, .55f, -1}.unit();
    move(2.25f);
    assert(editor.preview.y > .1f);
    left.valid = false;
    assert(move(2.3f) == -1 && editor.grab == -1);
    left.valid = true;
    move(2.4f);
    assert(editor.grab == -1);
    left.pinch = false;
    left.ray = front;
    move(3);
    left.pinch = true;
    move(3.05f);
    left.pos.z = -.6f;
    for (int i = 0; i < 20; i++)
        move(3.15f + i * .015f);
    left.pinch = false;
    assert(move(3.5f) == 1 && editor.preview.z < -4);
    assert(move(3.6f) == -1);
    HandMask mask;
    float radii[26] = {};
    mask.add(joints, radii, front);
    assert(mask.vertices.empty());
    radii[7] = radii[8] = .01f;
    mask.add(joints, radii, front);
    assert(!mask.vertices.empty());
    puts("Gesture, placement and hand mask replay passed");
}
