#pragma once

#include <Base/Types.h>

// temporal super resolution(PostSettings::antiAliasing이 TemporalSuperResolution일 때)의 설정이다
// (Docs/Design/Renderer 54.1절 TS1 — UE 5.8 r.TSR.*). 기본값은 UE CVar 기본값이다.
//
// 사용 예(4K 출력에서 선명도를 더 얻는다 — 이력을 출력의 두 배로 쌓는다):
//   render::PostSettings post;
//   post.antiAliasing = render::AntiAliasingMethod::TemporalSuperResolution;
//   post.superResolution.historyScreenPercentage = 200.0f;
//   desc.post = post;
namespace rocks::render {

// 이력을 버릴지 정하는 방식이다(UE r.TSR.ShadingRejection.Mode).
enum class SuperResolutionRejectionMode : uint8 {
    // 바뀐 빛·그림자를 빨리 따라간다. 깜박임이 조금 는다.
    Responsive = 0,
    // 화면이 조용하다. 기본이다.
    Stable = 1
};

// 가는 물체로 보는 머티리얼의 범위다(UE r.TSR.ThinGeometryDetection.Coverage.ShadingRange).
// GBuffer가 없는 Forward+ view에서는 앞의 둘이 아무것도 찾지 않는다.
enum class SuperResolutionThinRange : uint8 {
    // 양면 잎(TwoSidedFoliage)이다.
    Foliage = 0,
    FoliageAndHair = 1,
    // 조명을 받는 모든 머티리얼이다.
    All = 2,
    // 모두 찾되 잎이 아닌 것은 선 하나만 푼다. 밝기 선도 깜박임 판정도 껐으면 Foliage와 같다.
    // 기본이다.
    Varying = 3
};

inline constexpr SuperResolutionThinRange LastSuperResolutionThinRange =
    SuperResolutionThinRange::Varying;
// 깊이 문턱 배수의 범위다.
inline constexpr float SuperResolutionMinThinErrorScale = 1.0f;
inline constexpr float SuperResolutionMaxThinErrorScale = 10000.0f;

inline constexpr SuperResolutionRejectionMode LastSuperResolutionRejectionMode =
    SuperResolutionRejectionMode::Stable;
// 품질 값의 마지막 값이다.
inline constexpr uint32 LastSuperResolutionUpdateQuality = 3;
inline constexpr uint32 LastSuperResolutionAntiAliasingQuality = 3;
// 이력 화소 하나가 쌓는 표본 수의 범위다.
inline constexpr float SuperResolutionMinSampleCount = 8.0f;
inline constexpr float SuperResolutionMaxSampleCount = 32.0f;
// 되살리려고 남기는 옛 프레임 수와 그 간격(프레임)의 범위다.
inline constexpr uint32 SuperResolutionMinPersistentFrames = 2;
inline constexpr uint32 SuperResolutionMaxPersistentFrames = 16;
inline constexpr uint32 SuperResolutionMinPersistentInterval = 1;
inline constexpr uint32 SuperResolutionMaxPersistentInterval = 1024;

// 가시화 값(visualizationMode)의 범위와 기본이다. 뜻은 Renderer/PostVisualizeSuperResolution.h
// SuperResolutionVisualization에 있다.
inline constexpr int32 FirstSuperResolutionVisualizationMode = -3;
inline constexpr int32 LastSuperResolutionVisualizationMode = 15;
inline constexpr int32 DefaultSuperResolutionVisualizationMode = -1;

struct PostSuperResolutionSettings {
    // 출력 화소 하나에 쌓는 표본 수([8, 32])다. 크면 정지 화면이 더 매끈하고 변화가 느리다.
    float historySampleCount = 16.0f;
    // 이력 크기 ÷ 출력 크기의 %([100, 200])다. 200이면 움직이는 화면이 더 또렷하고 메모리와 GPU
    // 시간이 는다.
    float historyScreenPercentage = 100.0f;
    // 이력 색을 R11G11B10Float로 둔다(메모리 절반). 알파를 전파하는 view는 RGBA16Float다.
    bool historyR11G11B10 = true;
    // 이력 갱신 품질([0, 3])이다. 0이면 이력을 버린 자리의 공간 anti-aliasing도 하지 않는다.
    uint32 historyUpdateQuality = 3;
    SuperResolutionRejectionMode rejectionMode = SuperResolutionRejectionMode::Stable;
    // 색이 바뀌어 이력을 버린 뒤 남기는 표본 수([0, 32])다. 0이면 다 버린다.
    float rejectionSampleCount = 2.0f;
    // 비교할 색의 노출을 옮기는 EV([-20, 20])다. 아주 어두운 장면의 변화를 놓치면 올린다.
    float rejectionExposureOffset = 0.0f;
    // 이력을 버린 화소의 공간 anti-aliasing 품질([0, 3])이다.
    uint32 rejectionAntiAliasingQuality = 3;
    // 해상도보다 가는 무늬가 프레임마다 깜박이는 것을 누른다.
    bool flickering = true;
    // 깜박임으로 보는 주기의 기준 프레임 속도([1, 1000] fps)와 프레임 시간에 맞추는가다.
    float flickeringFrameRateCap = 60.0f;
    bool flickeringAdjustToFrameRate = true;
    // 이 프레임 수보다 짧게 되풀이되는 변화를 깜박임으로 본다([0, 60], 0이면 끔).
    float flickeringPeriod = 2.0f;
    // 시차로 이보다 빨리 움직이는 화소([0.01, 1000], 1080p 화소 ÷ 프레임)는 깜박임으로 보지 않는다.
    float flickeringMaxParallaxVelocity = 10.0f;
    // 움직이는 화소의 이력을 이 표본 수([0, 32])까지 줄인다. 아래 속도에서 다 줄인다.
    float velocityWeightClampingSampleCount = 4.0f;
    // 위 상한이 다 걸리는 속도([0.001, 1000] 출력 화소 ÷ 프레임)다.
    float velocityWeightClampingPixelSpeed = 1.0f;
    // 별도 반투명을 끈 view도 DOF 뒤 반투명을 따로 그려 준다. 이력 비교가 반투명과 배경을 나눠
    // 본다.
    bool forceSeparateTranslucency = true;
    // 렌즈 왜곡(ViewLensSettings)을 이력을 쌓을 때 함께 한다. 다 그린 화면을 다시 표본하지 않아
    // 가운데가 덜 흐리다. 톤 매핑 뒤에 장면 깊이를 읽는 것(선택 외곽선, 편집·디버그 요소 따위)이
    // 있는 view는 끄지 않아도 마지막에 왜곡한다.
    bool lensDistortion = true;
    // 이력을 render 화소보다 잘게 옮긴다. 회전하는 면이 또렷하고 움직이는 윤곽에 계단이 없다. GPU
    // 시간이 는다.
    bool reprojectionField = false;
    // 이웃 표면과의 이동 차가 이 속도([0, 100] 화소 ÷ 프레임)를 넘는 윤곽 화소만 화소 안에서
    // 나눈다.
    float reprojectionFieldAntiAliasPixelSpeed = 0.125f;
    // 몇십 프레임 전 이력을 남겨 두고, 앞 프레임보다 지금과 더 닮은 자리에 쓴다. 물체에 잠시
    // 가렸던 배경이 바로 또렷해진다. 이력 메모리가 남기는 수만큼 는다.
    bool resurrection = false;
    // 남기는 프레임 수([2, 16], 홀수는 다음 짝수)와 간격([1, 1024] 프레임, 짝수는 다음 홀수)이다.
    uint32 resurrectionPersistentFrameCount = 2;
    uint32 resurrectionPersistentFrameInterval = 31;
    // 화소보다 가는 잎·철사를 찾아 이력을 덜 버린다. 멀리 있는 나무와 전선의 깜박임이 준다. GPU
    // 시간이 늘고, 그 둘레에 잔상이 조금 남을 수 있다.
    bool thinGeometry = false;
    SuperResolutionThinRange thinGeometryRange = SuperResolutionThinRange::Varying;
    // 덮임으로 이력을 푸는 정도의 배수([0, 1])다. 이웃 아홉의 합에 곱하므로 작은 값이다.
    float thinGeometryMaxRelaxation = 0.037f;
    // 양옆보다 이만큼 밝은(guide 공간 [0, 1]) 선을 지킨다. 0이면 밝기 선을 보지 않는다.
    float thinGeometryMinLineContrast = 0.3f;
    // 밝기 선을 못 본 프레임마다 잊는 확률([0, 1])이다: 가는 물체 자리 밖과 안.
    float thinGeometryLineFadeRate = 0.1f;
    float thinGeometryLineFadeRateInside = 0.03f;
    // 밝기 선 둘레를 푸는 정도([0, 1])다.
    float thinGeometryLineWeight = 0.6f;
    // 별도 반투명이 앞을 가린 자리는 덜 푼다.
    bool thinGeometryTrimRelaxation = true;
    // 깊이 선으로 보는 차의 배수([1, 10000] × 화소 지름)다. Varying은 이 값의 1/20을 쓴다.
    float thinGeometryErrorMultiplier = 200.0f;
    // 깜박임 판정에도 푼 이력을 쓴다.
    bool thinGeometryAffectFlickering = true;
    // 별도 반투명이 밝기의 이 몫([0, 1])을 넘으면 다음 프레임까지 풀지 않는다. 0이면 다음 프레임에
    // 남기지 않는다. thinGeometryTrimRelaxation을 끄면 쓰지 않는다.
    float thinGeometryTranslucencyThreshold = 0.6f;
    // 안쪽 값을 색으로 보인다([−3, 15]). −1이면 ViewDesc::visualizeSuperResolution을 켠 view만
    // 보인다.
    int32 visualizationMode = DefaultSuperResolutionVisualizationMode;

    bool operator==(const PostSuperResolutionSettings&) const noexcept = default;
};

} // namespace rocks::render
