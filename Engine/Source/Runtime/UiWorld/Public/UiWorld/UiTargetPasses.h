#pragma once

#include <Core/Result.h>

namespace rocks {

class FrameArena;
class World;

namespace render {

class RenderTargetPasses;

} // namespace render

namespace ui {

class DrawBatch;

} // namespace ui

} // namespace rocks

namespace rocks::ui {

// world의 게임 화면에 붙은 렌더러로 UI를 render target에 그릴 수 있는가다(Docs/Design/ScreenCanvas
// 7장). 화면이 아직 없거나, 장치가 없는 렌더러(NullUiRenderer)면 거짓이다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_UIWORLD_API bool CanRecordUiTargetPasses(World& world) noexcept;

// batch를 render target에 이어 그리는 pass로 만든다. 그래픽을 모르는 UI 모듈이 쓰는 창구이고, 하는
// 일과 오류는 LaneUiRenderer::RecordTargetPasses와 같다. 돌려준 것은 arena와 수명이 같다. 오류:
// CanRecordUiTargetPasses가 거짓이면 Unsupported.
//
// 사용 예(RenderTargetPassSource::Record):
//   return ui::RecordUiTargetPasses(world, arena, batch);
ROCKS_UIWORLD_API Result<const render::RenderTargetPasses*>
RecordUiTargetPasses(World& world, FrameArena& arena, const DrawBatch& batch) noexcept;

} // namespace rocks::ui
