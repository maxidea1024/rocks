#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Graphics/DeviceCaps.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/TemporalUpscalerAdapter.h>
#include <Renderer/TemporalUpscalerSelection.h>
#include <Renderer/TemporalUpscalerViewStates.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 외부 temporal 업스케일러 공통 기반 시험이다(Docs/Design/Renderer 50.5절 UP1 8): 설정 기본값·
// CVar 범위, UsesTemporalUpsampling 표, 고르기 표, 품질 모드 비율(FFX 표 — 손 계산), view 상태
// (Warning 한 번·놓기), RendererGpu 등록.
using namespace rocks;

namespace temporal_upscaler_selection_tests_file {

namespace {

using render::TemporalUpscalerMethod;
using render::TemporalUpscalerUnavailableReason;
using render::UpscalerQualityMode;

constexpr render::ViewId ViewA{SlotHandle{0, 1}};
constexpr render::ViewId ViewB{SlotHandle{1, 1}};

render::PostSettings TemporalPost(TemporalUpscalerMethod method) noexcept {
    render::PostSettings post;
    post.antiAliasing = render::AntiAliasingMethod::TemporalAA;
    post.temporalUpscaler = method;
    return post;
}

// FSR만 등록·지원하고 비율 [1/3, 1]이다(FFX QueryCaps가 줄 값 모양).
render::TemporalUpscalerAvailability FsrOnly(bool supported) noexcept {
    render::TemporalUpscalerAvailability availability;
    render::TemporalUpscalerAvailabilityEntry& fsr =
        availability.methods[static_cast<uint32>(TemporalUpscalerMethod::Fsr)];
    fsr.registered = true;
    fsr.supported = supported;
    fsr.minFraction = 1.0f / 3.0f;
    fsr.maxFraction = 1.0f;
    return availability;
}

render::TemporalUpscalerResolution Unavailable(TemporalUpscalerUnavailableReason reason) noexcept {
    render::TemporalUpscalerResolution resolution;
    resolution.reason = reason;
    return resolution;
}

render::TemporalUpscalerResolution Chosen(TemporalUpscalerMethod method) noexcept {
    render::TemporalUpscalerResolution resolution;
    resolution.method = method;
    return resolution;
}

// 등록 시험용 어댑터다(그래프 pass는 넣지 않는다).
class FakeAdapter final : public render::TemporalUpscalerAdapter {
public:
    FakeAdapter(TemporalUpscalerMethod method, render::UpscalerCaps caps) noexcept
        : method_(method), caps_(caps) {
    }

    render::UpscalerCaps QueryCaps(const graphics::DeviceCaps&) const noexcept override {
        return caps_;
    }

    Result<render::UpscalePlan> Configure(const render::UpscaleConfig&) const noexcept override {
        return Result<render::UpscalePlan>::Failure(ErrorCode::Unsupported);
    }

    Result<render::GraphTexture> AddPasses(render::RenderGraph&, render::PipelineCache&,
                                           const render::UpscaleInputs&) noexcept override {
        return Result<render::GraphTexture>::Failure(ErrorCode::Unsupported);
    }

    void RetireView(render::ViewId) noexcept override {
    }

    TemporalUpscalerMethod Method() const noexcept override {
        return method_;
    }

    void RetireSceneView(render::RenderSceneId, render::ViewId) noexcept override {
    }

    void ReleaseAll() noexcept override {
    }

    void TakeRetiredHandles(Array<render::RenderHandle>&) noexcept override {
    }

private:
    TemporalUpscalerMethod method_;
    render::UpscalerCaps caps_;
};

Result<UniquePtr<render::TemporalUpscalerAdapter>>
MakeFake(Allocator& allocator, TemporalUpscalerMethod method, bool supported) noexcept {
    render::UpscalerCaps caps;
    caps.supported = supported;
    caps.kind = render::UpscalerKind::Temporal;
    caps.minFraction = 0.5f;
    caps.maxFraction = 1.0f;
    // 등록이 caps 칸을 옮기는지 보려고 FSR 모양(반투명 앞 장면 색을 읽는다)이다.
    caps.needsPreTranslucencyColor = method == TemporalUpscalerMethod::Fsr;
    caps.composesSeparateTranslucency = method == TemporalUpscalerMethod::Fsr;
    caps.distortsLens = method == TemporalUpscalerMethod::Fsr;
    caps.version = render::UpscalerVersion{310, 9, 16};
    auto made = UniquePtr<FakeAdapter>::TryMake(allocator, method, caps);
    if (!made) {
        return Result<UniquePtr<render::TemporalUpscalerAdapter>>::Failure(made.Error());
    }

    return Result<UniquePtr<render::TemporalUpscalerAdapter>>::Success(
        UniquePtr<render::TemporalUpscalerAdapter>(Move(made.Value())));
}

} // namespace

// 기본은 내장·Custom·RCAS 끔·모델 Auto이고 CVar 넷이 0–4·0–5·0–1·0–3을 받는다.
TEST(TemporalUpscaler_SettingsDefaultsAndRanges) {
    const render::PostSettings post;
    CHECK(post.temporalUpscaler == TemporalUpscalerMethod::Builtin);
    CHECK(post.upscalerQuality == UpscalerQualityMode::Custom);
    CHECK(post.upscalerSharpness == 0.0f);
    CHECK(post.dlssModel == render::DlssModel::Auto);
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::TemporalUpscalerSetting() == TemporalUpscalerMethod::Builtin);
        CHECK(render::UpscalerQualitySetting() == UpscalerQualityMode::Custom);
        CHECK(render::FsrSharpnessSetting() == 0.0f);
        CHECK(render::DlssModelSetting() == render::DlssModel::Auto);
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.temporal_upscaler", "4"));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                      "render.upscaler_quality", "5"));
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "render.fsr.sharpness",
                                      "0.5"));
        REQUIRE(
            context.AddAssignment(config::ConfigLayer::Session, "test", "render.dlss.model", "3"));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(render::DlssModelSetting() == render::DlssModel::M);
        CHECK(render::TemporalUpscalerSetting() == TemporalUpscalerMethod::MetalFx);
        CHECK(render::UpscalerQualitySetting() == UpscalerQualityMode::UltraPerformance);
        CHECK(render::FsrSharpnessSetting() == 0.5f);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "render.temporal_upscaler",
                                 "5"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "render.temporal_upscaler",
                                 "-1"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "render.upscaler_quality",
                                 "6"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "render.fsr.sharpness",
                                 "1.5"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "render.fsr.sharpness",
                                 "-0.5"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "render.dlss.model", "4"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "render.dlss.model", "-1"));
}

// upsampling 판: temporalUpsampling이거나 외부 방식이다(내장으로 돌아가도 jitter와 판이 맞는다).
TEST(TemporalUpscaler_UsesTemporalUpsampling) {
    // 기본 방식(SuperResolution)은 upsampling 설정과 상관없이 한다.
    render::PostSettings post;
    post.temporalUpsampling = false;
    CHECK(render::UsesTemporalUpsampling(post));
    post.antiAliasing = render::AntiAliasingMethod::TemporalAA;
    post.temporalUpscaler = TemporalUpscalerMethod::Builtin;
    post.temporalUpsampling = true;
    CHECK(render::UsesTemporalUpsampling(post));
    post.temporalUpsampling = false;
    CHECK(!render::UsesTemporalUpsampling(post));
    for (TemporalUpscalerMethod method :
         {TemporalUpscalerMethod::Fsr, TemporalUpscalerMethod::Dlss, TemporalUpscalerMethod::XeSS,
          TemporalUpscalerMethod::MetalFx}) {
        post.temporalUpscaler = method;
        CHECK(render::UsesTemporalUpsampling(post));
    }
}

// 고르기 표: AA 셋 × 방식 다섯 × 등록 안 됨·지원 안 함·비율 범위 밖·경계 값.
TEST(TemporalUpscaler_ResolveTable) {
    const render::TemporalUpscalerAvailability fsr = FsrOnly(true);
    const TemporalUpscalerMethod methods[] = {
        TemporalUpscalerMethod::Builtin, TemporalUpscalerMethod::Fsr, TemporalUpscalerMethod::Dlss,
        TemporalUpscalerMethod::XeSS, TemporalUpscalerMethod::MetalFx};
    // temporal AA가 아니면 무엇을 골라도 내장·이유 없음이다.
    for (render::AntiAliasingMethod aa :
         {render::AntiAliasingMethod::None, render::AntiAliasingMethod::Fxaa}) {
        for (TemporalUpscalerMethod method : methods) {
            render::PostSettings post = TemporalPost(method);
            post.antiAliasing = aa;
            const auto resolved = render::ResolveTemporalUpscaler(post, fsr, 0.5f);
            CHECK(resolved.method == TemporalUpscalerMethod::Builtin);
            CHECK(resolved.reason == TemporalUpscalerUnavailableReason::None);
        }
    }

    // TemporalAA: 내장은 이유 없음, FSR은 등록·지원이라 FSR, DLSS·XeSS·MetalFX는 등록 안 됨.
    CHECK(render::ResolveTemporalUpscaler(TemporalPost(TemporalUpscalerMethod::Builtin), fsr, 0.5f)
              .reason == TemporalUpscalerUnavailableReason::None);
    CHECK(render::ResolveTemporalUpscaler(TemporalPost(TemporalUpscalerMethod::Fsr), fsr, 0.5f)
              .method == TemporalUpscalerMethod::Fsr);
    for (TemporalUpscalerMethod method :
         {TemporalUpscalerMethod::Dlss, TemporalUpscalerMethod::XeSS,
          TemporalUpscalerMethod::MetalFx}) {
        const auto resolved = render::ResolveTemporalUpscaler(TemporalPost(method), fsr, 0.5f);
        CHECK(resolved.method == TemporalUpscalerMethod::Builtin);
        CHECK(resolved.reason == TemporalUpscalerUnavailableReason::NotRegistered);
    }

    // 알 수 없는 방식 값은 등록 안 됨이다.
    const auto unknown = render::ResolveTemporalUpscaler(
        TemporalPost(static_cast<TemporalUpscalerMethod>(9)), fsr, 0.5f);
    CHECK(unknown.method == TemporalUpscalerMethod::Builtin);
    CHECK(unknown.reason == TemporalUpscalerUnavailableReason::NotRegistered);
    // 지원 안 함.
    const auto unsupported = render::ResolveTemporalUpscaler(
        TemporalPost(TemporalUpscalerMethod::Fsr), FsrOnly(false), 0.5f);
    CHECK(unsupported.method == TemporalUpscalerMethod::Builtin);
    CHECK(unsupported.reason == TemporalUpscalerUnavailableReason::Unsupported);
    // 경계 값은 받고(1/3, 1) 넘으면 범위 밖이다(NaN 포함).
    const render::PostSettings fsrPost = TemporalPost(TemporalUpscalerMethod::Fsr);
    CHECK(render::ResolveTemporalUpscaler(fsrPost, fsr, 1.0f / 3.0f).method ==
          TemporalUpscalerMethod::Fsr);
    CHECK(render::ResolveTemporalUpscaler(fsrPost, fsr, 1.0f).method ==
          TemporalUpscalerMethod::Fsr);
    const float nan = platform::PlatformMath::QuietNaN<float>();
    for (float fraction : {0.3f, 1.01f, nan}) {
        const auto resolved = render::ResolveTemporalUpscaler(fsrPost, fsr, fraction);
        CHECK(resolved.method == TemporalUpscalerMethod::Builtin);
        CHECK(resolved.reason == TemporalUpscalerUnavailableReason::FractionOutOfRange);
    }
}

// AA가 TemporalSuperResolution일 때의 차례다(54.0절 TSD3): 고른 외부 방식 → 엔진 super resolution →
// 내장. 이유는 처음 원한 방식의 것이다.
TEST(TemporalUpscaler_ResolveSuperResolution) {
    const auto withSuperResolution = [](bool fsrSupported, bool supported) noexcept {
        render::TemporalUpscalerAvailability availability = FsrOnly(fsrSupported);
        render::TemporalUpscalerAvailabilityEntry& entry =
            availability.methods[static_cast<uint32>(TemporalUpscalerMethod::SuperResolution)];
        entry.registered = true;
        entry.supported = supported;
        entry.minFraction = 0.25f;
        entry.maxFraction = 2.0f;
        entry.propagatesAlpha = true;
        entry.orthographic = true;
        return availability;
    };
    const auto superPost = [](TemporalUpscalerMethod method) noexcept {
        render::PostSettings post = TemporalPost(method);
        post.antiAliasing = render::AntiAliasingMethod::TemporalSuperResolution;
        return post;
    };
    const struct {
        TemporalUpscalerMethod chosen;
        bool fsr;
        bool superResolution;
        float fraction;
        TemporalUpscalerMethod method;
        TemporalUpscalerUnavailableReason reason;
    } rows[] = {
        {TemporalUpscalerMethod::Builtin, true, true, 0.5f, TemporalUpscalerMethod::SuperResolution,
         TemporalUpscalerUnavailableReason::None},
        {TemporalUpscalerMethod::Fsr, true, true, 0.5f, TemporalUpscalerMethod::Fsr,
         TemporalUpscalerUnavailableReason::None},
        {TemporalUpscalerMethod::Fsr, false, true, 0.5f, TemporalUpscalerMethod::SuperResolution,
         TemporalUpscalerUnavailableReason::Unsupported},
        // FSR의 범위(1/3) 밖이지만 super resolution은 받는다.
        {TemporalUpscalerMethod::Fsr, true, true, 0.3f, TemporalUpscalerMethod::SuperResolution,
         TemporalUpscalerUnavailableReason::FractionOutOfRange},
        {TemporalUpscalerMethod::Dlss, true, false, 0.5f, TemporalUpscalerMethod::Builtin,
         TemporalUpscalerUnavailableReason::NotRegistered},
        {TemporalUpscalerMethod::Builtin, true, false, 0.5f, TemporalUpscalerMethod::Builtin,
         TemporalUpscalerUnavailableReason::Unsupported}};
    for (const auto& row : rows) {
        const auto resolved = render::ResolveTemporalUpscaler(
            superPost(row.chosen), withSuperResolution(row.fsr, row.superResolution), row.fraction);
        CHECK(resolved.method == row.method);
        CHECK(resolved.reason == row.reason);
    }

    // 원하는 방식과 upsampling 판이다.
    CHECK(render::WantedTemporalUpscaler(superPost(TemporalUpscalerMethod::Builtin)) ==
          TemporalUpscalerMethod::SuperResolution);
    CHECK(render::WantedTemporalUpscaler(superPost(TemporalUpscalerMethod::Dlss)) ==
          TemporalUpscalerMethod::Dlss);
    CHECK(render::WantedTemporalUpscaler(TemporalPost(TemporalUpscalerMethod::Builtin)) ==
          TemporalUpscalerMethod::Builtin);
    render::PostSettings upsampling = superPost(TemporalUpscalerMethod::Builtin);
    upsampling.temporalUpsampling = false;
    CHECK(render::UsesTemporalUpsampling(upsampling));
    CHECK(StringView(render::TemporalUpscalerMethodName(TemporalUpscalerMethod::SuperResolution)) ==
          StringView("SuperResolution"));
    CHECK(render::TemporalUpscalerQualityFraction(TemporalUpscalerMethod::SuperResolution,
                                                  UpscalerQualityMode::Quality)
              .Error() == ErrorCode::Unsupported);
}

// 알파 전파·직교 view(50.6절 UP2c): 어댑터 칸이 거짓이면 그 이유로 내장이고, 참이면 FSR이다.
// 판정 순서는 비율 범위 → 알파 → 투영이다.
TEST(TemporalUpscaler_ResolveAlphaAndProjection) {
    render::TemporalUpscalerAvailability fsr = FsrOnly(true);
    render::PostSettings alpha = TemporalPost(TemporalUpscalerMethod::Fsr);
    alpha.propagateAlpha = true;
    const auto alphaRefused = render::ResolveTemporalUpscaler(alpha, fsr, 0.5f);
    CHECK(alphaRefused.method == TemporalUpscalerMethod::Builtin);
    CHECK(alphaRefused.reason == TemporalUpscalerUnavailableReason::AlphaUnsupported);
    const render::PostSettings plain = TemporalPost(TemporalUpscalerMethod::Fsr);
    const auto orthoRefused = render::ResolveTemporalUpscaler(plain, fsr, 0.5f, true);
    CHECK(orthoRefused.method == TemporalUpscalerMethod::Builtin);
    CHECK(orthoRefused.reason == TemporalUpscalerUnavailableReason::ProjectionUnsupported);
    // 둘 다 걸리면 알파가 먼저이고, 비율 범위 밖이 그보다 먼저다.
    CHECK(render::ResolveTemporalUpscaler(alpha, fsr, 0.5f, true).reason ==
          TemporalUpscalerUnavailableReason::AlphaUnsupported);
    CHECK(render::ResolveTemporalUpscaler(alpha, fsr, 0.2f, true).reason ==
          TemporalUpscalerUnavailableReason::FractionOutOfRange);
    // 원근 view·알파 없음은 칸과 상관없이 FSR이다.
    CHECK(render::ResolveTemporalUpscaler(plain, fsr, 0.5f, false).method ==
          TemporalUpscalerMethod::Fsr);
    // 칸이 참이면 받는다.
    render::TemporalUpscalerAvailabilityEntry& entry =
        fsr.methods[static_cast<uint32>(TemporalUpscalerMethod::Fsr)];
    entry.propagatesAlpha = true;
    entry.orthographic = true;
    const auto accepted = render::ResolveTemporalUpscaler(alpha, fsr, 0.5f, true);
    CHECK(accepted.method == TemporalUpscalerMethod::Fsr);
    CHECK(accepted.reason == TemporalUpscalerUnavailableReason::None);
    CHECK(StringView(render::TemporalUpscalerUnavailableReasonName(
              TemporalUpscalerUnavailableReason::AlphaUnsupported)) ==
          StringView("AlphaUnsupported"));
    CHECK(StringView(render::TemporalUpscalerUnavailableReasonName(
              TemporalUpscalerUnavailableReason::ProjectionUnsupported)) ==
          StringView("ProjectionUnsupported"));
}

// 품질 모드 비율: FSR 1, 1/1.5, 1/1.7, 1/2, 1/3, DLSS 1, 1/1.5, 1/1.724, 1/2, 1/3, XeSS 1,
// 1/1.7, 1/2, 1/2.3, 1/3(손 계산 다섯). Custom·Builtin 거부.
TEST(TemporalUpscaler_QualityFraction) {
    const struct {
        UpscalerQualityMode mode;
        float fraction;
    } fsr[] = {{UpscalerQualityMode::NativeAA, 1.0f},
               {UpscalerQualityMode::Quality, 1.0f / 1.5f},
               {UpscalerQualityMode::Balanced, 1.0f / 1.7f},
               {UpscalerQualityMode::Performance, 0.5f},
               {UpscalerQualityMode::UltraPerformance, 1.0f / 3.0f}};
    for (const auto& row : fsr) {
        auto fraction =
            render::TemporalUpscalerQualityFraction(TemporalUpscalerMethod::Fsr, row.mode);
        REQUIRE(fraction);
        CHECK(fraction.Value() == row.fraction);
    }

    const struct {
        UpscalerQualityMode mode;
        float fraction;
    } dlss[] = {{UpscalerQualityMode::NativeAA, 1.0f},
                {UpscalerQualityMode::Quality, 1.0f / 1.5f},
                {UpscalerQualityMode::Balanced, 1.0f / 1.724f},
                {UpscalerQualityMode::Performance, 0.5f},
                {UpscalerQualityMode::UltraPerformance, 1.0f / 3.0f}};
    for (const auto& row : dlss) {
        auto fraction =
            render::TemporalUpscalerQualityFraction(TemporalUpscalerMethod::Dlss, row.mode);
        REQUIRE(fraction);
        CHECK(fraction.Value() == row.fraction);
    }

    const struct {
        UpscalerQualityMode mode;
        float fraction;
    } xess[] = {{UpscalerQualityMode::NativeAA, 1.0f},
                {UpscalerQualityMode::Quality, 1.0f / 1.7f},
                {UpscalerQualityMode::Balanced, 0.5f},
                {UpscalerQualityMode::Performance, 1.0f / 2.3f},
                {UpscalerQualityMode::UltraPerformance, 1.0f / 3.0f}};
    for (const auto& row : xess) {
        auto fraction =
            render::TemporalUpscalerQualityFraction(TemporalUpscalerMethod::XeSS, row.mode);
        REQUIRE(fraction);
        CHECK(fraction.Value() == row.fraction);
    }

    // MetalFX는 FSR과 같은 표다.
    for (const auto& row : fsr) {
        auto fraction =
            render::TemporalUpscalerQualityFraction(TemporalUpscalerMethod::MetalFx, row.mode);
        REQUIRE(fraction);
        CHECK(fraction.Value() == row.fraction);
    }

    CHECK(render::MetalFxUpscaleRatio(UpscalerQualityMode::Custom) == 0.0f);
    CHECK(render::MetalFxUpscaleRatio(static_cast<UpscalerQualityMode>(6)) == 0.0f);
    CHECK(StringView(render::TemporalUpscalerMethodName(TemporalUpscalerMethod::MetalFx)) ==
          StringView("MetalFx"));
    CHECK(render::XeSSUpscaleRatio(UpscalerQualityMode::Performance) == 2.3f);
    CHECK(render::XeSSUpscaleRatio(UpscalerQualityMode::Custom) == 0.0f);
    CHECK(render::XeSSUpscaleRatio(static_cast<UpscalerQualityMode>(6)) == 0.0f);
    CHECK(render::DlssUpscaleRatio(UpscalerQualityMode::Balanced) == 1.724f);
    CHECK(render::DlssUpscaleRatio(UpscalerQualityMode::Custom) == 0.0f);
    CHECK(render::DlssUpscaleRatio(static_cast<UpscalerQualityMode>(6)) == 0.0f);
    CHECK(render::FsrUpscaleRatio(UpscalerQualityMode::Balanced) == 1.7f);
    CHECK(render::FsrUpscaleRatio(UpscalerQualityMode::Custom) == 0.0f);
    CHECK(render::TemporalUpscalerQualityFraction(TemporalUpscalerMethod::Fsr,
                                                  UpscalerQualityMode::Custom)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(render::TemporalUpscalerQualityFraction(TemporalUpscalerMethod::Builtin,
                                                  UpscalerQualityMode::Quality)
              .Error() == ErrorCode::Unsupported);
    CHECK(render::TemporalUpscalerQualityFraction(static_cast<TemporalUpscalerMethod>(7),
                                                  UpscalerQualityMode::Quality)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(render::TemporalUpscalerQualityFraction(TemporalUpscalerMethod::Fsr,
                                                  static_cast<UpscalerQualityMode>(6))
              .Error() == ErrorCode::InvalidArgument);
}

// 가장 가까운 품질 모드(50.7절 UP3d 8): DLSS 0.6 → Balanced(|0.58 − 0.6| < |0.667 − 0.6|),
// 0.9 → NativeAA, 0.5 → Performance, 0.34 → UltraPerformance, FSR 0.6 → Balanced(1/1.7), XeSS
// 0.6 → Quality(1/1.7 ≈ 0.588), 0.45 → Performance(1/2.3 ≈ 0.435), 0.38 → UltraPerformance
// (|0.333 − 0.38| < |0.435 − 0.38|).
// fraction이 (0, 1] 밖·NaN이면 InvalidArgument, 비율 표가 없는 방식은 그 오류다.
TEST(TemporalUpscaler_NearestQualityMode) {
    const struct {
        TemporalUpscalerMethod method;
        float fraction;
        UpscalerQualityMode mode;
    } rows[] = {
        {TemporalUpscalerMethod::Dlss, 0.6f, UpscalerQualityMode::Balanced},
        {TemporalUpscalerMethod::Dlss, 1.0f, UpscalerQualityMode::NativeAA},
        {TemporalUpscalerMethod::Dlss, 0.9f, UpscalerQualityMode::NativeAA},
        {TemporalUpscalerMethod::Dlss, 0.65f, UpscalerQualityMode::Quality},
        {TemporalUpscalerMethod::Dlss, 0.5f, UpscalerQualityMode::Performance},
        {TemporalUpscalerMethod::Dlss, 0.34f, UpscalerQualityMode::UltraPerformance},
        {TemporalUpscalerMethod::Dlss, 0.1f, UpscalerQualityMode::UltraPerformance},
        {TemporalUpscalerMethod::Fsr, 0.6f, UpscalerQualityMode::Balanced},
        {TemporalUpscalerMethod::XeSS, 0.6f, UpscalerQualityMode::Quality},
        {TemporalUpscalerMethod::XeSS, 0.45f, UpscalerQualityMode::Performance},
        {TemporalUpscalerMethod::XeSS, 0.38f, UpscalerQualityMode::UltraPerformance},
        {TemporalUpscalerMethod::XeSS, 1.0f, UpscalerQualityMode::NativeAA},
        {TemporalUpscalerMethod::MetalFx, 0.6f, UpscalerQualityMode::Balanced},
    };
    for (const auto& row : rows) {
        auto mode = render::NearestUpscalerQualityMode(row.method, row.fraction);
        REQUIRE(mode);
        CHECK(mode.Value() == row.mode);
    }

    const float nan = platform::PlatformMath::QuietNaN<float>();
    for (float fraction : {0.0f, -0.5f, 1.01f, nan}) {
        CHECK(render::NearestUpscalerQualityMode(TemporalUpscalerMethod::Dlss, fraction).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(render::NearestUpscalerQualityMode(TemporalUpscalerMethod::Builtin, 0.5f).Error() ==
          ErrorCode::Unsupported);
}

// view 상태: 같은 (방식, 이유)는 한 번, 이유가 사라졌다 다시 생기면 또 한 번, 다른 이유면 다시.
TEST(TemporalUpscaler_ViewStatesWarnOnce) {
    SystemAllocator allocator;
    render::TemporalUpscalerViewStates states(allocator);
    Array<render::TemporalUpscalerViewRetire> retired(allocator);
    const auto notRegistered = Unavailable(TemporalUpscalerUnavailableReason::NotRegistered);
    const bool expected[] = {true, false, false};
    for (bool warn : expected) {
        states.BeginFrame();
        auto update = states.Update(ViewA, TemporalUpscalerMethod::Dlss, notRegistered);
        REQUIRE(update);
        CHECK(update.Value().warn == warn);
        CHECK(!update.Value().retire);
        REQUIRE(states.EndFrame(retired));
        CHECK(retired.IsEmpty());
    }

    // 다른 방식의 같은 이유는 새 알림이다.
    states.BeginFrame();
    CHECK(states.Update(ViewA, TemporalUpscalerMethod::XeSS, notRegistered).Value().warn);
    // 이유가 사라졌다가(내장 고름) 다시 생기면 또 한 번이다.
    states.BeginFrame();
    CHECK(!states
               .Update(ViewA, TemporalUpscalerMethod::Builtin,
                       Chosen(TemporalUpscalerMethod::Builtin))
               .Value()
               .warn);
    states.BeginFrame();
    CHECK(states.Update(ViewA, TemporalUpscalerMethod::XeSS, notRegistered).Value().warn);
    // 같은 방식의 다른 이유도 새 알림이다.
    states.BeginFrame();
    CHECK(states
              .Update(ViewA, TemporalUpscalerMethod::XeSS,
                      Unavailable(TemporalUpscalerUnavailableReason::Unsupported))
              .Value()
              .warn);
    // 한 프레임에 같은 view 두 번은 InvalidArgument다.
    CHECK(states.Update(ViewA, TemporalUpscalerMethod::XeSS, notRegistered).Error() ==
          ErrorCode::InvalidArgument);
}

// view 상태: 방식이 바뀌면 이전 어댑터를 놓고, 같은 방식 유지·내장 → 어댑터는 놓지 않으며, 없는
// view는 지우고 어댑터였으면 놓는다.
TEST(TemporalUpscaler_ViewStatesRetire) {
    SystemAllocator allocator;
    render::TemporalUpscalerViewStates states(allocator);
    Array<render::TemporalUpscalerViewRetire> retired(allocator);
    const auto fsr = Chosen(TemporalUpscalerMethod::Fsr);
    const auto dlss = Chosen(TemporalUpscalerMethod::Dlss);
    const auto builtin = Chosen(TemporalUpscalerMethod::Builtin);

    states.BeginFrame();
    CHECK(!states.Update(ViewA, TemporalUpscalerMethod::Fsr, fsr).Value().retire);
    CHECK(!states.Update(ViewB, TemporalUpscalerMethod::Builtin, builtin).Value().retire);
    REQUIRE(states.EndFrame(retired));
    CHECK(retired.IsEmpty());
    CHECK(states.MethodOf(ViewA) == TemporalUpscalerMethod::Fsr);
    CHECK(states.MethodOf(ViewB) == TemporalUpscalerMethod::Builtin);

    // 같은 방식 유지는 놓지 않는다.
    states.BeginFrame();
    CHECK(!states.Update(ViewA, TemporalUpscalerMethod::Fsr, fsr).Value().retire);
    // 내장 → 어댑터는 놓을 것이 없다.
    CHECK(!states.Update(ViewB, TemporalUpscalerMethod::Dlss, dlss).Value().retire);
    REQUIRE(states.EndFrame(retired));

    // FSR → DLSS는 FSR을 놓고, 내장으로 돌아가면(쓸 수 없음) DLSS를 놓는다.
    states.BeginFrame();
    auto changed = states.Update(ViewA, TemporalUpscalerMethod::Dlss, dlss);
    CHECK(changed.Value().retire && changed.Value().retireMethod == TemporalUpscalerMethod::Fsr);
    auto fellBack = states.Update(ViewB, TemporalUpscalerMethod::Dlss,
                                  Unavailable(TemporalUpscalerUnavailableReason::Unsupported));
    CHECK(fellBack.Value().retire && fellBack.Value().retireMethod == TemporalUpscalerMethod::Dlss);
    CHECK(fellBack.Value().warn);
    REQUIRE(states.EndFrame(retired));
    CHECK(retired.IsEmpty());

    // B만 오면 A(DLSS)는 지워지고 놓을 목록에 든다. B(내장)는 다음 프레임에 빠져도 목록에 없다.
    states.BeginFrame();
    (void)states.Update(ViewB, TemporalUpscalerMethod::Builtin, builtin);
    REQUIRE(states.EndFrame(retired));
    REQUIRE(retired.Size() == 1);
    CHECK(retired[0].view == ViewA && retired[0].method == TemporalUpscalerMethod::Dlss);
    CHECK(states.ViewCount() == 1);
    CHECK(states.MethodOf(ViewA) == TemporalUpscalerMethod::Builtin);
    states.BeginFrame();
    REQUIRE(states.EndFrame(retired));
    CHECK(retired.IsEmpty());
    CHECK(states.ViewCount() == 0);
}

// 별도 반투명을 넘기는 것은 스스로 합성하는 방식의 1표본 view뿐이다(54.3절).
TEST(TemporalUpscaler_DefersSeparateTranslucency) {
    render::TemporalUpscalerAvailability availability = FsrOnly(true);
    render::TemporalUpscalerAvailabilityEntry& own =
        availability.methods[static_cast<uint32>(TemporalUpscalerMethod::SuperResolution)];
    own.registered = true;
    own.supported = true;
    own.composesSeparateTranslucency = true;
    const auto defers = [&](TemporalUpscalerMethod method, uint32 samples) noexcept {
        return render::DefersSeparateTranslucency(availability, method, samples);
    };
    CHECK(defers(TemporalUpscalerMethod::SuperResolution, 1));
    CHECK(!defers(TemporalUpscalerMethod::SuperResolution, 4));
    CHECK(!defers(TemporalUpscalerMethod::Fsr, 1));
    CHECK(!defers(TemporalUpscalerMethod::Builtin, 1));
    CHECK(!defers(static_cast<TemporalUpscalerMethod>(render::TemporalUpscalerMethodCount), 1));

    render::PostSuperResolutionSettings settings;
    CHECK(settings.forceSeparateTranslucency);
    const auto allows = [&](bool view, TemporalUpscalerMethod method) noexcept {
        return render::AllowsSeparateTranslucency(view, method, settings);
    };
    CHECK(allows(true, TemporalUpscalerMethod::Builtin));
    CHECK(!allows(false, TemporalUpscalerMethod::Builtin));
    CHECK(!allows(false, TemporalUpscalerMethod::Fsr));
    CHECK(allows(false, TemporalUpscalerMethod::SuperResolution));
    settings.forceSeparateTranslucency = false;
    CHECK(!allows(false, TemporalUpscalerMethod::SuperResolution));
    CHECK(allows(true, TemporalUpscalerMethod::SuperResolution));
}

// RendererGpu 등록: 쓸 수 있음을 적고, 같은 방식 둘·null·Builtin은 거부한다.
TEST(TemporalUpscaler_RendererGpuRegistration) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    render::RendererGpu gpu(allocator, renderer, render::RendererGpuDesc{});
    const graphics::DeviceCaps caps{};
    const auto& before = gpu.TemporalUpscalerAvailabilityInfo()
                             .methods[static_cast<uint32>(TemporalUpscalerMethod::Fsr)];
    CHECK(!before.registered);
    CHECK(!before.version.IsKnown());

    auto fsr = MakeFake(allocator, TemporalUpscalerMethod::Fsr, true);
    REQUIRE(fsr);
    REQUIRE(gpu.SetTemporalUpscalerAdapter(caps, Move(fsr.Value())));
    const auto& entry = gpu.TemporalUpscalerAvailabilityInfo()
                            .methods[static_cast<uint32>(TemporalUpscalerMethod::Fsr)];
    CHECK(entry.registered && entry.supported);
    CHECK(entry.minFraction == 0.5f && entry.maxFraction == 1.0f);
    CHECK(entry.needsPreTranslucencyColor && entry.composesSeparateTranslucency);
    CHECK(entry.distortsLens);
    const render::UpscalerVersion version{310, 9, 16};
    CHECK(entry.version == version);
    CHECK(!entry.propagatesAlpha && !entry.orthographic);

    auto again = MakeFake(allocator, TemporalUpscalerMethod::Fsr, true);
    REQUIRE(again);
    CHECK(gpu.SetTemporalUpscalerAdapter(caps, Move(again.Value())).Error() ==
          ErrorCode::AlreadyRegistered);
    auto builtin = MakeFake(allocator, TemporalUpscalerMethod::Builtin, true);
    REQUIRE(builtin);
    CHECK(gpu.SetTemporalUpscalerAdapter(caps, Move(builtin.Value())).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(gpu.SetTemporalUpscalerAdapter(caps, UniquePtr<render::TemporalUpscalerAdapter>{})
              .Error() == ErrorCode::InvalidArgument);

    // 지원 안 함도 등록은 된다(고르기가 Unsupported로 알린다).
    auto dlss = MakeFake(allocator, TemporalUpscalerMethod::Dlss, false);
    REQUIRE(dlss);
    REQUIRE(gpu.SetTemporalUpscalerAdapter(caps, Move(dlss.Value())));
    const auto& dlssEntry = gpu.TemporalUpscalerAvailabilityInfo()
                                .methods[static_cast<uint32>(TemporalUpscalerMethod::Dlss)];
    CHECK(dlssEntry.registered && !dlssEntry.supported);
    CHECK(gpu.LatestTemporalUpscaler(render::RenderSceneId{1, 1, 0}, ViewA) ==
          TemporalUpscalerMethod::Builtin);
}

} // namespace temporal_upscaler_selection_tests_file
