#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 선택한 Actor로 prefab을 만들 때 원점이 될 자리다(Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md —
// UE ELevelInstancePivotType).
ROCKS_ENUM()
enum class PrefabPivotKind : uint8 {
    // 경계 상자의 바닥 가운데다(기본).
    BottomCenter,
    // 경계 상자의 가운데다.
    Center,
    // 레벨 Actor 하나의 자리다. 고르지 않은 Actor여도 된다.
    Actor,
    // World의 원점이다.
    WorldOrigin
};

// actors로 만들 prefab의 원점을 World 좌표(cm)로 구한다. 경계 상자는 충돌하지 않는 컴포넌트와 자식
// Actor까지 합친다. 그릴 것이 없는 Actor는 루트의 자리를 쓰고, 합친 것이 없으면 World 원점이다.
// pivotActor는 kind가 Actor일 때만 보고, actors에 없어도 된다(UE SLevelInstancePivotPicker).
// World를 바꾸지 않는다.
//
// 오류: kind가 Actor인데 pivotActor가 비었거나 루트가 없음 InvalidArgument, 이 World의
// Actor가 아님 StaleHandle, 할당 실패.
//
// 사용 예:
//   auto pivot = FindPrefabPivot(world, selected, PrefabPivotKind::BottomCenter, {}, allocator);
//   if (pivot) { request.pivot = pivot.Value(); }
ROCKS_EDITORBACKEND_API Result<Vec3d> FindPrefabPivot(World& world, Span<const ObjectHandle> actors,
                                                      PrefabPivotKind kind, ObjectHandle pivotActor,
                                                      Allocator& allocator) noexcept;

} // namespace rocks::editor
