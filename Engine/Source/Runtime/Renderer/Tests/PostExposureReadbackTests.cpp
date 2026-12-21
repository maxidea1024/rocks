#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Curves/TangentCurve.h>
#include <Platform/Memory.h>
#include <RenderData/PostCurve.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/PostExposure.h>
#include <Renderer/PostExposureReadback.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 노출 readback·자동 노출 전 배율·후처리 커브 시험이다(Docs/Design/Renderer 51.3절·51.4.1절 PP1a):
// UE UpdatePreExposure 우선순위, 판 부호화 왕복, 나쁜 값 거르기, readback ring 회수 순서(가장 새
// 준비 칸·준비 안 된 칸에서 멈춤·오류 칸 버림), Renderer::BuildViews의 Automatic view, PostCurve =
// TangentCurve 평가.
using namespace rocks;

namespace post_exposure_readback_tests_file {

using render::ExposureReadbackRing;
using render::ExposureReadbackValues;
using render::PreExposureInputs;
using render::PreExposureMode;
using render::RenderSceneId;
using render::ViewDesc;
using render::ViewId;

constexpr RenderSceneId Scene{3, 1, 0};

graphics::ReadbackHandle Handle(uint32 index) noexcept {
    return graphics::ReadbackHandle{SlotHandle{index, 1}};
}

ViewDesc AutomaticView() noexcept {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(32, 32);
    desc.bufferSize = IntVec2(32, 32);
    desc.preExposureMode = PreExposureMode::Automatic;
    return desc;
}

// 정해진 값을 주는 직전 노출 공급자다.
class FixedFeedback final : public render::ExposureFeedbackSource {
public:
    render::ViewExposureFeedback ExposureFeedbackOf(RenderSceneId scene,
                                                    ViewId view) const noexcept override {
        ++queries;
        return scene == Scene && view == ViewId{SlotHandle{0, 1}} ? value
                                                                  : render::ViewExposureFeedback{};
    }

    render::ViewExposureFeedback value;
    mutable uint32 queries = 0;
};

} // namespace post_exposure_readback_tests_file

using namespace post_exposure_readback_tests_file;

// UE UpdatePreExposure 우선순위: Fixed 값, 관련 없음 1, 고정값, 수동 고정 노출, 직전 노출(없으면 1)
// × tint(하한 0.0001) × 평균 지역 노출. readback은 마지막 갈래(수동 포함)만이다.
TEST(PostExposureReadback_DecidesPreExposureInUeOrder) {
    PreExposureInputs inputs;
    inputs.fixedPreExposure = 0.25f;
    inputs.feedback.lastExposure = 3.0f;
    auto decided = render::DecidePreExposure(inputs);
    CHECK(decided.preExposure == 0.25f);
    CHECK(!decided.readback);

    inputs.mode = PreExposureMode::Automatic;
    decided = render::DecidePreExposure(inputs);
    CHECK(decided.preExposure == 3.0f);
    CHECK(decided.readback);

    inputs.feedback.lastAverageLocalExposure = 0.5f;
    inputs.tintLuminance = 2.0f;
    decided = render::DecidePreExposure(inputs);
    CHECK(decided.preExposure == 3.0f);

    inputs.tintLuminance = 0.0f;
    decided = render::DecidePreExposure(inputs);
    CHECK(decided.preExposure == 3.0f * 0.5f * render::PreExposureMinTintLuminance);

    inputs.tintLuminance = 1.0f;
    inputs.feedback.lastExposure = 0.0f;
    decided = render::DecidePreExposure(inputs);
    CHECK(decided.preExposure == 0.5f);
    CHECK(decided.readback);

    inputs.manualExposure = true;
    inputs.fixedExposure = 8.0f;
    inputs.feedback.lastExposure = 3.0f;
    decided = render::DecidePreExposure(inputs);
    CHECK(decided.preExposure == 4.0f);
    CHECK(decided.readback);

    inputs.overrideValue = 6.0f;
    decided = render::DecidePreExposure(inputs);
    CHECK(decided.preExposure == 6.0f);
    CHECK(!decided.readback);

    inputs.relevant = false;
    decided = render::DecidePreExposure(inputs);
    CHECK(decided.preExposure == 1.0f);
    CHECK(!decided.readback);
}

// 판 부호화는 float bit 그대로(작은 끝 byte, 쓰지 않는 texel 0)이고 왕복한다.
TEST(PostExposureReadback_BoardEncodingRoundTrips) {
    ExposureReadbackValues values;
    values.exposure[0] = 1.5f;
    values.exposure[1] = -0.0f;
    values.exposure[2] = 0.18f;
    values.exposure[3] = platform::BitCast<float>(0x7f800000u);
    values.averageLocalExposure = 0.75f;
    uint8 bytes[render::ExposureReadbackBytes];
    for (uint8& byte : bytes) {
        byte = 0xAB;
    }

    render::EncodeExposureReadback(values, Span<uint8>(bytes));
    const uint32 bits = platform::BitCast<uint32>(1.5f);
    CHECK(bytes[0] == (bits & 0xFFu) && bytes[3] == (bits >> 24));
    for (usize at = render::ExposureReadbackFloatCount * 4; at < render::ExposureReadbackBytes;
         ++at) {
        CHECK(bytes[at] == 0);
    }

    const ExposureReadbackValues decoded = render::DecodeExposureReadback(Span<const uint8>(bytes));
    for (uint32 index = 0; index < 4; ++index) {
        CHECK(platform::BitCast<uint32>(decoded.exposure[index]) ==
              platform::BitCast<uint32>(values.exposure[index]));
    }

    CHECK(decoded.averageLocalExposure == 0.75f);
}

// 쓸 수 있는 값은 다섯 float 유한·노출과 평균 지역 노출 > 0이다. 직전 값은 x·z·평균 지역 노출이다.
TEST(PostExposureReadback_RejectsBadValuesAndMapsFeedback) {
    ExposureReadbackValues values;
    values.exposure[0] = 2.0f;
    values.exposure[2] = 0.36f;
    values.averageLocalExposure = 1.25f;
    CHECK(render::ExposureReadbackUsable(values));
    const render::ViewExposureFeedback feedback = render::ExposureFeedbackFrom(values);
    CHECK(feedback.lastExposure == 2.0f);
    CHECK(feedback.lastAverageSceneLuminance == 0.36f);
    CHECK(feedback.lastAverageLocalExposure == 1.25f);

    ExposureReadbackValues bad = values;
    bad.exposure[0] = 0.0f;
    CHECK(!render::ExposureReadbackUsable(bad));
    bad = values;
    bad.averageLocalExposure = -1.0f;
    CHECK(!render::ExposureReadbackUsable(bad));
    bad = values;
    bad.exposure[3] = platform::BitCast<float>(0x7fc00000u);
    CHECK(!render::ExposureReadbackUsable(bad));
    bad = values;
    bad.averageLocalExposure = NumericLimits<float>::Max() * 2.0f;
    CHECK(!render::ExposureReadbackUsable(bad));

    const render::ViewExposureFeedback first;
    CHECK(first.lastExposure == 0.0f && first.lastAverageSceneLuminance == 0.0f &&
          first.lastAverageLocalExposure == 1.0f);
}

// ring은 4칸이고 오래된 칸부터 준비된 칸을 회수해 가장 새 값을 낸다(준비 안 된 칸에서 멈춘다 —
// UE GetLatestReadbackBuffer). 오류 칸은 놓고 센다.
TEST(PostExposureReadback_RingCollectsOldestFirst) {
    ExposureReadbackRing ring;
    for (uint32 index = 1; index <= render::ExposureReadbackRingSize; ++index) {
        CHECK(!ring.Full());
        ring.Push(Handle(index));
    }

    CHECK(ring.Full());
    CHECK(ring.Oldest() == Handle(1));
    uint32 readyUpTo = 2;
    uint32 failing = 0;
    SystemAllocator allocator;
    Array<uint32> released(allocator);
    auto tryRead = [&](graphics::ReadbackHandle handle, Span<uint8> bytes) noexcept {
        if (handle.slot.index == failing) {
            return Result<bool>::Failure(ErrorCode::Destroyed);
        }

        if (handle.slot.index > readyUpTo) {
            return Result<bool>::Success(false);
        }

        ExposureReadbackValues values;
        values.exposure[0] = static_cast<float>(handle.slot.index);
        render::EncodeExposureReadback(values, bytes);
        return Result<bool>::Success(true);
    };
    auto release = [&](graphics::ReadbackHandle handle) noexcept {
        (void)released.TryPushBack(handle.slot.index);
    };

    auto collected = render::CollectExposureReadbacks(ring, tryRead, release);
    CHECK(collected.ready);
    CHECK(collected.latest.exposure[0] == 2.0f);
    CHECK(collected.failed == 0);
    CHECK(ring.pending == 2);
    REQUIRE(released.Size() == 2);
    CHECK(released[0] == 1 && released[1] == 2);
    CHECK(ring.Oldest() == Handle(3));

    collected = render::CollectExposureReadbacks(ring, tryRead, release);
    CHECK(!collected.ready);
    CHECK(ring.pending == 2);

    ring.Push(Handle(5));
    failing = 3;
    readyUpTo = 5;
    collected = render::CollectExposureReadbacks(ring, tryRead, release);
    CHECK(collected.ready);
    CHECK(collected.latest.exposure[0] == 5.0f);
    CHECK(collected.failed == 1);
    CHECK(ring.pending == 0);
    CHECK(released.Size() == 5);
}

// Automatic view는 BuildViews가 직전 노출 값으로 정하고(View 상수의 1 ÷ 배율도 그 값), Fixed view는
// 그대로이며 공급자에게 묻지 않는다.
TEST(PostExposureReadback_RendererBuildsAutomaticViews) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    FixedFeedback feedback;
    feedback.value.lastExposure = 4.0f;
    feedback.value.lastAverageLocalExposure = 0.5f;
    renderer.SetExposureFeedbackSource(&feedback);

    ViewDesc view = AutomaticView();
    render::RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const ViewDesc>(&view, 1);
    REQUIRE(renderer.ApplyFrame(packet, 1));
    REQUIRE(renderer.Views().Size() == 1);
    CHECK(renderer.Views()[0].view.preExposure == 2.0f);
    CHECK(renderer.Views()[0].view.exposureReadback);
    CHECK(renderer.Views()[0].constants.oneOverPreExposure == 0.5f);
    CHECK(feedback.queries == 1);

    // 수동 노출은 이번 프레임 고정 노출(UE bUseFixedExposure)이다.
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    REQUIRE(renderer.ApplyFrame(packet, 2));
    const double fixed =
        render::FixedExposureScale(render::ComputeEyeAdaptationParameters(view.post));
    CHECK(math::IsNearlyEqual(renderer.Views()[0].view.preExposure,
                              static_cast<float>(fixed) * 0.5f, 1.0e-6f));
    CHECK(renderer.Views()[0].view.exposureReadback);

    // Unlit은 노출이 표시에 영향을 주지 않는다(UE IsPreExposureRelevant).
    view.post.exposureMethod = render::AutoExposureMethod::Histogram;
    view.viewMode = render::RenderViewMode::Unlit;
    REQUIRE(renderer.ApplyFrame(packet, 3));
    CHECK(renderer.Views()[0].view.preExposure == 1.0f);
    CHECK(!renderer.Views()[0].view.exposureReadback);

    view.viewMode = render::RenderViewMode::Lit;
    view.preExposureOverride = 0.125f;
    REQUIRE(renderer.ApplyFrame(packet, 4));
    CHECK(renderer.Views()[0].view.preExposure == 0.125f);
    CHECK(!renderer.Views()[0].view.exposureReadback);

    const uint32 asked = feedback.queries;
    view.preExposureMode = PreExposureMode::Fixed;
    view.preExposure = 0.75f;
    REQUIRE(renderer.ApplyFrame(packet, 5));
    CHECK(renderer.Views()[0].view.preExposure == 0.75f);
    CHECK(!renderer.Views()[0].view.exposureReadback);
    CHECK(feedback.queries == asked);

    // 공급자가 없으면 처음 값(직전 노출 없음 — 1)이다.
    renderer.SetExposureFeedbackSource(nullptr);
    view = AutomaticView();
    REQUIRE(renderer.ApplyFrame(packet, 6));
    CHECK(renderer.Views()[0].view.preExposure == 1.0f);
    CHECK(renderer.Views()[0].view.exposureReadback);
}

// PostCurve는 TangentCurve와 같은 값(외삽·구간·키 없는 기본값)이고, 없으면 fallback, 16키를 넘으면
// CapacityExceeded다(51.3절).
TEST(PostCurve_EvaluatesLikeTangentCurve) {
    SystemAllocator allocator;
    TangentCurve curve(allocator);
    curve.preExtrapolation = CurveExtrapolation::Linear;
    curve.postExtrapolation = CurveExtrapolation::Cycle;
    REQUIRE(curve.TryAddKey(-2.0f, 1.0f));
    REQUIRE(curve.TryAddKey(0.0f, -1.0f));
    REQUIRE(curve.TryAddKey(3.0f, 2.0f));
    REQUIRE(curve.TrySetKeyInterp(1, CurveInterp::Cubic));
    curve.AutoSetTangents();
    auto made = render::MakePostCurve(curve);
    REQUIRE(made);
    CHECK(made.Value().present);
    CHECK(made.Value().keyCount == 3);
    const float times[] = {-5.0f, -2.0f, -1.0f, 0.0f, 0.5f, 1.7f, 3.0f, 4.5f, 9.25f};
    for (const float time : times) {
        CHECK(platform::BitCast<uint32>(render::EvaluatePostCurve(made.Value(), time, 7.0f)) ==
              platform::BitCast<uint32>(curve.Evaluate(time, 7.0f)));
    }

    TangentCurve empty(allocator);
    auto noKeys = render::MakePostCurve(empty);
    REQUIRE(noKeys);
    CHECK(render::EvaluatePostCurve(noKeys.Value(), 1.0f, 7.0f) == 7.0f);
    empty.defaultValue = 0.5f;
    noKeys = render::MakePostCurve(empty);
    REQUIRE(noKeys);
    CHECK(render::EvaluatePostCurve(noKeys.Value(), 1.0f, 7.0f) == 0.5f);

    const render::PostCurve absent;
    CHECK(!absent.present);
    CHECK(render::EvaluatePostCurve(absent, 1.0f, 3.0f) == 3.0f);

    TangentCurve many(allocator);
    for (uint32 index = 0; index <= render::PostCurveMaxKeys; ++index) {
        REQUIRE(many.TryAddKey(static_cast<float>(index), 0.0f));
    }

    auto tooMany = render::MakePostCurve(many);
    REQUIRE(!tooMany);
    CHECK(tooMany.Error() == ErrorCode::CapacityExceeded);
    REQUIRE(many.TryRemoveKey(0));
    CHECK(render::MakePostCurve(many));
}
