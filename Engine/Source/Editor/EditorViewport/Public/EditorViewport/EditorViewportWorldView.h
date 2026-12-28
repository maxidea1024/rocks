#pragma once

#include <Core/Math/IntVector.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EditorViewport/EditorViewportModuleApi.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 편집 viewport가 자기 World에 시점을 알리는 자리다(Docs/Design/RocksStrata 37.21절 STD414 — UE
// GCurrentLevelEditingViewportClient). player 카메라가 없는 World에서 효과(Plume의 CameraPort)가 이
// 시점을 읽는다. World를 보는 viewport가 World 프레임마다 갱신 직전에 부르고, World를 떠나거나 닫힐
// 때 지운다. 셸 UI 스레드에서 부른다.
//
// 사용 예(viewport 패널):
//   void OnWorldFrameStarting() noexcept override {
//       ShareEditorViewportView(*world, viewport_->Navigation().Camera(), viewport_->PixelSize());
//   }
//   void OnWorldReleasing(EditorWorldSource&) noexcept override {
//       ForgetEditorViewportView(*world);
//   }

// world에 camera의 지금 자리, 회전, 수평 화각과 viewport 크기(물리 픽셀)를 둔다. 효과를 돌리지 않는
// World면 아무 일도 없다. 유한하지 않은 카메라면 지난 값을 둔다.
ROCKS_EDITORVIEWPORT_API void
ShareEditorViewportView(World& world, const EditorViewportCamera& camera, IntVec2 size) noexcept;

// world에 둔 시점을 지운다(없으면 아무 일도 없다).
ROCKS_EDITORVIEWPORT_API void ForgetEditorViewportView(World& world) noexcept;

} // namespace rocks::editor
