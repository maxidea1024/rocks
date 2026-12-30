#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <RenderData/MaterialEnums.h>
#include <RenderData/RenderDecalDesc.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>

// decal 그리기 규칙과 CPU 참조다(Docs/Design/Renderer 30.5절 — UE DecalRenderingCommon.cpp(DRC)·
// DecalRenderingShared.cpp(DRS)·PostProcessDeferredDecals.cpp(PDD)·DBufferDecalShared.ush(DBS)·
// DeferredDecal.usf(DD)). 블렌드 desc·stage·대상 모드·쓰기 mask·블렌드 상태는 렌더러 pass(RS7d2–
// RS7d4)가 그대로 쓰고, 정렬·가시성·fade·SvPositionToDecal·DBuffer 인코딩·법선 변환은 pass와 시험의
// 참조다. 모바일 갈래(UE Mobile·MobileBeforeLighting stage)와 DBuffer mask는 없다.
//
// 사용 예(decal 하나의 BeforeLighting 그리기 상태):
//   const DecalBlendDesc desc = ComputeDecalBlendDesc(traits.blendMode, traits.decalWrites,
//                                                     DecalPath::GBuffer);
//   if (DecalStageCompatible(desc, DecalRenderStage::BeforeLighting)) {
//       const DecalRenderTargetMode mode =
//           DecalRenderTargetModeOf(desc, DecalRenderStage::BeforeLighting);
//       graphics::ColorTargetBlend targets[DecalMaxRenderTargets];
//       const uint32 count = DecalBlendStates(desc, DecalRenderStage::BeforeLighting, mode,
//       targets);
//   }
namespace rocks::render {

// decal을 그리는 frame 위치다(UE EDecalRenderStage 값 — DecalRenderingCommon.h:35, 모바일 3·4
// 없음).
enum class DecalRenderStage : uint8 {
    None = 0,
    // DBuffer decal(Forward+ — base pass 앞).
    BeforeBasePass = 1,
    // GBuffer decal(Deferred — 조명 앞).
    BeforeLighting = 2,
    // emissive decal(Forward+ — base pass 뒤 SceneColor).
    Emissive = 5,
    // AO decal(Deferred — 화면 AO 뒤).
    AmbientOcclusion = 6
};

// DecalBlendDesc::renderStageMask에서 stage의 비트다.
constexpr uint8 DecalStageBit(DecalRenderStage stage) noexcept {
    return static_cast<uint8>(1u << static_cast<uint32>(stage));
}

// stage 비트 수(stage mask의 비트 위치 상한 — UE EDecalRenderStage::Num)다.
inline constexpr uint32 DecalRenderStageBitCount = 7;

// decal이 쓰는 대상 묶음이다(UE EDecalRenderTargetMode 값 — DecalRenderingCommon.h:60).
enum class DecalRenderTargetMode : uint8 {
    None = 0,
    // DBuffer A·B·C.
    DBuffer = 1,
    // SceneColor(emissive)·GBuffer A(법선)·B(metallic·specular·roughness)·C(base color).
    SceneColorAndGBuffer = 2,
    // SceneColor·GBuffer B·C(법선을 읽는 decal용).
    SceneColorAndGBufferNoNormal = 3,
    // SceneColor(emissive)만.
    SceneColor = 4,
    // 화면 AO(R)만.
    AmbientOcclusion = 5
};

// 대상 묶음의 최대 색 대상 수다(UE GetRenderTargetCount 최댓값 — DBuffer mask 없음).
inline constexpr uint32 DecalMaxRenderTargets = 4;

// decal 블렌드 desc다(UE FDecalBlendDesc — DecalRenderingCommon.h:17). blendMode는 desc가 바꾼 뒤의
// 값(Translucent·AlphaComposite·Modulate)이다.
struct DecalBlendDesc {
    BlendMode blendMode = BlendMode::Translucent;
    // 1 << DecalRenderStage 합이다.
    uint8 renderStageMask = 0;
    bool writeBaseColor = false;
    bool writeNormal = false;
    // roughness·specular·metallic 묶음(UE bWriteRoughnessSpecularMetallic)이다.
    bool writeRoughness = false;
    bool writeEmissive = false;
    bool writeAmbientOcclusion = false;
};

// UE FDecalBlendDesc::Packed와 같은 비트 배치다(BlendMode 8비트, stage mask 8비트, 쓰기 다섯,
// DBuffer mask 0 — 정렬 키).
ROCKS_RENDERER_API uint32 PackDecalBlendDesc(const DecalBlendDesc& desc) noexcept;

// view가 decal을 받는 방식이다.
enum class DecalPath : uint8 {
    // base pass 뒤에 GBuffer와 장면 색에 블렌드한다.
    GBuffer,
    // prepass 뒤에 DBuffer에 모으고 base pass가 표면에 적용한다.
    DBuffer
};

// view의 decal 경로다. Forward+와 다층 저장 Deferred view(Docs/Design/LayeredSurface 8.10절)는
// 블렌드할 GBuffer가 없어 DBuffer다.
constexpr DecalPath DecalPathOf(RenderPath path, bool layeredSurface) noexcept {
    return path == RenderPath::ForwardPlus || layeredSurface ? DecalPath::DBuffer
                                                             : DecalPath::GBuffer;
}

// 머티리얼 블렌드 모드·decal 쓰기(MaterialDecalWrite* 비트)와 view의 decal 경로에서 desc를
// 만든다(UE ComputeDecalBlendDesc·FinalizeBlendDesc — DRC:31–131). DBuffer 경로: Modulate도
// Translucent이고, base color·법선·roughness는 BeforeBasePass, emissive는 Emissive stage다.
// GBuffer 경로는 BeforeLighting이다. AO는 경로와 무관하게 AmbientOcclusion 비트이고,
// DBuffer 경로에서 emissive만 쓰는 decal도 BeforeLighting 비트를 갖는다(UE 그대로 — 정렬 키가 같게.
// DBuffer 경로는 BeforeLighting stage를, Forward+는 AO stage를 그리지 않는다, 30.5절 개정 132).
// AlphaComposite는 법선을 쓰지 않는다.
ROCKS_RENDERER_API DecalBlendDesc ComputeDecalBlendDesc(BlendMode materialBlend, uint8 decalWrites,
                                                        DecalPath path) noexcept;

// stage가 desc의 stage 집합에 있는가다(UE IsCompatibleWithRenderStage).
ROCKS_RENDERER_API bool DecalStageCompatible(const DecalBlendDesc& desc,
                                             DecalRenderStage stage) noexcept;

// desc의 기본 stage(BeforeBasePass·BeforeLighting 가운데 있는 것, 없으면 None — UE
// GetBaseRenderStage)다.
ROCKS_RENDERER_API DecalRenderStage DecalBaseRenderStage(const DecalBlendDesc& desc) noexcept;

// stage의 대상 묶음이다(UE GetRenderTargetMode — BeforeLighting은 법선을 쓰면 SceneColorAndGBuffer,
// 아니면 NoNormal).
ROCKS_RENDERER_API DecalRenderTargetMode DecalRenderTargetModeOf(const DecalBlendDesc& desc,
                                                                 DecalRenderStage stage) noexcept;

// 대상 묶음의 색 대상 수다(UE GetRenderTargetCount — DBuffer 3).
ROCKS_RENDERER_API uint32 DecalRenderTargetCount(DecalRenderTargetMode mode) noexcept;

// 대상마다 쓰는가의 비트(MRT i = 1 << i — UE GetRenderTargetWriteMask)다. 생성 원문의
// DECAL_OUT_MRT0..3과 같다.
ROCKS_RENDERER_API uint32 DecalRenderTargetWriteMask(const DecalBlendDesc& desc,
                                                     DecalRenderStage stage,
                                                     DecalRenderTargetMode mode) noexcept;

// 대상마다의 블렌드 상태를 out에 채우고 그 수(DecalRenderTargetCount)를 준다(UE GetDecalBlendState
// — DRC:356–930의 표를 규칙으로: 쓰지 않는 대상은 쓰기 mask None). 표에 없는 조합(쓰는 대상이
// 없음·AlphaComposite 법선 — UE ensure)이나 out이 작으면 0이다.
ROCKS_RENDERER_API uint32 DecalBlendStates(const DecalBlendDesc& desc, DecalRenderStage stage,
                                           DecalRenderTargetMode mode,
                                           Span<graphics::ColorTargetBlend> out) noexcept;

// 정렬 항목이다(UE FVisibleDecal의 정렬 칸 — 머티리얼·decal은 id 번호).
struct DecalSortKey {
    int32 sortOrder = 0;
    DecalBlendDesc desc;
    uint32 material = 0;
    uint32 decal = 0;
};

// a가 b보다 먼저 그려지는가다(UE SortDecalList — DRS:457–487: sortOrder 오름차순 → 법선을 쓰는
// decal 먼저 → packed desc 내림차순 → 머티리얼 내림차순 → decal 내림차순, UE 포인터 비교 B < A를
// id로).
ROCKS_RENDERER_API bool DecalSortsBefore(const DecalSortKey& a, const DecalSortKey& b) noexcept;

// view 하나에서 본 decal이다(UE BuildVisibleDecalList — DRS:489–576).
struct DecalVisibility {
    bool visible = false;
    // 보수 반지름 = √(Σ scaled 축 길이²)(cm)다.
    double conservativeRadius = 0.0;
    // 화면 크기 fade alpha(0..1 — 원근이고 fadeScreenSize ≠ 0일 때만 1 미만)다.
    float fadeAlpha = 1.0f;
};

// 보수 반지름이 이보다 작으면 버린다(UE SMALL_NUMBER).
inline constexpr double DecalSmallRadius = 1.0e-8;
// 화면 크기 fade의 경험 계수(UE FadeCoeffScale — DRS:449)와 r.Decal.FadeScreenSizeMult 기본값이다.
inline constexpr float DecalFadeCoefficientScale = 600.0f;
inline constexpr float DecalFadeScreenSizeMultiplier = 1.0f;

struct RenderView;

// view 밖의 decal을 빼는가다. 광선은 view 밖의 것도 만나므로 경로 추적은 빼지 않는다
// (Docs/Design/RayScene 10.15.2절).
enum class DecalCulling : uint8 {
    Frustum,
    None
};

// decal이 view에 보이는가와 fade alpha다. 표시 끔·frustum 밖(구 판정)·반지름 아주 작음·fade alpha
// ≤ 0이면 visible 거짓이다.
ROCKS_RENDERER_API DecalVisibility
ComputeDecalVisibility(const RenderDecalDesc& decal, const RenderView& view,
                       DecalCulling culling = DecalCulling::Frustum) noexcept;

// 화면 크기 fade alpha다(UE CalculateDecalFadeAlpha — DRS:438–455, float 계산 그대로).
// viewToClip00은 view의 viewToClip[0][0], viewWidth는 render 폭(픽셀)이다.
ROCKS_RENDERER_API float ComputeDecalFadeAlpha(float fadeScreenSize, const Mat4d& decalToWorld,
                                               const Vec3d& viewOrigin, double viewToClip00,
                                               int32 viewWidth, float multiplier) noexcept;

// decal 수명 페이드 매개변수다(UE InitializeFadingParameters — 30.5절 데이터 문단).
struct DecalFadeParameters {
    float invFadeDuration = -1.0f;
    float fadeStartDelayNormalized = 1.0f;
    float invFadeInDuration = 1.0f;
    float fadeInStartDelayNormalized = 0.0f;
};

ROCKS_RENDERER_API DecalFadeParameters
ComputeDecalFadeParameters(const RenderDecalDesc& decal) noexcept;

// 수명 alpha다(UE DRS:309–313 — time이 0이면 1: 시계가 없는 capture view). 곱·min은 UE처럼
// double이고 time은 view 시간(float)이다.
ROCKS_RENDERER_API float ComputeDecalLifetimeAlpha(const DecalFadeParameters& fade,
                                                   float time) noexcept;

// decal 행렬 계산 결과다(translated world — 카메라 상대, double).
struct DecalTransforms {
    // decal local(−1..1 box) → clip(UE FrustumComponentToClip — ComputeComponentToClipMatrix).
    Mat4d decalToClip;
    // SvPosition(픽셀 xy·device z·1) → decal local 동차(UE SvPositionToDecal — DRS:257–275,
    // jitter가 든 clip → translated world 역행렬).
    Mat4d svPositionToDecal;
    // decal local → translated world(법선 변환·object 위치 — UE DecalToWorld 상대 행렬)와 그
    // 역행렬이다.
    Mat4d decalToTranslatedWorld;
    Mat4d translatedWorldToDecal;
    // 1 ÷ 축 scale(UE DecalToWorldInvScale)이다.
    Vec3d invScale;
    // decal X축 단위 벡터(UE DecalOrientation — object 방향)다. Rocks decal 변환은 행렬이라 scale
    // 행 0을 정규화한다 — X scale이 음수면 UE(회전 축 GetUnitAxis)와 부호가 반대다(Rocks
    // 차이, 30.5절 개정 137).
    Vec3d orientation;
};

// 오류(InvalidArgument): decal 행렬이 역행렬을 갖지 않음(축 scale 0), view render 크기가 0.
ROCKS_RENDERER_API Result<DecalTransforms> ComputeDecalTransforms(const Mat4d& decalToWorld,
                                                                  const RenderView& view) noexcept;

// 그리기 래스터·깊이 판정이다(PDD:733–745·DRC:955–970).
struct DecalRasterState {
    // 눈이 decal 보수 구(반지름 × 1.05 + near × 2) 안이다 — 앞면 제거·깊이 검사 없음.
    bool inside = false;
    graphics::CullMode cull = graphics::CullMode::Back;
    // 깊이 검사(밖일 때 — reversed-Z GreaterEqual)다.
    bool depthTest = true;
};

// view의 감김 반전이다(UE FViewInfo::bReverseCulling = WorldToView 행렬식 < 0 — SceneView.cpp:1000,
// 30.5절 개정 148). translated world → view의 행렬식을 본다(평행이동은 행렬식을 바꾸지 않는다).
// cube face view(UE CalcCubeFaceViewRotationMatrix — right = up × dir)는 양수라 거짓이다.
ROCKS_RENDERER_API bool ViewReverseCulling(const RenderView& view) noexcept;

// viewReverseCulling은 view의 감김 반전(ViewReverseCulling)이다.
ROCKS_RENDERER_API DecalRasterState ComputeDecalRasterState(const Mat4d& decalToWorld,
                                                            double conservativeRadius,
                                                            const RenderView& view,
                                                            bool viewReverseCulling) noexcept;

// SvPosition을 decal local로 바꾼다(동차 나눔 포함 — DD). |결과| > 1이면 decal 밖이다.
ROCKS_RENDERER_API Vec3d SvPositionToDecalLocal(const Mat4d& svPositionToDecal, double x, double y,
                                                double deviceZ) noexcept;

// decal 픽셀 식(DD:150–185)이다: decal UV = (local × 0.5 + 0.5).zy, fading = saturate(4 − 4|x' × 2
// − 1|) × fadeAlpha(x' = local.x × 0.5 + 0.5).
struct DecalPixel {
    float u = 0.0f;
    float v = 0.0f;
    float fading = 0.0f;
};

ROCKS_RENDERER_API DecalPixel ComputeDecalPixel(const Vec3d& decalLocal, float fadeAlpha) noexcept;

// decal 법선(tangent 공간 — 머티리얼 출력)을 world로 바꾼다(UE MT:4225–4237: normalize(mul((−n.z ×
// invScale.x, n.y × invScale.y, n.x × invScale.z), DecalToWorld 3×3))).
ROCKS_RENDERER_API Vec3d TransformDecalNormal(const Vec3d& normal, const Vec3d& invScale,
                                              const Mat4d& decalToTranslatedWorld) noexcept;

// DBuffer 값이다(UE EncodeDBufferData — DBS:400–414).
struct DBufferTexels {
    Vec4 a;
    Vec4 b;
    Vec4 c;
};

// 인코딩: A = (base color, 색 opacity), B = (n × 0.5 + 128/255, 법선 opacity), C = (metallic,
// specular, roughness, roughness opacity)다.
ROCKS_RENDERER_API DBufferTexels EncodeDBuffer(const Vec3& baseColor, const Vec3& worldNormal,
                                               float metallic, float specular, float roughness,
                                               const Vec3& opacity) noexcept;

// base pass가 DBuffer를 표면에 적용한다(UE DecodeDBufferData·ApplyDBufferData — DBS:417–440·
// 508–527). response는 MaterialDecalResponse* 비트다. 입력 DBuffer는 블렌드가 끝난 값이다
// (premultiplied 색·1 − 누적 opacity가 alpha).
struct DBufferSurface {
    Vec3 baseColor;
    Vec3 subsurfaceColor;
    Vec3 worldNormal;
    float roughness = 0.5f;
    float metallic = 0.0f;
    float specular = 0.5f;
};

ROCKS_RENDERER_API void ApplyDBuffer(const DBufferTexels& dbuffer, uint8 response,
                                     DBufferSurface& surface) noexcept;

// view에서 그릴 decal 하나다(30.5절 RS7d2 — BuildViewDecals가 채운다).
struct ViewDecal {
    RenderDecalId id;
    RenderMaterialId material;
    DecalBlendDesc desc;
    int32 sortOrder = 0;
    float fadeAlpha = 1.0f;
    float lifetimeAlpha = 1.0f;
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    DecalTransforms transforms;
    DecalRasterState raster;
};

// 그리지 않는 decal의 원인이다(렌더러가 decal마다 원인이 바뀔 때 로그 — 30.5절 RS7d2).
enum class DecalSkipReason : uint8 {
    // 머티리얼이 없거나 표에 없다(Error — 계약 위반).
    MissingMaterial,
    // 머티리얼이 DeferredDecal 영역이 아니다(Error — 계약 위반).
    NotDecalMaterial,
    // 머티리얼을 그릴 수 없다(Skip — 미지원·묶음 불완전·자원 실패, Warning).
    MaterialNotDrawable,
    // 머티리얼이 아직 준비 중이다(Wait — 로그 없음, 준비되면 그린다).
    MaterialPending,
    // decal 행렬이 역행렬을 갖지 않는다(Warning).
    DegenerateTransform
};

ROCKS_RENDERER_API const char* DecalSkipReasonName(DecalSkipReason reason) noexcept;

struct DecalSkip {
    RenderDecalId id;
    DecalSkipReason reason = DecalSkipReason::MissingMaterial;
};

class RenderDecalTable;
class RenderMaterialTable;

// view에서 그릴 decal 목록을 만든다(30.5절 RS7d2 — 표시·frustum·fade로 거른 뒤 머티리얼·행렬을
// 본다. 보이지 않는 decal은 out에도 skipped에도 없다). 순서는 표 행 순서다(stage마다 정렬은
// SortStageDecals). path는 DecalPathOf로 정한 view의 decal 경로다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void>
BuildViewDecals(const RenderDecalTable& decals, const RenderMaterialTable& materials,
                const RenderView& view, DecalPath path, bool viewReverseCulling,
                Array<ViewDecal>& out, Array<DecalSkip>& skipped,
                DecalCulling culling = DecalCulling::Frustum) noexcept;

// stageMask(DecalStageBit의 합) 가운데 하나라도 있는 decal의 번호를 UE 정렬 순서로 order에
// 채운다(DecalSortsBefore — 머티리얼·decal 비교는 slot index). 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> SortDecals(Span<const ViewDecal> decals, uint8 stageMask,
                                           Array<uint32>& order) noexcept;

// stage 하나의 decal만 정렬한다.
ROCKS_RENDERER_API Result<void> SortStageDecals(Span<const ViewDecal> decals,
                                                DecalRenderStage stage,
                                                Array<uint32>& order) noexcept;

// 정렬 목록을 같은 대상 모드의 연속 구간으로 나눌 때 다음 구간의 끝(제외)이다(UE PDD:806–830 —
// 구간 안 decal 수가 DecalMaxBatch를 넘으면 끊는다). begin < order 크기여야 한다.
inline constexpr uint32 DecalMaxBatch = 128;
ROCKS_RENDERER_API uint32 DecalBatchEnd(Span<const ViewDecal> decals, Span<const uint32> order,
                                        DecalRenderStage stage, uint32 begin) noexcept;

// view decal 가운데 stage에 맞는 것이 하나라도 있는가다(30.5절 RS7d3 — Forward+ view에
// BeforeBasePass decal이 있으면 DBuffer를 만든다. depth prepass 강제는 설정 render.dbuffer의 정적
// 결정이다 — 개정 148).
ROCKS_RENDERER_API bool ViewHasDecalStage(Span<const ViewDecal> decals,
                                          DecalRenderStage stage) noexcept;

// 대상 블렌드 상태가 모두 같은가다(30.5절 RS7d3). 다르면 장치의 독립 블렌드가 있어야 그릴 수
// 있다. 빈 목록·대상 하나는 참이다.
ROCKS_RENDERER_API bool
DecalBlendStatesUniform(Span<const graphics::ColorTargetBlend> blends) noexcept;

} // namespace rocks::render
