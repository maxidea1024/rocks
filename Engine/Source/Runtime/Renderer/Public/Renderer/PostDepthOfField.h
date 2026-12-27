#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <RenderData/PostDepthOfFieldSettings.h>
#include <RenderData/ViewDepthOfFieldSettings.h>
#include <Renderer/RenderView.h>
#include <RendererShaders/DepthOfFieldShaderTypes.h>

// 피사계 심도(DOF)의 켜는 조건, 렌즈·조리개 모델, pass 계획이다(Docs/Design/Renderer 51.5절 PP2 —
// UE DiaphragmDOF FPhysicalCocModel·FBokehModel·AddPasses의 CPU 쪽). GPU pass는
// Renderer/PostDepthOfFieldGpu.h다. CoC 반경은 음수가 전경(초점보다 가까움), 양수가 배경이고, 모델
// 값은 가로 viewport UV 단위라 basis(픽셀 폭)를 곱해 픽셀로 바꾼다.
//
// 사용 예:
//   if (render::DepthOfFieldEnabled(view)) {
//       const render::DepthOfFieldCocModel coc = render::MakeDepthOfFieldCocModel(view);
//       const render::DepthOfFieldPlan plan = render::PlanDepthOfField(view, coc);
//       if (plan.enabled) { /* pass를 넣는다 */ }
//   }
namespace rocks::render {

// 설정 render.depth_of_field.*와 ViewDepthOfFieldSettings의 범위다.
inline constexpr int32 MaxDepthOfFieldQuality = 4;
inline constexpr int32 MaxDepthOfFieldResolutionDivisor = 2;
inline constexpr int32 MaxDepthOfFieldAccumulatorQuality = 2;
inline constexpr int32 MaxDepthOfFieldPostfilterMethod = 2;
inline constexpr int32 MinDepthOfFieldRingCount = 3;
inline constexpr int32 MaxDepthOfFieldRingCount = 5;
inline constexpr int32 MaxDepthOfFieldMipCount = 4;
inline constexpr int32 MaxDepthOfFieldForegroundCompositing = 1;
inline constexpr int32 MaxDepthOfFieldBackgroundCompositing = 2;
inline constexpr float MinDepthOfFieldScatterCocRadius = 3.0f;
inline constexpr float MaxDepthOfFieldScatterCocRadius = 16384.0f;
inline constexpr int32 MaxDepthOfFieldRecombineQuality = 2;

// CoC 타일 한 변(gather 픽셀)과 한 dilate pass의 표본 반경 상한(타일)이다.
inline constexpr int32 DepthOfFieldTileSize = 8;
inline constexpr int32 MaxDepthOfFieldDilateRadius = 3;
// 닿지 않는 CoC 반경의 표지 값이다(half float로 옮길 수 있다 — UE EXTREMELY_LARGE_COC_RADIUS).
inline constexpr float DepthOfFieldUnreachableRadius = 16384.0f;

// 품질 설정과 렌즈 값의 범위 검사다(ValidateViewDesc가 부른다). 위반이면 영어 이유, 아니면
// nullptr이다.
ROCKS_RENDERER_API const char*
ValidateDepthOfFieldSettings(const ViewDepthOfFieldSettings& settings,
                             const PostDepthOfFieldSettings& lens) noexcept;

// 이 view가 DOF를 그리는가다(UE DiaphragmDOF::IsEnabled — show flag, 품질 > 0, 설정 켬, 초점 거리나
// 거리 흐림 반경 > 0). 후처리를 끈 보기·직교 view·DOF 가시화 view와 아래가 참인 view는 거짓이다.
ROCKS_RENDERER_API bool DepthOfFieldEnabled(const RenderView& view) noexcept;

// 경로 추적 view가 DOF를 그리는 대신 렌즈에서 광선을 쏘는가다(Docs/Design/RayScene 11.3절): 그
// 설정(post.pathTracing.referenceDepthOfField)을 켰고, 끄면 DOF를 그렸을 view이고, 초점 거리와
// f-stop이 0보다 크다. 거리 흐림만 켠 view는 거짓이다.
ROCKS_RENDERER_API bool ReferenceDepthOfFieldEnabled(const RenderView& view) noexcept;

// 이 view가 DOF 대신 가시화(51.5.11절 PP2f)를 그리는가다: 가시화 표시를 켰고, 그 표시가 없었다면
// DOF를 그렸을 view다.
ROCKS_RENDERER_API bool DepthOfFieldVisualized(const RenderView& view) noexcept;

// 렌즈의 흐림(circle of confusion) 모델이다. 길이는 cm, 반경은 가로 viewport UV다.
struct DepthOfFieldCocModel {
    float sensorWidth = 0.0f;
    float sensorHeight = 0.0f;
    // 그리는 화면의 폭 ÷ 높이 × aspectRatioScalar다.
    float renderAspect = 1.0f;
    // 세로 화각으로 정한 초점 거리(렌즈 focal length)다.
    float focalLength = 0.0f;
    float fstop = 0.0f;
    float squeeze = 1.0f;
    // 초점을 맞춘 거리다.
    float focusDistance = 0.0f;
    // 무한히 먼 배경의 CoC 반경(자르기 전)이다.
    float infinityRadius = 0.0f;
    // 반경 한도다(전경은 0 이하, 배경은 0 이상).
    float minForegroundRadius = 0.0f;
    float maxBackgroundRadius = 0.0f;
    // 거리 흐림의 최대 반경과 1 ÷ 절반 거리(cm)다. 거리 흐림이 없으면 둘 다 0이다.
    float depthBlurRadius = 0.0f;
    float depthBlurExponent = 0.0f;
    // 렌즈 통의 반경·길이다. 반경은 조리개보다 늘 크다.
    float barrelRadius = 0.0f;
    float barrelLength = 0.0f;
    // 초점이 맞은 것으로 보는 배경의 반경이다(ViewDesc::depthOfFieldInFocusDistance). 음수면 끈
    // 것이다.
    float inFocusRadius = -1.0f;
};

// view의 투영·post.depthOfField·depthOfFieldSettings로 렌즈 모델을 만든다(UE
// FPhysicalCocModel::Compile과 SceneView.cpp의 DepthBlur 보정). 원근 view만 뜻이 있다.
ROCKS_RENDERER_API DepthOfFieldCocModel MakeDepthOfFieldCocModel(const RenderView& view) noexcept;

// 머티리얼 노드 DepthOfFieldFunction의 전이 거리 최솟값(cm)이다(UE SceneRendering.cpp 0.01).
inline constexpr float MinDepthOfFieldTransition = 0.01f;

// 머티리얼 노드 DepthOfFieldFunction이 쓰는 단순 원형 렌즈 값이다(51.5.9절 PP2d — UE
// CircleDofHalfCoc). 위 렌즈 모델과 달리 조리개 squeeze·화면 비율을 보지 않고 half 해상도 픽셀이다.
struct CircleDepthOfField {
    // 무한 배경의 흐림 반경이다. 셰이더가 (z − 초점) ÷ z를 곱한다.
    float radius = 0.0f;
    // 1 ÷ 거리 흐림 절반 거리(cm)와 거리 흐림 최대 반경이다.
    float blurExponent = 1.0f;
    float blurRadius = 0.0f;
};

// view의 렌즈로 위 값을 만든다. DOF를 끈 view(표시 끔·품질 0·설정 끔·초점 거리 0), 렌즈에서 광선을
// 쏘는 view, 뜻이 없는 렌즈(조리개 0, 초점 거리 = 초점 길이)는 기본값이라 반경이 0이다.
ROCKS_RENDERER_API CircleDepthOfField MakeCircleDepthOfField(const RenderView& view) noexcept;

// view 깊이(cm)의 CoC 반경 × basis다(UE DepthToResCocRadius).
//   DepthOfFieldCocRadius(model, model.focusDistance, 960.0f) == 0 (거리 흐림이 없을 때)
ROCKS_RENDERER_API float DepthOfFieldCocRadius(const DepthOfFieldCocModel& model, float depth,
                                               float basis) noexcept;

// 무한히 먼 배경과 가까운 평면(nearPlane, cm)의 CoC 반경 × basis다. 각각 0 이상, 0 이하다(렌즈
// 안쪽에 초점을 둔 극단 설정은 부호가 뒤집힐 수 있다 — UE와 같다).
ROCKS_RENDERER_API float DepthOfFieldMaxBackgroundRadius(const DepthOfFieldCocModel& model,
                                                         float basis) noexcept;
ROCKS_RENDERER_API float DepthOfFieldMinForegroundRadius(const DepthOfFieldCocModel& model,
                                                         float nearPlane, float basis) noexcept;

// Petzval 렌즈의 소용돌이 bokeh 값이다(51.5.10절 PP2e — UE Petzval*). 자리는 화면 가운데가 0, 끝이
// ±1이다.
struct DepthOfFieldPetzvalModel {
    // 양수면 흐림 모양이 화면 가운데를 보는 방향으로, 음수면 그에 수직인 방향으로 좁아진다.
    float strength = 0.0f;
    float falloff = 1.0f;
    // 변환하지 않는 가운데 사각형의 반 크기와 그 모서리 반경이다.
    float boxExtents[2] = {};
    float boxRadius = 0.0f;

    bool Active() const noexcept {
        return strength != 0.0f;
    }
};

ROCKS_RENDERER_API DepthOfFieldPetzvalModel
MakeDepthOfFieldPetzvalModel(const PostDepthOfFieldSettings& lens) noexcept;

// 렌즈 통과 matte box가 흐림 모양을 가리는 값이다(51.5.10절 PP2e — UE DOFVignetteCommon.ush). 통 끝
// 면 위의 자리(cm)로 판정한다. 그 면의 방향은 화면과 반대다.
struct DepthOfFieldVignetteModel {
    // 가림판 하나다. 화면 자리 p의 점은 dot(면 위 자리, direction) > limit + rise × dot(p × slope,
    // direction)이면 가려진다. 기본값은 아무것도 가리지 않는다.
    struct Flag {
        float direction[2] = {};
        float limit = 1.0f;
        float rise = 0.0f;
    };

    bool active = false;
    float barrelRadius = 0.0f;
    float barrelLength = 0.0f;
    // 통 끝 면에서 본 조리개 반경 = apertureBase + apertureSlope × 부호 있는 CoC 반경(픽셀)이다.
    float apertureBase = 0.0f;
    float apertureSlope = 0.0f;
    // 화면 끝(±1)을 보는 시선의 기울기다.
    float slope[2] = {};
    Flag flags[PostDepthOfFieldSettings::MaxMatteBoxFlags];
};

// basis는 CoC 반경을 재는 기준 폭(픽셀)이다. 통 길이와 가림판 길이가 모두 0이면 active가 거짓이고
// 나머지 값은 아무것도 가리지 않는다.
ROCKS_RENDERER_API DepthOfFieldVignetteModel MakeDepthOfFieldVignetteModel(
    const PostDepthOfFieldSettings& lens, const DepthOfFieldCocModel& model, float basis) noexcept;

// 조리개 모양이다(UE EBokehShape).
enum class DepthOfFieldBokehShape : uint8 {
    Circle = 0,
    StraightBlades = 1,
    RoundedBlades = 2,
};

// 조리개(bokeh) 모델이다(UE FBokehModel). 어느 모양이든 넓이가 같은 CoC 원과 같다.
struct DepthOfFieldBokehModel {
    DepthOfFieldBokehShape shape = DepthOfFieldBokehShape::Circle;
    // CoC 반경 → 외접원·내접원 반경 배율이다.
    float radiusToCircumscribed = 1.0f;
    float radiusToIncircle = 1.0f;
    // 날 수(원이면 0)와 회전(라디안)이다.
    int32 bladeCount = 0;
    float rotation = 0.0f;
    // RoundedBlades만: 날 원의 반경과 그 중심이 bokeh 중심에서 떨어진 거리다.
    float bladeRadius = 0.0f;
    float bladeCenterOffset = 0.0f;
    float squeeze = 1.0f;

    bool operator==(const DepthOfFieldBokehModel&) const noexcept = default;
};

// 조리개 모델을 만든다. fstop이 minFstop 이하면 원, minFstop이 0 이하면 곧은 날, 그 밖은 둥근
// 날이다.
ROCKS_RENDERER_API DepthOfFieldBokehModel
MakeDepthOfFieldBokehModel(const PostDepthOfFieldSettings& lens, float fstop) noexcept;

// setup CS의 출력 조합이다.
enum class DepthOfFieldSetupOutput : uint8 {
    // 전체 해상도와 half다(divisor 2 ∧ 전체 해상도 약한 흐림 ∧ 알파 없음).
    FullAndHalf = 0,
    // 전체 해상도만(divisor 1)이다.
    Full = 1,
    // half만(divisor 2)이다.
    Half = 2,
};

// 모은 층의 잡음을 3 × 3 이웃으로 지우는 방식이다(설정 gather.postfilter_method 순서).
enum class DepthOfFieldPostfilter : uint8 {
    None = 0,
    Median = 1,
    Maximum = 2,
};

// 타일 dilate pass 계획이다(UE AddCocDilatePass 반복): pass i는 표본 반경 radius[i]개를
// multiplier[i] 타일 간격으로 본다. count가 1이면 한 pass가 모든 값을 정하고, 여럿이면 최댓값을
// 먼저 다 넓힌 뒤 나머지를 넓힌다.
struct DepthOfFieldDilatePlan {
    int32 count = 0;
    int32 radius[3] = {};
    int32 multiplier[3] = {};
};

// maxRadius는 gather 픽셀 기준 최대 흐림 반경(> 0), ringCount는 gather 고리 수다.
//   PlanDepthOfFieldDilate(24.0f, 5): 24 × (1 + 1/5.5) ÷ 8 → 4타일 → count 2, 반경 {3, 1}, 배율 {1,
//   1}
ROCKS_RENDERER_API DepthOfFieldDilatePlan PlanDepthOfFieldDilate(float maxRadius,
                                                                 int32 ringCount) noexcept;

// view 하나의 DOF pass 계획이다(51.5.4절).
struct DepthOfFieldPlan {
    // 거짓이면 흐림이 너무 작아 아무 pass도 만들지 않고 입력을 그대로 넘긴다.
    bool enabled = false;
    // 알파 view(PostSettings::propagateAlpha)다. CoC가 색과 다른 텍스처에 있다.
    bool alpha = false;
    int32 divisor = 2;
    // 전체 render 사각형, gather, 입력(TAA upsampling view는 출력 해상도 기준) 크기다.
    IntVec2 fullSize;
    IntVec2 gatherSize;
    IntVec2 preprocessSize;
    // preprocess가 덮는 view 크기(divisor로 나누기 전)다: TAA upsampling view는 출력 크기다.
    IntVec2 preprocessViewSize;
    // 입력을 이전 프레임과 섞는가(temporal AA view), 섞으면서 출력 크기로 키우는가다.
    bool temporal = false;
    bool temporalUpsampling = false;
    // CoC를 적는 기준 폭과 gather 폭이다.
    float encodedBasis = 0.0f;
    float gatherBasis = 0.0f;
    // gather 폭 기준 흐림 한도다(전경은 절댓값).
    float maxBackgroundRadius = 0.0f;
    float maxForegroundRadius = 0.0f;
    float maxRadius = 0.0f;
    int32 ringCount = 0;
    int32 mipCount = 1;
    int32 recombineQuality = 0;
    bool gatherForeground = false;
    bool gatherBackground = false;
    bool scatterForeground = false;
    bool scatterBackground = false;
    // gather 층이다(51.5.7절). 구멍 메움과 약한 흐림은 recombine이 전체 해상도에서 섞는다.
    bool gatherHoleFilling = false;
    bool gatherSlightOutOfFocus = false;
    // 전경·배경 gather의 품질 판과 그 결과의 잡음 지우기다. 배경은 흩뿌리기가 가림을 비교할 때만
    // 높은 품질이다(UE).
    DepthOfFieldGatherKind foregroundKind = DepthOfFieldGatherKind::Foreground;
    DepthOfFieldGatherKind backgroundKind = DepthOfFieldGatherKind::BackgroundLow;
    DepthOfFieldPostfilter postfilter = DepthOfFieldPostfilter::None;
    // 조리개 모양을 따르는 pass다: 전경·배경 gather, 밝은 점 흩뿌리기, 약한 흐림(gather와
    // recombine). 조리개가 원이면 뜻이 없다.
    bool gatherBokeh = false;
    bool scatterBokeh = false;
    bool recombineBokeh = false;
    // 소용돌이 bokeh와 렌즈 통·가림판이다(basis는 gather 폭). scatterLens는 흩뿌리는 점에 둘을 거는
    // 가다(gather 품질 0이면 걸지 않는다 — UE).
    DepthOfFieldPetzvalModel petzval;
    DepthOfFieldVignetteModel vignette;
    bool scatterLens = false;
    DepthOfFieldSetupOutput setupOutput = DepthOfFieldSetupOutput::Half;
    DepthOfFieldDilatePlan dilate;

    // encoded CoC → gather 기준 CoC 배율이다.
    float EncodedToGather() const noexcept {
        return encodedBasis > 0.0f ? gatherBasis / encodedBasis : 1.0f;
    }

    // reduce 텍스처의 mip 0 크기다(밉마다 정확히 반이 되고 group이 다 쓰게 올린다).
    ROCKS_RENDERER_API IntVec2 ReducedSize() const noexcept;
    // 타일 수다(gather 크기 ÷ 8 올림).
    ROCKS_RENDERER_API IntVec2 TileCount() const noexcept;
};

ROCKS_RENDERER_API DepthOfFieldPlan PlanDepthOfField(const RenderView& view,
                                                     const DepthOfFieldCocModel& model) noexcept;

} // namespace rocks::render
