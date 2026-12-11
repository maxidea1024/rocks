#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>

// 반투명 pass scene 공급(MATERIAL_SUPPLY_SCENE)의 CPU 기준이다(Docs/Design/Renderer 28.7절 RS5f —
// UE AddCopySceneColorPass 부호화, DecodeSceneColorAndAlpharForMaterialNode,
// ScreenPositionScaleBias· BufferBilinearUVMinMax,
// ScreenAlignedPosition·CalcScreenUVFromOffsetFraction·ViewportUVToBufferUV·
// ClampSceneTextureUV·SvPositionToBufferUV, CalcSceneDepth의 point texel, SceneTextureLookup의
// RS5f1 값). 셰이더 SceneColorCopy.rsf·MaterialPassSceneSupply.rsh와 같은 식이라 self-test·단위
// 시험이 GPU 결과를 이것과 대조한다. 상수는 Shared/SceneSupplyLayout.h다.
//
// 사용 예(픽셀 하나 — view 1280×720이 버퍼 1600×900의 (64, 32)에 있다):
//   render::SceneSupplyView view{Vec2d(1280, 720), Vec2d(64, 32), Vec2d(1600, 900)};
//   const Vec2d uv = render::SceneScreenUvFromOffsetFraction(clipPosition, Vec2d(0.02, -0.01),
//   view); const Vec4d stored = render::EncodeSceneColorCopy(sceneColorTexel);   // RGBA8 저장
//   값(0–1) const Vec4d color = render::DecodeSceneColorCopy(stored, 1.0 / preExposure);
namespace rocks::render {

// 공급 식이 읽는 view 값이다(픽셀 — View 상수 renderSize·viewRectMin·1 ÷ invBufferSize).
struct SceneSupplyView {
    Vec2d renderSize = Vec2d(1.0, 1.0);
    Vec2d viewRectMin = Vec2d(0.0, 0.0);
    Vec2d bufferSize = Vec2d(1.0, 1.0);
};

// 장면 색 texel의 복사본 저장 값(RGBA8Unorm 양자화 전, [0, 1]로 자름)이다: rgb = pow(max(rgb, 0) ×
// 0.1, 0.25), a = 장면 a(UE는 출력 a를 그대로 쓰고 UNORM이 자른다). 음수 rgb는 셰이더에서 NaN이라
// 장면 색에 나오지 않는다(CPU는 0으로 본다).
ROCKS_RENDERER_API Vec4d EncodeSceneColorCopy(const Vec4d& sceneColor) noexcept;

// 복사본 표본의 장면 색이다: rgb = enc⁴ × 10 × oneOverPreExposure, a = enc.a다.
ROCKS_RENDERER_API Vec4d DecodeSceneColorCopy(const Vec4d& encoded,
                                              double oneOverPreExposure) noexcept;

// UE View.ScreenPositionScaleBias다: (render.x ÷ buffer.x ÷ 2, −render.y ÷ buffer.y ÷ 2,
// (render.y ÷ 2 + min.y) ÷ buffer.y, (render.x ÷ 2 + min.x) ÷ buffer.x).
ROCKS_RENDERER_API Vec4d SceneScreenPositionScaleBias(const SceneSupplyView& view) noexcept;

// UE View.BufferBilinearUVMinMax다: ((min + 0.5) ÷ buffer, (min + render − 0.5) ÷ buffer).
ROCKS_RENDERER_API Vec4d SceneBufferBilinearUvMinMax(const SceneSupplyView& view) noexcept;

// UE ScreenAlignedPosition이다(clip 위치 → buffer UV).
ROCKS_RENDERER_API Vec2d SceneScreenAlignedUv(const Vec4d& clipPosition,
                                              const SceneSupplyView& view) noexcept;

// UE CalcScreenUVFromOffsetFraction이다: NDC + offset × (2, −2)를 ±0.999로 자르고 buffer UV로
// 바꾼다.
ROCKS_RENDERER_API Vec2d SceneScreenUvFromOffsetFraction(const Vec4d& clipPosition,
                                                         const Vec2d& offsetFraction,
                                                         const SceneSupplyView& view) noexcept;

// UE ViewportUVToBufferUV다(clamp 없음).
ROCKS_RENDERER_API Vec2d SceneViewportUvToBufferUv(const Vec2d& viewportUv,
                                                   const SceneSupplyView& view) noexcept;

// UE ClampSceneTextureUV(비-PP 갈래)다: BufferBilinearUVMinMax로 자른다.
ROCKS_RENDERER_API Vec2d SceneClampToBufferBilinear(const Vec2d& bufferUv,
                                                    const SceneSupplyView& view) noexcept;

// UE SvPositionToBufferUV다(픽셀 단계 scene texture 기본 uv).
ROCKS_RENDERER_API Vec2d SceneSvPositionToBufferUv(const Vec2d& svPosition,
                                                   const SceneSupplyView& view) noexcept;

// point clamp 표본의 texel이다: floor(uv × size)를 [0, size − 1]로 자른다(UE CalcSceneDepth의
// SF_Point).
ROCKS_RENDERER_API IntVec2 ScenePointTexel(const Vec2d& bufferUv, IntVec2 size) noexcept;

// SceneTextureLookup의 RS5f1 값이다: SceneDepth id는 sceneDepth 복제, CustomDepth id는 customDepth
// (custom depth가 없으면 먼 깊이 — ConvertFromDeviceZ(0)) 복제, SeparateTranslucency id와
// AmbientOcclusion id(화면 AO가 없는 UE 흰 텍스처 — 실제 AO는 RS5f2)는 1, 나머지는 0이다(GBuffer는
// RS5f2).
ROCKS_RENDERER_API Vec4d SceneTextureLookupValue(uint32 sceneTextureId, double sceneDepth,
                                                 double customDepth) noexcept;

} // namespace rocks::render
