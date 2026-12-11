#include "ObjectRegistryInternal.h"

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>

// ObjectRegistry 생성 출처 바꾸기다(Docs/Design/Prefab 16.31절 PF7e0 — prefab Unpack과 그 undo).
// 출처는 슬롯 cold 칸 하나이고 GetOrigin과 같은 gate_ 잠금 안에서 쓴다.
namespace rocks {

using namespace registry_detail;

namespace {

inline constexpr LogCategory LogObjectOrigin{"Object.Origin"};

// SetOrigin이 오갈 수 있는 출처다(ClassSubobject·Runtime은 바꾸지 않는다 — 16.31절 E2).
bool IsChangeableOrigin(ObjectOrigin origin) noexcept {
    return origin == ObjectOrigin::Default || origin == ObjectOrigin::PrefabNode ||
           origin == ObjectOrigin::InstanceAdded;
}

const char* OriginLabel(ObjectOrigin origin) noexcept {
    switch (origin) {
    case ObjectOrigin::Default:
        return "Default";
    case ObjectOrigin::ClassSubobject:
        return "ClassSubobject";
    case ObjectOrigin::PrefabNode:
        return "PrefabNode";
    case ObjectOrigin::InstanceAdded:
        return "InstanceAdded";
    case ObjectOrigin::Runtime:
        return "Runtime";
    }

    return "Unknown";
}

} // namespace

Result<void> ObjectRegistry::SetOrigin(const ObjectAccessContext& access, ObjectHandle handle,
                                       ObjectOrigin origin) noexcept {
    auto valid = CheckAccess(access);
    if (!valid) {
        return valid;
    }

    ObjectOrigin current = ObjectOrigin::Default;
    {
        platform::LockGuard lock(gate_);
        if (auto open = OpenState(closed_, processing_); !open) {
            return open;
        }

        Slot* slot = FindSlot(handle);
        if (auto live = CheckLive(slot, nullptr); !live) {
            return live;
        }

        current = ColdOf(*slot).origin;
        if (IsChangeableOrigin(current) && IsChangeableOrigin(origin)) {
            ColdOf(*slot).origin = origin;
            return Result<void>::Success();
        }
    }

    // 로그는 잠금 밖에서 남긴다(로그 sink가 Registry에 들어와도 gate_를 다시 잡지 않게).
    Log::Error(LogObjectOrigin,
               "Object {Slot}:{Generation} creation origin cannot change from {From} to {To}: "
               "only Default, PrefabNode and InstanceAdded are changeable",
               handle.slot, handle.generation, OriginLabel(current), OriginLabel(origin));
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
