#pragma once

#include <Base/Types.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/RadiaPageAllocator.h>
#include <RendererShaders/RendererShaderParameters.h>

// 카드 페이지 하나를 찍는 카메라다(Docs/Design/Renderer 37.5g절 4.1 — UE
// FCardPageRenderData::UpdateViewMatrices). 카드 앞면에서 안쪽을 보는 직교 카메라이고, 화면 창은
// 페이지가 덮는 카드 평면이다.
//
// 사용 예(찍을 페이지마다):
//   const RadiaCardView view = MakeRadiaCardView(scene.Card(capture.card), capture);
//   ViewConstants constants;
//   MakeRadiaCardViewConstants(view, captureAtlasSize, preExposure, views[0].constants, constants);
namespace rocks::render {

struct RadiaCapture;
struct RadiaCard;

struct RadiaCardView {
    // world 위치다. 아래 행렬의 translated world는 world에서 이 위치를 뺀 공간이다.
    Vec3d cameraLocation;
    // view 공간은 x가 카드의 오른쪽, y가 위, z가 카드 안쪽이다.
    Mat4d translatedWorldToView;
    Mat4d viewToTranslatedWorld;
    // reversed-Z 직교 투영이다(카드 앞 0에서 1, 뒷면에서 0).
    Mat4d viewToClip;
    Mat4d clipToView;
    Mat4d translatedWorldToClip;
    Mat4d clipToTranslatedWorld;
    // 임시 캡처 atlas의 자리다.
    RadiaAtlasRect rect;
};

// 카드 앞면보다 조금 물러난 카메라를 만든다. 앞면이 메시 경계와 같을 때 정점 오차로 표면이 잘리지
// 않게 한다.
ROCKS_RENDERER_API RadiaCardView MakeRadiaCardView(const RadiaCard& card,
                                                   const RadiaCapture& capture) noexcept;

// 그 카메라의 View 상수다. 시간과 프레임 번호처럼 view와 상관없는 값은 scene(장면의 한 view)에서
// 온다. preExposure는 자체 발광에 곱하는 배율, captureAtlasSize는 임시 캡처 atlas 한 변의 texel
// 수다.
ROCKS_RENDERER_API void MakeRadiaCardViewConstants(const RadiaCardView& view,
                                                   uint32 captureAtlasSize, float preExposure,
                                                   const ViewConstants& scene,
                                                   ViewConstants& out) noexcept;

// 그 카메라로 Polyte cluster를 고르는 view다(Docs/Design/Polyte 5.8.4절). constants는
// MakeRadiaCardViewConstants의 결과다. 삼각형의 모서리가 페이지의 texel에 맞는다.
ROCKS_RENDERER_API PolyteCullView MakeRadiaCardCullView(const RadiaCard& card,
                                                        const RadiaCapture& capture,
                                                        const ViewConstants& constants) noexcept;

} // namespace rocks::render
