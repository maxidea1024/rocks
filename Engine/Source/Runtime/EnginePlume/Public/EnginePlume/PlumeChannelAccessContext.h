#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/SceneComponent.h>

namespace rocks {

class World;

// 효과 채널 쓰기·읽기가 자료를 고르는 문맥이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.7절 PUD577 — UE FNDCAccessContextLegacy의 칸). Global
// 처리기는 보지 않는다. 섬·칸 처리기(PU11b2·b3)가 위치로 자료를 고른다.
// - owner: 쓰는·읽는 쪽 컴포넌트(없어도 된다).
// - location: World 위치(cm).
// - overrideLocation: 참이면 owner가 있어도 location을 쓴다.
//
// 사용 예:
//   PlumeChannelAccessContext context;
//   context.location = hit.impactPoint;
//   auto writer = channels->BeginWrite(impacts, context, 1, PlumeChannelVisibility::All);
ROCKS_STRUCT(ScriptType)
struct PlumeChannelAccessContext {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptWritable) WeakObjectRef<SceneComponent> owner;
    ROCKS_PROPERTY(ScriptWritable) Vec3d location;
    ROCKS_PROPERTY(ScriptWritable) bool overrideLocation = false;

    // 자료를 고를 위치다. overrideLocation이거나 owner가 없으면(파괴됨 포함) location, 아니면
    // owner의 World 위치다.
    Vec3d Location(World& world) const noexcept;
};

} // namespace rocks
