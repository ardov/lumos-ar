#pragma once
#include <functional>
#include <cstring>
#include "gesture.h"

struct Anchors {
    struct Slot {
        std::string uuid;
        XrSpace space{};
    };
    std::vector<Slot> slots;
    XrInstance instance{};
    XrSession session{};
    XrSpace local{};
    XrAsyncRequestIdFB request{};
    int pending = -1;
    XrSpace created{};
    bool saving = false;
    std::function<bool(int, std::string)> remember;
    std::function<void(bool)> done;

    static std::string hex(const XrUuidEXT& id) {
        char str[33];
        for (int i = 0; i < 16; i++)
            snprintf(str + i * 2, 3, "%02x", id.data[i]);
        return str;
    }
    void restore() {
        std::vector<XrUuidEXT> ids;
        for (auto& slot : slots) {
            if (slot.uuid.size() != 32)
                continue;
            XrUuidEXT id{};
            for (int i = 0; i < 16; i++)
                sscanf(slot.uuid.c_str() + i * 2, "%2hhx", &id.data[i]);
            ids.push_back(id);
        }
        if (ids.empty())
            return;
        XrSpaceUuidFilterInfoFB filter{XR_TYPE_SPACE_UUID_FILTER_INFO_FB};
        filter.uuids = ids.data();
        filter.uuidCount = ids.size();
        XrSpaceQueryInfoFB query{XR_TYPE_SPACE_QUERY_INFO_FB};
        XrSpaceStorageLocationFilterInfoFB storage{XR_TYPE_SPACE_STORAGE_LOCATION_FILTER_INFO_FB, &filter};
        storage.location = XR_SPACE_STORAGE_LOCATION_LOCAL_FB;
        query.filter = (XrSpaceFilterInfoBaseHeaderFB*)&storage;
        query.maxResultCount = ids.size();
        query.queryAction = XR_SPACE_QUERY_ACTION_LOAD_FB;
        XrAsyncRequestIdFB id;
        auto code = FN(xrQuerySpacesFB)(session, (XrSpaceQueryInfoBaseHeaderFB*)&query, &id);
        if (XR_FAILED(code))
            LOG_ERROR("Anchor query failed (%d)", code);
    }
    void place(int index, V p, XrTime time) {
        if (pending >= 0)
            return;
        pending = index;
        XrSpatialAnchorCreateInfoFB info{XR_TYPE_SPATIAL_ANCHOR_CREATE_INFO_FB};
        info.space = local;
        info.time = time;
        info.poseInSpace = {{0, 0, 0, 1}, {p.x, p.y, p.z}};
        XrResult code = FN(xrCreateSpatialAnchorFB)(session, &info, &request);
        if (XR_FAILED(code))
            fail(code);
    }
    void fail(XrResult result) {
        LOG_ERROR("Anchor operation failed (%d)", result);
        if (created)
            xrDestroySpace(created);
        created = {};
        pending = -1;
        saving = false;
        done(false);
    }
    XrResult enable(XrSpace space, XrSpaceComponentTypeFB type) {
        XrSpaceComponentStatusFB status{XR_TYPE_SPACE_COMPONENT_STATUS_FB};
        auto code = FN(xrGetSpaceComponentStatusFB)(space, type, &status);
        if (XR_FAILED(code) || status.enabled)
            return code;
        if (!status.changePending) {
            XrSpaceComponentStatusSetInfoFB set{XR_TYPE_SPACE_COMPONENT_STATUS_SET_INFO_FB};
            set.componentType = type;
            set.enabled = XR_TRUE;
            XrAsyncRequestIdFB id;
            code = FN(xrSetSpaceComponentStatusFB)(space, &set, &id);
            if (XR_FAILED(code))
                return code;
        }
        return XR_TIMEOUT_EXPIRED;
    }
    void locate(XrTime time, std::vector<Light>& lights) {
        if (created && !saving) {
            auto code = enable(created, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB);
            if (code == XR_SUCCESS)
                code = enable(created, XR_SPACE_COMPONENT_TYPE_STORABLE_FB);
            if (code == XR_SUCCESS) {
                XrSpaceSaveInfoFB save{XR_TYPE_SPACE_SAVE_INFO_FB};
                save.space = created;
                save.location = XR_SPACE_STORAGE_LOCATION_LOCAL_FB;
                save.persistenceMode = XR_SPACE_PERSISTENCE_MODE_INDEFINITE_FB;
                saving = true;
                code = FN(xrSaveSpaceFB)(session, &save, &request);
            }
            if (XR_FAILED(code))
                fail(code);
        }
        for (int i = 0; i < (int)slots.size(); i++) {
            auto& light = lights[i];
            auto space = slots[i].space;
            light.placed = false;
            if (!space)
                continue;
            XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
            if (XR_SUCCEEDED(xrLocateSpace(space, local, time, &loc)) &&
                (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)) {
                light.pos = pos(loc.pose);
                light.placed = true;
            }
        }
    }
    void event(const XrEventDataBuffer& buf) {
        if (buf.type == XR_TYPE_EVENT_DATA_SPACE_QUERY_RESULTS_AVAILABLE_FB) {
            auto& e = (const XrEventDataSpaceQueryResultsAvailableFB&)buf;

            XrSpaceQueryResultsFB results{XR_TYPE_SPACE_QUERY_RESULTS_FB};
            if (XR_FAILED(FN(xrRetrieveSpaceQueryResultsFB)(session, e.requestId, &results)))
                return;
            std::vector<XrSpaceQueryResultFB> list(results.resultCountOutput);
            results.results = list.data();
            results.resultCapacityInput = list.size();
            if (XR_FAILED(FN(xrRetrieveSpaceQueryResultsFB)(session, e.requestId, &results)))
                return;
            for (unsigned i = 0; i < results.resultCountOutput; i++) {
                auto item = list[i];
                auto it = std::find_if(slots.begin(), slots.end(),
                                       [&](const Slot& s) { return s.uuid == hex(item.uuid); });
                if (it == slots.end() || it->space) {
                    xrDestroySpace(item.space);
                    continue;
                }
                it->space = item.space;
                enable(it->space, XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB);
            }
        } else if (buf.type == XR_TYPE_EVENT_DATA_SPATIAL_ANCHOR_CREATE_COMPLETE_FB) {
            auto& e = (const XrEventDataSpatialAnchorCreateCompleteFB&)buf;
            if (e.requestId != request || pending < 0)
                return;
            if (XR_FAILED(e.result)) {
                fail(e.result);
                return;
            }
            created = e.space;
        } else if (buf.type == XR_TYPE_EVENT_DATA_SPACE_SAVE_COMPLETE_FB) {
            auto& e = (const XrEventDataSpaceSaveCompleteFB&)buf;
            if (e.requestId != request || !saving)
                return;
            if (XR_FAILED(e.result) || !remember(pending, hex(e.uuid))) {
                fail(e.result);
                return;
            }
            auto& old = slots[pending];
            if (old.space) {
                XrSpaceEraseInfoFB erase{XR_TYPE_SPACE_ERASE_INFO_FB};
                erase.space = old.space;
                erase.location = XR_SPACE_STORAGE_LOCATION_LOCAL_FB;
                XrAsyncRequestIdFB id;
                FN(xrEraseSpaceFB)(session, &erase, &id);
                xrDestroySpace(old.space);
            }
            old = {hex(e.uuid), created};
            created = {};
            pending = -1;
            saving = false;
            done(true);
        }
    }
};
