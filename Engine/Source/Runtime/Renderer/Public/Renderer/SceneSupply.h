#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <GraphicsTypes/GraphicsBackend.h>
#include <Renderer/GBufferEncoding.h>

// 반투명 pass scene 공급(MATERIAL_SUPPLY_SCENE)의 CPU 기준이다(Docs/Design/Renderer 28.7절 RS5f —
// UE AddCopySceneColorPass 부호화, DecodeSceneColorAndAlpharForMaterialNode,
// ScreenPositionScaleBias· BufferBilinearUVMinMax,
// ScreenAlignedPosition·CalcScreenUVFromOffsetFraction·ViewportUVToBufferUV·
// ClampSceneTextureUV·SvPositionToBufferUV, CalcSceneDepth의 point texel, SceneTextureLookup —
// GBuffer id는 28.7.1절 RS5f2a의 DecodeGBufferData 갈래). 셰이더
// SceneColorCopy.rsf·MaterialPassSceneSupply.rsh와 같은 식이라 self-test·단위 시험이 GPU 결과를
// 이것과 대조한다. 상수는 Shared/SceneSupplyLayout.h다.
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

// GBuffer A–D의 point 표본 값이다(GPU Load가 내는 float — A는 RGB10A2 ÷ 1023·alpha ÷ 3, B·D는
// ÷ 255, C는 sRGB 해독한 선형 rgb와 alpha ÷ 255). GBuffer가 없는 자리(Forward+ view·D가 없는
// 프레임의 1×1 검정, Deferred 배경의 clear 값)는 0이다.
struct SceneGBufferSample {
    Vec4d a = Vec4d(0.0, 0.0, 0.0, 0.0);
    Vec4d b = Vec4d(0.0, 0.0, 0.0, 0.0);
    Vec4d c = Vec4d(0.0, 0.0, 0.0, 0.0);
    Vec4d d = Vec4d(0.0, 0.0, 0.0, 0.0);
    // 구운 조명이 있는 view인가다(ViewFlagBakedLighting — 30.6.8절 RS7e3). c의 알파가 간접 조도라
    // MaterialAO는 1이다(UE와 같다).
    bool bakedLighting = false;
};

// SceneTextureLookup이 읽는 그 texel의 scene 값이다.
struct SceneTextureLookupInputs {
    // 장면 view 깊이(cm — ConvertFromDeviceZ)다.
    double sceneDepth = 0.0;
    // custom depth(없으면 먼 깊이 ConvertFromDeviceZ(0))다.
    double customDepth = 0.0;
    // custom stencil의 정수 값(0–255, 없으면 0)이다.
    double customStencil = 0.0;
    // 화면 AO의 r이다(AO가 없는 view는 1 — UE 흰 텍스처).
    double ambientOcclusion = 1.0;
    // GBuffer 표본이다(Forward+ view는 0 — 검정 해독, 28.7.1절).
    SceneGBufferSample gbuffer;
};

// 렌더 타깃 byte 셋을 GPU Load 값으로 바꾼다(self-test가 GBuffer readback에서 부른다).
// 예: texels.b = {255, 128, 64, 1} → b = (1, 128/255, 64/255, 1/255).
ROCKS_RENDERER_API SceneGBufferSample SceneGBufferSampleOf(const GBufferTexels& texels,
                                                           bool bakedLighting = false) noexcept;

// UE GetShadingModelColor다(번호 0–12의 표, 그 밖은 흰색). 예: DefaultLit(1) → (0.1, 1, 0.1).
ROCKS_RENDERER_API Vec3d SceneShadingModelColor(uint32 shadingModel) noexcept;

// id가 GBuffer를 읽는가다(UE GetGBufferMask — Shared/SceneSupplyLayout.h SceneTextureGBufferMask).
ROCKS_RENDERER_API bool SceneTextureIdReadsGBuffer(uint32 sceneTextureId) noexcept;

// 머티리얼 traits의 scene texture id 집합(usedSceneTextures — id마다 1 << id)에 GBuffer id가
// 있는가다. 렌더러가 Forward+ view의 GBuffer 읽기 Warning에 쓴다(28.7.1절). 예: 1 << 8(WorldNormal)
// → 참, 1 << 1(SceneDepth) → 거짓.
ROCKS_RENDERER_API bool SceneTexturesReadGBuffer(uint32 usedSceneTextures) noexcept;

// 같은 집합에 AmbientOcclusion id(24)가 있는가다. 렌더러가 화면 AO를 scene 공급 pass에 묶을지
// 고른다(28.7.1절 — 읽지 않으면 흰 1×1). 예: 1 << 24 → 참, 1 << 8 → 거짓.
ROCKS_RENDERER_API bool SceneTexturesReadAmbientOcclusion(uint32 usedSceneTextures) noexcept;

// 같은 집합에 CustomDepth id(13)·CustomStencil id(25)가 있는가다. 렌더러가 custom depth 자원을
// scene 공급 pass에 묶을지 고른다(51.9.5절 PP6b — 읽지 않으면 0인 1×1).
ROCKS_RENDERER_API bool SceneTexturesReadCustomDepth(uint32 usedSceneTextures) noexcept;
ROCKS_RENDERER_API bool SceneTexturesReadCustomStencil(uint32 usedSceneTextures) noexcept;

// 깊이를 attachment로 묶은 채 읽는 pass가 깊이 사본을 읽어야 하는가다(53.7절 — OpenGL 계열은 같은
// 텍스처를 attachment와 SRV로 함께 쓰면 결과가 정의되지 않는다). sameTexture는 attachment와 읽는
// 텍스처가 같은가다(MSAA view는 resolve된 깊이를 읽으므로 거짓이다).
// 예: (OpenGL, true) → 참, (D3D12, true) → 거짓, (OpenGL, false) → 거짓.
ROCKS_RENDERER_API bool SceneDepthReadNeedsCopy(graphics::Backend backend,
                                                bool sameTexture) noexcept;

// 면 법선을 구할 texel과 네 이웃의 device Z다. view 사각형 밖 이웃은 has 값을 거짓으로 둔다.
struct SceneDepthNeighborhood {
    double center = 0.0;
    double left = 0.0;
    double right = 0.0;
    double up = 0.0;
    double down = 0.0;
    bool hasLeft = true;
    bool hasRight = true;
    bool hasUp = true;
    bool hasDown = true;
};

// 깊이로 되살린 면 법선이다(world, 카메라 쪽 단위 벡터 — 53.7절, UE
// ReconstructNormalFromDepthBuffer). decal이 GBuffer 법선 없이 WorldNormal을 읽을 때의 값이다.
// 축마다 깊이 차가 작은 이웃을 쓴다. svPosition은 texel 중심의 픽셀 위치다. 예: 카메라를 마주 본
// 벽(깊이가 모두 같음)이면 −ViewForward다.
ROCKS_RENDERER_API Vec3d SceneGeometricNormal(const Vec2d& svPosition,
                                              const SceneDepthNeighborhood& depths,
                                              const Mat4d& clipToTranslatedWorld,
                                              const SceneSupplyView& view) noexcept;

// GBuffer id의 값이다(UE DecodeGBufferData(bGetNormalizedNormal 거짓)와 SceneTextureLookup
// 비-Substrate 갈래 — 28.7.1절): 법선은 A.rgb × 2 − 1(정규화 안 함), GBufferAO = C.a, customData는
// D 모델만, Eye는 metallic 0, specularColor = lerp(0.08 × specular, baseColor, metallic),
// diffuseColor = baseColor × (1 − metallic)이다. 스칼라 id는 네 채널 복제다. GBuffer id가 아니면
// 0이다. 0 표본(검정)은 UE 대체 값이 된다: WorldNormal (−1, −1, −1, 0), ShadingModelColor (0.1,
// 0.1, 0.2, 1), 나머지 0.
ROCKS_RENDERER_API Vec4d SceneGBufferLookupValue(uint32 sceneTextureId,
                                                 const SceneGBufferSample& sample) noexcept;

// SceneTextureLookup 값이다: SceneDepth·CustomDepth·CustomStencil·AmbientOcclusion id는 그 값 복제,
// SeparateTranslucency id는 1(UE "todo" 값), GBuffer id는 SceneGBufferLookupValue(inputs.gbuffer),
// 나머지는 0이다.
ROCKS_RENDERER_API Vec4d SceneTextureLookupValue(uint32 sceneTextureId,
                                                 const SceneTextureLookupInputs& inputs) noexcept;

// DBuffer A·B·C 저장 byte다(Forward+ DBuffer — A는 RGBA8UnormSrgb라 rgb가 sRGB 인코딩, B·C는
// RGBA8Unorm, r·g·b·a 순).
struct SceneDBufferTexels {
    uint8 a[4] = {};
    uint8 b[4] = {};
    uint8 c[4] = {};
};

// DBuffer B의 법선 0 저장 값이다(UE 128/255 — clear 값).
inline constexpr double SceneDBufferNormalZero = 128.0 / 255.0;

// DBuffer A·B·C의 point 표본 값이다(GPU Load가 내는 float — A는 sRGB 해독한 선형 rgb와 alpha ÷
// 255, B·C는 ÷ 255). 기본값은 clear 값(decal이 없는 texel)이다.
struct SceneDBufferSample {
    Vec4d a = Vec4d(0.0, 0.0, 0.0, 1.0);
    Vec4d b = Vec4d(SceneDBufferNormalZero, SceneDBufferNormalZero, SceneDBufferNormalZero, 1.0);
    Vec4d c = Vec4d(0.0, 0.0, 0.0, 1.0);
};

// DBuffer byte 셋을 GPU Load 값으로 바꾼다(self-test가 DBuffer readback에서 부른다).
// 예: texels.b = {128, 255, 0, 255} → b = (128/255, 1, 0, 1).
ROCKS_RENDERER_API SceneDBufferSample
SceneDBufferSampleOf(const SceneDBufferTexels& texels) noexcept;

// 머티리얼 DBuffer 조회 값이다(28.7.2절 RS5f2b — UE MaterialExpressionDBufferTextureLookup과
// DecodeDBufferData): decal을 받지 않으면 (0, 0, 0, 1), 색인 0 = (A.rgb, A.a), 1 = (B.rgb × 2 −
// 256/255, B.a), 2 = (C.b, C.r, C.g, C.a)(roughness·metallic·specular·opacity), 그 밖은 (0, 0, 0,
// 1)이다. clear 값(기본 SceneDBufferSample)은 세 색인 모두 (0, 0, 0, 1)이다.
// 예: b = (1, 128/255, 0, 0.5) → 색인 1 = (254/255, 0, −256/255, 0.5).
ROCKS_RENDERER_API Vec4d SceneDBufferLookupValue(uint32 dbufferIndex,
                                                 const SceneDBufferSample& sample,
                                                 bool receivesDecals) noexcept;

} // namespace rocks::render
