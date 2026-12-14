#pragma once
#include "fireflies.h"
#include "stretch.h"

struct Gesture {
    enum Phase { Idle, Pull, Held, Armed };
    Phase phase = Idle;
    int target = -1, held = 0;
    float since = 0, lastAim = 0, lost = -1;
    V start, startNormal;
    V aimFingers, outward;
    float attraction = 0, uncertainSince = -1;
    Palette palette;
    PalmLight orb;
    Stretch stretch;
    float pickedAt = -1;
    V pickedFrom;
    bool gripping = false;
    float flickStart = -1;
    V flickHand;
    void reset() { *this = {}; }

    static bool aligned(float dot, float threshold) {
        return dot >= threshold - (1.f - threshold) * (Config::aimTolerance - 1.f);
    }

    int choose(const Hand& h, V head, V forward, const std::vector<Light>& lights, bool giving) const {
        int best = -1, central = -1, nearby = 0;
        float score = -1;
        for (int i = 0; i < (int)lights.size(); i++) {
            auto& lamp = lights[i];
            if (lamp.hidden || !lamp.placed || lamp.rgb < 0 || (!giving && lamp.rgb == 0))
                continue;
            V fromHead = (lamp.pos - head).unit(), fromPalm = (lamp.pos - h.pos).unit();
            float palm = h.normal.dot(fromPalm), look = forward.dot(fromHead);
            if (giving && look > .82f) {
                nearby++;
                if (look > .91f && fromHead.dot((h.pos - head).unit()) > .63f)
                    central = i;
            }
            bool sticky = i == target;
            float reach = fromHead.dot((h.pos - head).unit());
            float threshold = sticky ? .82f : .893f;
            if (!giving && look > .74f && reach > .72f)
                threshold = sticky ? .35f : .47f;
            if (look < .46f || !aligned(palm, threshold))
                continue;
            float rank = giving ? palm * .72f + look * .28f : palm * .40f + look * .32f + reach * .28f;
            if (sticky)
                rank += .027f;
            if (rank > score) {
                score = rank;
                best = i;
            }
        }
        if (!giving || best >= 0 || nearby != 1 || central < 0)
            return best;
        // Allow a wider angle only when one light is near the center of the view.
        V direction = (lights[central].pos - h.pos).unit();
        float push = (h.pos - start).dot(direction);
        float palm = h.normal.dot(direction);
        return aligned(palm, .42f) || (push > .075f && aligned(palm, .03f)) ? central : -1;
    }
    void arm(float t, const Hand& h) {
        phase = Armed;
        since = t;
        start = h.pos;
        startNormal = h.normal;
        gripping = h.fist;
    }
    Action attract(float t, const Hand& h, V head, V forward, const std::vector<Light>& lights,
                   float mirror) {
        bool aimed = target >= 0 && t - since >= .065f;
        bool cancel = h.pinch || h.fist || palette.nearby || (target >= 0 && !Stretch::lit(lights[target]));
        // Wait for finger tracking to recover before sending a command.
        bool uncertain = !h.valid || (!h.open && h.openness < .5f);
        if (uncertain && aimed && !cancel && uncertainSince < 0)
            uncertainSince = t;
        if (uncertainSince >= 0 && t - uncertainSince >= .14f)
            cancel = true;
        if (uncertain && aimed && !cancel)
            return {};
        uncertainSince = -1;
        if (cancel || uncertain || (!aimed && !h.open)) {
            phase = Idle;
            target = -1;
            return {};
        }
        if (aimed) {
            float roll = (h.knuckles - aimFingers).dot(outward);
            float sweep = (h.normal - startNormal).dot(outward);
            float rise = h.normal.y - startNormal.y;
            float travel = (h.pos - start).dot(outward);
            float rotation = 1 - h.normal.dot(startNormal);
            bool scoop = (travel > .035f && rotation > .10f) ||
                         (start.y - h.pos.y > .04f && rotation > .55f && travel > -.015f);
            if (phase == Idle && (roll > .22f || (sweep > .18f && rise > .06f) || scoop)) {
                phase = Pull;
                lastAim = t;
                orb.gathering.color = lights[target].rgb;
                orb.openness = 1;
            }
            if (phase == Pull) {
                float turn = std::max({roll, sweep, rotation, travel / .12f});
                if (t - lastAim > 2.f || rise < -.45f || (roll < .09f && rotation < .04f && rise < .08f)) {
                    phase = Idle;
                    target = -1;
                    return {};
                }
                float up = std::clamp(rise / std::max(.18f, .85f - startNormal.y), 0.f, 1.f);
                attraction = .08f + .92f * smooth(.28f * std::clamp(turn, 0.f, 1.f) + .72f * up);
                bool cupped = h.open || h.openness >= .62f;
                if (cupped && h.normal.y >= .70f && (rise > .16f || roll > .55f)) {
                    int index = target;
                    held = lights[index].rgb;
                    phase = Held;
                    target = -1;
                    since = t;
                    attraction = 0;
                    orb.step(t, h, head);
                    return {index, 0};
                }
                return {};
            }
        }
        int next = h.facing(head) <= .12f ? choose(h, head, forward, lights, false) : -1;
        // Keep the target if the wrist turns before the hand moves travel.
        if (aimed && next < 0 && t - lastAim < .16f && h.normal.dot(startNormal) < .85f)
            return {};
        if (next >= 0)
            lastAim = t;
        if (next >= 0 && next != target) {
            since = t;
            start = h.pos;
            startNormal = h.normal;
            aimFingers = h.knuckles;
            outward = vertical.cross(forward).unit();
            if (outward.length() < .5f)
                outward = vertical.cross(h.pos - head).unit();
            outward = outward * mirror;
        } else if (next >= 0 && h.normal.dot(startNormal) > .97f) {
            start = h.pos;
        }
        target = next;
        return {};
    }
    void gather(float t, const Hand& hand, V head, const Flight& flight) {
        auto& light = orb.gathering;
        if (!light.color)
            return;
        float goal = 0;
        if (!held) {
            if (hand.valid)
                orb.step(t, hand, head);
            if (phase == Pull)
                goal = .10f + .30f * attraction;
        } else if (flight.failedAt < 0) {
            float u = flight.progress(t);
            if (u >= 1) {
                light.land((u - 1) * Flight::pullDuration);
                return;
            }
            float wave = smooth((t - since) / Flight::pullDuration);
            goal = .40f + .20f * wave + .40f * smooth(u);
        }
        light.step(t, goal);
    }
    Action step(float t, const Hands& hands, V head, V forward, const std::vector<Light>& lights,
                bool receiving = false) {
        const auto& h = hands.primary();
        if (receiving) {
            palette.step(t, h, hands.secondary(), head, false, hands.mirror());
            if (h.valid) {
                lost = -1;
                orb.step(t, h, head);
            } else if (lost < 0)
                lost = t;
            else if (t - lost > 3)
                reset();
            return {};
        }
        bool stretching = stretch.active;
        bool canShed = phase == Held && held && !palette.nearby && !stretching && h.valid && h.open &&
                       !h.pinch && !hands.secondary().pinch && orb.openness > .75f && t - pickedAt > .3f &&
                       lost < 0;
        if (!canShed) {
            flickStart = -1;
        } else {
            float dt = t - orb.last;
            float travel = (h.pos - flickHand).length();
            if (flickStart < 0 || dt > .04f || t - flickStart > .12f || travel < (t - flickStart) * 1.25f ||
                travel > .23f) {
                flickStart = t;
                flickHand = h.pos;
            } else if (t - flickStart >= .04f && travel > .105f && travel > 1.75f * (t - flickStart)) {
                Action shed{Action::Shed, held, orb.pos};
                reset();
                return shed;
            }
        }
        bool empty = phase == Idle && !held;
        bool allowed = empty ? (stretching || (h.open && !h.pinch)) &&
                                   std::any_of(lights.begin(), lights.end(), Stretch::lit)
                             : phase == Held && held && (stretching || (h.open && orb.openness > .5f)) &&
                                   std::any_of(lights.begin(), lights.end(), Stretch::eligible);
        if (allowed && h.valid && held)
            orb.step(t, h, head);
        V anchor = empty ? h.pos + h.normal * .035f : orb.pos;
        if (stretch.step(t, h, hands.secondary(), anchor, allowed, empty)) {
            Action burst{Action::Burst, empty ? blackHole : held, stretch.center,
                         empty ? stretch.started : t};
            reset();
            return burst;
        }
        if (stretch.active || stretching) {
            orb.gathering = {};
            target = -1;
            attraction = 0;
            palette.step(t, h, hands.secondary(), head, false, hands.mirror());
            if (held && stretching && !stretch.active) {
                pickedAt = t;
                pickedFrom = stretch.center;
            }
            return {};
        }
        attraction = 0;
        int pick = palette.step(t, h, hands.secondary(), head, phase != Armed, hands.mirror());
        if (pick >= 0) {
            held = colors[pick];
            pickedFrom = palette.position[pick];
            pickedAt = t;
            target = -1;
            lost = -1;
            orb = {};
            arm(t, h);
            orb.step(t, h, head);
            return {};
        }

        if (held && h.valid && !allowed)
            orb.step(t, h, head);
        if (phase == Idle || phase == Pull)
            return attract(t, h, head, forward, lights, hands.mirror());
        if (!h.valid) {
            if (lost < 0)
                lost = t;
            if (t - lost > 3)
                reset();
            else {
                phase = Held;
                target = -1;
                since = t;
            }
            return {};
        }
        lost = -1;
        if (phase == Held) {
            if (h.open && h.pos.y < head.y - .5f && h.normal.y < -.45f) {
                reset();
                return {};
            }
            if (!palette.nearby && h.fist && (pickedAt >= 0 || h.facing(head) > -.3f))
                arm(t, h);
        } else {
            gripping |= h.fist;
            float turn = startNormal.dot(h.normal);
            float push = (h.pos - start).dot(forward);
            bool aimed = turn < .69f || (turn < .90f && push > .085f);
            int next =
                gripping && aimed && h.facing(head) < .12f ? choose(h, head, forward, lights, true) : -1;
            // Do not switch targets as the fingers open.
            if (next >= 0 && (!h.open || target < 0)) {
                target = next;
                lastAim = t;
            } else if (target >= 0 &&
                       (t - lastAim > .14f || h.facing(head) > .2f || !lights[target].placed ||
                        lights[target].hidden || lights[target].rgb < 0 || (next >= 0 && next != target))) {
                target = -1;
            }
            if (h.open && !h.pinch && !h.fist) {
                if (gripping && target >= 0 && t - since > .065f) {
                    Action command{target, held};
                    reset();
                    return command;
                }
                if (gripping || t - since > .20f) {
                    phase = Held;
                    target = -1;
                }
            }
        }
        return {};
    }
};
