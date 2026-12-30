#pragma once

#include <RenderData/ViewDesc.h>
#include <Renderer/SceneFramePacket.h>

namespace rocks::editor {

// 에디터 장면 view에 Renderer 설정(render.*)을 싣는다(Docs/Design/RocksStrata 37.10절 3 — 레벨
// viewport·Tryout·미리보기가 같이 쓴다). 렌더 경로(render.path), TAA 방식
// (render.temporal_aa.upsampling), subsurface 열둘(render.subsurface.*), 분리 반투명 둘
// (render.translucency.*)을 view 칸에 넣는다. 카메라·크기·출력 대상·화면 비율은 바꾸지 않는다(view
// 채우기 몫). 설정이 등록되기 전이면 각 설정의 기본값이다. 게임 lane(셸 스레드)에서 부른다.
//
// 사용 예:
//   render::ViewDesc view;
//   FillEditorViewSettings(view);
//   view.renderSize = size;
ROCKS_EDITORFRAMEWORK_API void FillEditorViewSettings(render::ViewDesc& view) noexcept;

// 에디터 장면 프레임 설정이다(37.10절 3): subsurface profile 표본 채널
// (render.subsurface.profile.sampling_channel)과 장치 기본 이방성(render.max_anisotropy). 렌더
// lane은 설정을 읽지 않으므로 게임 lane이 읽어 LaneSceneRenderer::Submit에 준다.
//
// 사용 예:
//   scenes.Submit(Move(frame), packets, removed, EditorSceneFrameSettings());
ROCKS_EDITORFRAMEWORK_API render::SceneFrameSettings EditorSceneFrameSettings() noexcept;

} // namespace rocks::editor
