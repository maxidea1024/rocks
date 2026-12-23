#include <Renderer/SuperResolutionHistory.h>
#include <TestSupport/Test.h>

// temporal super resolution 이력의 수명 판단 시험이다(Docs/Design/Renderer 54.2절 8·11항).
using namespace rocks;

namespace super_resolution_history_tests_file {

namespace {

constexpr IntVec2 Output(1920, 1080);

// 지난 프레임에 960 × 540으로 쓴 벌이다.
render::SuperResolutionHistoryState WrittenState() noexcept {
    render::SuperResolutionHistoryState state;
    state.valid = true;
    state.flicker = true;
    state.historySize = Output;
    state.guideExtent = IntVec2(960, 540);
    state.guideSize = IntVec2(960, 540);
    state.preExposure = 1.0f;
    return state;
}

render::SuperResolutionHistoryRequest SameRequest() noexcept {
    render::SuperResolutionHistoryRequest request;
    request.historySize = Output;
    request.renderSize = IntVec2(960, 540);
    request.flicker = true;
    return request;
}

} // namespace

// 이력이 없으면 처음부터 쌓고, 쓸 벌을 모두 만든다. 알파를 쓰지 않으면 불확실도 텍스처는 없다.
TEST(SuperResolutionHistory_FirstFrame) {
    const render::SuperResolutionHistoryState none;
    const auto plan = render::PlanSuperResolutionHistory(none, none, SameRequest());
    CHECK(plan.reset);
    CHECK(!plan.flickerReset);
    CHECK(plan.recreateColor && plan.recreateGuide && plan.recreateFlicker);
    CHECK(!plan.recreateUncertainty);
    CHECK(plan.guideExtent == IntVec2(960, 540));
}

// 아무것도 바뀌지 않으면 이력을 잇고 다시 만들지 않는다. cut은 이력만 버린다.
TEST(SuperResolutionHistory_SteadyFrameAndCut) {
    const auto state = WrittenState();
    auto request = SameRequest();
    const auto plan = render::PlanSuperResolutionHistory(state, state, request);
    CHECK(!plan.reset && !plan.flickerReset);
    CHECK(!plan.recreateColor && !plan.recreateGuide);
    CHECK(!plan.recreateUncertainty && !plan.recreateFlicker);
    request.reset = true;
    const auto cut = render::PlanSuperResolutionHistory(state, state, request);
    CHECK(cut.reset);
    CHECK(!cut.recreateColor && !cut.recreateGuide && !cut.recreateFlicker);
}

// 화면 비율이 오르내려도 이력은 이어지고 guide 텍스처는 커지기만 한다.
TEST(SuperResolutionHistory_DynamicResolution) {
    const auto state = WrittenState();
    auto request = SameRequest();
    request.renderSize = IntVec2(1152, 648);
    const auto grown = render::PlanSuperResolutionHistory(state, state, request);
    CHECK(!grown.reset);
    CHECK(!grown.recreateColor);
    CHECK(grown.recreateGuide && grown.recreateFlicker);
    CHECK(grown.guideExtent == IntVec2(1152, 648));

    // 폭만 넓었던 이력에서도 축마다 큰 쪽이다.
    auto wide = state;
    wide.guideExtent = IntVec2(1200, 540);
    const auto mixed = render::PlanSuperResolutionHistory(wide, state, request);
    CHECK(mixed.guideExtent == IntVec2(1200, 648));

    request.renderSize = IntVec2(640, 360);
    const auto shrunk = render::PlanSuperResolutionHistory(state, state, request);
    CHECK(!shrunk.reset);
    CHECK(!shrunk.recreateGuide && !shrunk.recreateFlicker);
    CHECK(shrunk.guideExtent == state.guideExtent);
}

// 창 크기가 바뀌면 쓸 벌을 새 크기로 만들지만 이전 이력은 계속 읽는다. guide 여유는 다시 잡는다.
TEST(SuperResolutionHistory_OutputResize) {
    const auto state = WrittenState();
    auto request = SameRequest();
    request.historySize = IntVec2(1280, 720);
    request.renderSize = IntVec2(640, 360);
    const auto plan = render::PlanSuperResolutionHistory(state, state, request);
    CHECK(!plan.reset);
    CHECK(plan.recreateColor && plan.recreateGuide);
    CHECK(plan.guideExtent == IntVec2(640, 360));

    // 다음 프레임: 읽을 벌은 새 크기이고 쓸 벌만 옛 크기다.
    auto resized = state;
    resized.historySize = request.historySize;
    resized.guideExtent = IntVec2(640, 360);
    const auto next = render::PlanSuperResolutionHistory(resized, state, request);
    CHECK(!next.reset);
    CHECK(next.recreateColor && next.recreateGuide);
}

// 색 형식이나 알파 전파가 바뀌면 처음부터 쌓는다.
TEST(SuperResolutionHistory_FormatChange) {
    const auto state = WrittenState();
    auto request = SameRequest();
    request.fullPrecision = true;
    const auto precise = render::PlanSuperResolutionHistory(state, state, request);
    CHECK(precise.reset);
    CHECK(precise.recreateColor);
    CHECK(!precise.recreateGuide);

    request.alpha = true;
    const auto alpha = render::PlanSuperResolutionHistory(state, state, request);
    CHECK(alpha.reset);
    CHECK(alpha.recreateUncertainty);

    auto alphaState = state;
    alphaState.fullPrecision = true;
    alphaState.alpha = true;
    const auto steady = render::PlanSuperResolutionHistory(alphaState, alphaState, request);
    CHECK(!steady.reset);
    CHECK(!steady.recreateColor && !steady.recreateUncertainty);
    request.alpha = false;
    CHECK(render::PlanSuperResolutionHistory(alphaState, alphaState, request).reset);
}

// 깜박임 판정을 새로 켜면 그 이력만 처음부터다. 끄면 텍스처를 만들지 않는다.
TEST(SuperResolutionHistory_FlickerToggle) {
    auto state = WrittenState();
    state.flicker = false;
    auto request = SameRequest();
    const auto on = render::PlanSuperResolutionHistory(state, state, request);
    CHECK(!on.reset);
    CHECK(on.flickerReset);
    CHECK(on.recreateFlicker);
    request.flicker = false;
    const auto off = render::PlanSuperResolutionHistory(WrittenState(), WrittenState(), request);
    CHECK(!off.reset && !off.flickerReset && !off.recreateFlicker);
}

} // namespace super_resolution_history_tests_file
