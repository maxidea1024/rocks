#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EditorViewport/EditorViewportExposure.h>
#include <EditorViewport/EditorViewportVisualization.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>

namespace rocks::editor {

// 직교 view 깊이 범위의 반(cm)이다(37.11절 4 — 렌더러는 음수 near를 받지 않아 카메라를 이만큼
// 뒤로 물리고 near 0·far 두 배로 둔다. UE 직교 near −UE_OLD_WORLD_MAX의 대응).
inline constexpr double EditorViewportOrthoDepthHalfRange = 1048576.0;
// Frame Selected의 최소 반경(cm — UE MinimumFocusRadius)이다.
inline constexpr double EditorViewportMinFocusRadius = 10.0;
// 원근 Frame Selected 거리 배수다(37.15절 4 — STD235, UE는 1: bounds 구가 높이에 꼭 맞아 답답하다).
inline constexpr double EditorViewportFocusPadding = 1.5;

// view 채우기 입력이다(카메라 밖의 값).
struct EditorViewportViewInput {
    render::ViewId id{};
    // 물리 픽셀 크기다(렌더 타깃 크기와 같다).
    IntVec2 size{};
    // 출력 렌더 타깃 handle이다(채울 때마다 서비스에서 다시 읽는다 — STD200).
    render::RenderHandle target{};
    uint32 frameIndex = 0;
    // 보기 모드다(37.12절 4 — 렌더러 설정 뒤에 실어 설정이 덮지 않는다).
    render::RenderViewMode viewMode = render::RenderViewMode::Lit;
    bool cut = false;
    // 편집 view인가다(Tryout 게임 view는 거짓 — 37.4절 2).
    bool editorView = true;
    // 노출 덮어쓰기다(렌더러 51.4.6절 PP1f5 — 편집 view만 따른다).
    EditorViewportExposure exposure{};
    // 장면 대신 보일 시각화다(Docs/Design/Polyte 6.5.4절).
    EditorViewportVisualization visualization{};
    // 포인터가 있는 출력 픽셀이다. 밖이면 (−1, −1)이다. 포인터를 따르는 시각화만 읽는다.
    IntVec2 pointerPixel{-1, -1};
};

// 카메라와 입력으로 view의 카메라·크기·출력 칸을 채운다(Docs/Design/RocksStrata 37.11절 4). 렌더러
// 설정(FillEditorViewSettings)과 시간 칸은 건드리지 않는다 — 부르는 쪽이 먼저 채운다. 크기가 0
// 이하이거나 handle이 비었으면 view를 건드리지 않고 거짓이다(view 없음 — STD198).
//
// 사용 예:
//   render::ViewDesc view;
//   FillEditorViewSettings(view);
//   if (FillEditorViewportView(navigation.Camera(), {.id = id, .size = size, .target = handle,
//                                                    .frameIndex = frame, .cut = cut}, view)) { ...
//                                                    }
ROCKS_EDITORVIEWPORT_API bool FillEditorViewportView(const EditorViewportCamera& camera,
                                                     const EditorViewportViewInput& input,
                                                     render::ViewDesc& view) noexcept;

// 위의 함수가 채우는 칸 가운데 카메라와 투영, 크기만 채운다. 그리지 않고 무엇이 보이는지만 볼 때
// 쓴다. size가 0 이하면 view를 건드리지 않고 거짓이다.
//
// 사용 예:
//   render::ViewDesc view;
//   if (FillEditorViewportCamera(viewport.Navigation().Camera(), viewport.PixelSize(), view)) {
//       auto frustum = render::TryMakeViewFrustum(view);
//   }
ROCKS_EDITORVIEWPORT_API bool FillEditorViewportCamera(const EditorViewportCamera& camera,
                                                       IntVec2 size,
                                                       render::ViewDesc& view) noexcept;

// bounds(중심·반 크기)에 카메라를 맞춘다(37.11절 5 — UE FocusViewportOnBox, 바로 옮김). 원근은
// 회전을 두고 거리를 옮기며 LookAt을 중심에 둔다(거리는 UE 값 × EditorViewportFocusPadding —
// 37.15절 4). 직교는 위치를 중심에 두고, keepOrthoZoom(UE Ctrl)이 아니면 확대를 반경 × 30으로
// 맞춘다. viewSize는 물리 픽셀이다(0이면 원근 비 1, 직교 기본 확대). 결과를
// EditorViewportNavigation::SetCamera로 넣으면 다음 view가 cut이다. 중심·반 크기·화각이 유한하지
// 않거나 결과 위치가 넘치면 InvalidArgument다.
ROCKS_EDITORVIEWPORT_API Result<EditorViewportCamera>
FrameEditorViewportBox(const EditorViewportCamera& camera, const Vec3d& center, const Vec3d& extent,
                       IntVec2 viewSize, bool keepOrthoZoom) noexcept;

} // namespace rocks::editor
