#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

class EditorWorldSource;

// component를 끌 수 있는지다. 게임 World에서는 Movable인 것만, 편집 World에서는 모두 끌 수 있다.
bool CanMoveLevelComponent(World& world, ObjectHandle component) noexcept;

// 고른 것의 루트(LevelSelectionView::ManipulationRoots)를 모두 world 자리 location(cm)과 회전
// rotation으로 옮긴다(Docs/Design/RocksStrata 42.13절 — UE SnapObjectToView_Clicked). 크기는
// 그대로다. 기록 하나이고, 하나라도 쓰지 못하면 모두 되돌린다. 옮길 것이 없으면 Rejected·NoTargets,
// 열린 레벨이 없으면 Rejected·UnknownDocument다.
//
// 사용 예(카메라 자리로):
//   const EditorViewportCamera& camera = viewport.Navigation().Camera();
//   (void)MoveLevelSelectionTo(allocator, source, camera.ViewLocation(),
//                              camera.ViewRotation().ToQuaternion());
CommandResult MoveLevelSelectionTo(Allocator& allocator, EditorWorldSource& source,
                                   const Vec3d& location, const Quatd& rotation) noexcept;

} // namespace rocks::editor
