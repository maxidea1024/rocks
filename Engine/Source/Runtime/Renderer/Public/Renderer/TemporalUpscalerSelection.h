#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <RenderData/PostSettings.h>
#include <Renderer/UpscalerVersion.h>

// 외부 temporal 업스케일러 고르기다(Docs/Design/Renderer 50.5절 UP1 — D1·D2). view의
// PostSettings와 장치에서의 쓸 수 있음으로 이번 프레임 방식을 정하고, 품질 모드의 화면 비율을
// 준다. 모두 순수 함수다(스레드 제약 없음).
//
// 사용 예(RendererGpu — view마다):
//   const TemporalUpscalerResolution chosen =
//       ResolveTemporalUpscaler(view.post, availability, fraction);
//   if (chosen.reason != TemporalUpscalerUnavailableReason::None) { /* Warning 한 번 */ }
namespace rocks::render {

// 방식 수(TemporalUpscalerMethod 값 0–4)와 품질 모드 수(UpscalerQualityMode 값 0–5)다.
inline constexpr uint32 TemporalUpscalerMethodCount = 6;
inline constexpr uint32 UpscalerQualityModeCount = 6;

// 고른 어댑터를 쓸 수 없는 이유다(50.5절 3).
enum class TemporalUpscalerUnavailableReason : uint8 {
    None = 0,
    // 그 방식의 어댑터가 등록되지 않았다(SDK·셰이더 없음 — 빌드에 없음).
    NotRegistered = 1,
    // 이 장치에서 지원하지 않는다(QueryCaps supported 거짓).
    Unsupported = 2,
    // render ÷ 출력 비율이 어댑터 범위 밖이다.
    FractionOutOfRange = 3,
    // view가 알파를 전파하는데(PostSettings::propagateAlpha) 어댑터가 알파를 옮기지 않는다(50.6절
    // UP2c).
    AlphaUnsupported = 4,
    // 직교 view인데 어댑터가 원근만 받는다(50.6절 UP2c).
    ProjectionUnsupported = 5,
};

// 방식 하나의 쓸 수 있음이다(RendererGpu가 등록 때 QueryCaps로 채운다).
struct TemporalUpscalerAvailabilityEntry {
    bool registered = false;
    bool supported = false;
    float minFraction = 0.0f;
    float maxFraction = 0.0f;
    // UpscalerCaps의 같은 이름 칸이다.
    bool propagatesAlpha = false;
    bool orthographic = false;
    bool needsPreTranslucencyColor = false;
    bool composesSeparateTranslucency = false;
    bool distortsLens = false;
    UpscalerVersion version;
};

// 방식마다의 쓸 수 있음이다(Builtin 칸은 쓰지 않는다).
struct TemporalUpscalerAvailability {
    TemporalUpscalerAvailabilityEntry methods[TemporalUpscalerMethodCount];
};

// 이번 프레임 방식과, 고른 방식을 쓰지 못했으면 그 이유다.
struct TemporalUpscalerResolution {
    TemporalUpscalerMethod method = TemporalUpscalerMethod::Builtin;
    TemporalUpscalerUnavailableReason reason = TemporalUpscalerUnavailableReason::None;
};

// view가 먼저 원하는 방식이다(54.0절 TSD3): 고른 외부 방식, 없으면 AA가 TemporalSuperResolution일
// 때 SuperResolution, 그 밖은 Builtin이다. temporal AA가 아니면 Builtin이다.
ROCKS_RENDERER_API TemporalUpscalerMethod WantedTemporalUpscaler(const PostSettings& post) noexcept;

// DOF 뒤 별도 반투명을 렌더러가 합성하지 않고 이 방식에 넘기는가다(54.3절 TS3): 그 방식이
// composesSeparateTranslucency이고 view가 1표본이다(MSAA view는 표본마다 합성한 뒤 resolve한다).
// Builtin은 늘 거짓이다.
ROCKS_RENDERER_API bool DefersSeparateTranslucency(const TemporalUpscalerAvailability& availability,
                                                   TemporalUpscalerMethod method,
                                                   uint32 sampleCount) noexcept;

// view가 반투명을 별도 버퍼에 나눠 그리는가다: view 설정이 켜졌거나, 이번 프레임의 방식이
// SuperResolution이고 forceSeparateTranslucency다(UE r.TSR.ForceSeparateTranslucency).
ROCKS_RENDERER_API bool
AllowsSeparateTranslucency(bool viewSetting, TemporalUpscalerMethod method,
                           const PostSuperResolutionSettings& settings) noexcept;

// TAA 결과가 출력 크기인가다(post 사슬 TAA 자리와 illuminance 계 해상도 비가 같은 조건을 쓴다 —
// 51.4.5절 PP1e4): TAA이고, 외부 어댑터이거나 내장 upsampling(UsesTemporalUpsampling)이다.
inline bool TemporalOutputAtOutputSize(bool temporalAA, bool upsampling,
                                       bool externalAdapter) noexcept {
    return temporalAA && (externalAdapter || upsampling);
}

// 이번 프레임 방식이다(50.5절 3·50.6절 UP2c·54.0절 TSD3). temporal AA가 아니거나 원하는 방식이
// Builtin이면 Builtin(이유 없음), 고른 어댑터가 없음·지원 안 함·fraction(render 폭 ÷ 출력 폭)이
// 범위 밖(NaN 포함)·알파 전파 view인데 어댑터가 알파를 옮기지 않음·직교 view(orthographic)인데
// 어댑터가 원근만 받음이면 그 순서로 처음 걸린 이유와 Builtin이다. AA가 TemporalSuperResolution이고
// 외부 방식을 쓸 수 없으면 Builtin보다 SuperResolution을 먼저 보고, 이유는 외부 방식의 것이다. 알
// 수 없는 방식 값은 NotRegistered다.
ROCKS_RENDERER_API TemporalUpscalerResolution
ResolveTemporalUpscaler(const PostSettings& post, const TemporalUpscalerAvailability& availability,
                        float fraction, bool orthographic = false) noexcept;

// FSR 품질 모드의 출력 ÷ render 비율이다(FFX ffxFsr3UpscalerGetUpscaleRatioFromQualityMode —
// NativeAA 1, Quality 1.5, Balanced 1.7, Performance 2, UltraPerformance 3). Custom·알 수 없는
// 값은 0이다.
ROCKS_RENDERER_API float FsrUpscaleRatio(UpscalerQualityMode mode) noexcept;

// DLSS 품질 모드의 출력 ÷ render 비율이다(50.7절 UP3d — DLSS Programming Guide 3.7.2 고정 표:
// NativeAA(DLAA) 1, Quality 1.5, Balanced 1.724, Performance 2, UltraPerformance 3). Custom·알
// 수 없는 값은 0이다.
ROCKS_RENDERER_API float DlssUpscaleRatio(UpscalerQualityMode mode) noexcept;

// XeSS 품질 모드의 출력 ÷ render 비율이다(50.8절 UP4c — XeSS SR 개발 안내 1.3+ 고정 표: NativeAA
// 1, Quality 1.7, Balanced 2, Performance 2.3, UltraPerformance 3). Custom·알 수 없는 값은 0이다.
// 실제 입력 범위는 어댑터가 xessGetOptimalInputResolution으로 확인한다.
ROCKS_RENDERER_API float XeSSUpscaleRatio(UpscalerQualityMode mode) noexcept;

// MetalFX 품질 모드의 출력 ÷ render 비율이다(50.8b절 UP6b — Apple은 모드를 정하지 않으므로 FSR 표와
// 같다: NativeAA 1, Quality 1.5, Balanced 1.7, Performance 2, UltraPerformance 3). Custom·알 수
// 없는 값은 0이다. 장치가 받는 범위는 어댑터 caps가 정한다.
ROCKS_RENDERER_API float MetalFxUpscaleRatio(UpscalerQualityMode mode) noexcept;

// 품질 모드의 화면 비율(render ÷ 출력)이다(50.5절 4). 오류: Custom InvalidArgument(호출자가 화면
// 비율을 쓴다), Builtin에 Custom 아닌 모드 Unsupported, 알 수 없는 방식·모드 InvalidArgument.
// DLSS는 DlssUpscaleRatio, XeSS는 XeSSUpscaleRatio, MetalFX는 MetalFxUpscaleRatio
// 표다.
//   TemporalUpscalerQualityFraction(TemporalUpscalerMethod::Fsr, UpscalerQualityMode::Performance)
//       → 0.5
ROCKS_RENDERER_API Result<float> TemporalUpscalerQualityFraction(TemporalUpscalerMethod method,
                                                                 UpscalerQualityMode mode) noexcept;

// fraction(render ÷ 출력)에 가장 가까운 품질 모드다(50.7절 UP3d — 어댑터가 SDK 품질 값을 고른다).
// 거리가 같으면 품질이 높은(비율이 작은) 모드다. 오류: fraction이 (0, 1] 밖·NaN
// InvalidArgument, 그 밖은 TemporalUpscalerQualityFraction의 오류(Builtin Unsupported 등).
//   NearestUpscalerQualityMode(TemporalUpscalerMethod::Dlss, 0.6f) → Balanced(1/1.724 ≈ 0.58)
ROCKS_RENDERER_API Result<UpscalerQualityMode>
NearestUpscalerQualityMode(TemporalUpscalerMethod method, float fraction) noexcept;

// 방식·이유의 로그 이름이다("Builtin"·"Fsr"·"Dlss"·"XeSS"·"MetalFx"·"SuperResolution",
// "NotRegistered" 등).
ROCKS_RENDERER_API const char* TemporalUpscalerMethodName(TemporalUpscalerMethod method) noexcept;
ROCKS_RENDERER_API const char*
TemporalUpscalerUnavailableReasonName(TemporalUpscalerUnavailableReason reason) noexcept;

} // namespace rocks::render
