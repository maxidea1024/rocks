#include <Base/InitializerList.h>
#include <RenderData/PostSuperResolutionSettings.h>
#include <Renderer/SuperResolutionHistory.h>
#include <TestSupport/Test.h>

// temporal super resolution 이력의 수명 판단 시험이다(Docs/Design/Renderer 54.2절 8·11항,
// 54.4절).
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

// 가는 물체 판정을 켜면 덮임 이력만 새로 만들고 나머지는 잇는다. 그 크기는 guide를 따른다.
TEST(SuperResolutionHistory_ThinGeometryToggle) {
    auto request = SameRequest();
    const auto off = render::PlanSuperResolutionHistory(WrittenState(), WrittenState(), request);
    CHECK(!off.recreateCoverage);
    request.thinGeometry = true;
    const auto on = render::PlanSuperResolutionHistory(WrittenState(), WrittenState(), request);
    CHECK(!on.reset && !on.flickerReset);
    CHECK(on.recreateCoverage && !on.recreateGuide && !on.recreateFlicker);
    auto state = WrittenState();
    state.thinGeometry = true;
    CHECK(!render::PlanSuperResolutionHistory(state, state, request).recreateCoverage);
    request.renderSize = IntVec2(1152, 648);
    CHECK(render::PlanSuperResolutionHistory(state, state, request).recreateCoverage);
}

// 끄면 벌 둘을 번갈아 쓰고 되살리지 않는다. 설정의 수는 짝수로, 간격은 홀수로 올린다.
TEST(SuperResolutionHistory_SlotsWithoutResurrection) {
    const auto off = render::MakeSuperResolutionRetention(false, 4, 31);
    CHECK(off == render::SuperResolutionRetention{});
    CHECK(off.SlotCount() == 2);
    render::SuperResolutionSequence sequence;
    for (uint32 frame = 0; frame < 7; ++frame) {
        const auto slots = render::PlanSuperResolutionSlots(off, sequence);
        CHECK(slots.write == frame % 2);
        CHECK(!slots.resurrects);
        sequence = slots.next;
    }

    const auto rounded = render::MakeSuperResolutionRetention(true, 3, 30);
    CHECK(rounded.count == 4 && rounded.interval == 31);
    CHECK(rounded.SlotCount() == 6);
    const auto exact = render::MakeSuperResolutionRetention(true, 2, 1);
    CHECK(exact.count == 2 && exact.interval == 1);
}

// 간격 3, 수 2: 프레임 0·3은 남기는 벌에, 나머지는 번갈아 쓴다. 한 바퀴(여섯 프레임) 전에는 첫
// 프레임을, 그 뒤로는 덮어쓰기 한 프레임 전에 다른 남긴 프레임으로 옮긴다.
TEST(SuperResolutionHistory_SlotsEveryThirdFrame) {
    struct Step {
        uint32 write;
        bool resurrects;
        uint32 resurrected;
    };

    const Step expected[] = {{2, false, 0}, {1, false, 0}, {0, true, 2}, {3, true, 2}, {1, true, 2},
                             {0, true, 2},  {2, true, 3},  {1, true, 3}, {0, true, 2}, {3, true, 2},
                             {1, true, 2},  {0, true, 3},  {2, true, 3}};
    const auto retention = render::MakeSuperResolutionRetention(true, 2, 3);
    render::SuperResolutionSequence sequence;
    for (const Step& step : expected) {
        const auto slots = render::PlanSuperResolutionSlots(retention, sequence);
        CHECK(slots.write == step.write);
        CHECK(slots.resurrects == step.resurrects);
        if (step.resurrects) {
            CHECK(slots.resurrected == step.resurrected);
        }

        sequence = slots.next;
    }
}

// 어떤 수·간격에서도 쓸 벌은 앞 프레임·되살릴 벌과 겹치지 않고, 되살릴 벌은 이미 쓴 벌이며 한
// 바퀴보다 오래되지 않았다. 간격이 1이면 짝수 프레임 전만 되살린다.
TEST(SuperResolutionHistory_SlotsNeverOverlap) {
    constexpr uint32 MaxSlots = 2 + render::SuperResolutionMaxPersistentFrames;
    for (const uint32 count : {2u, 4u, 16u}) {
        for (const uint32 interval : {1u, 3u, 5u, 31u}) {
            const auto retention = render::MakeSuperResolutionRetention(true, count, interval);
            const uint32 cycle = interval == 1 ? count + 2 : count * interval;
            // 벌마다 마지막으로 쓴 프레임 + 1이다(0은 쓴 적 없음).
            uint32 writtenAt[MaxSlots] = {};
            render::SuperResolutionSequence sequence;
            uint32 previous = MaxSlots;
            bool passed = true;
            for (uint32 frame = 0; frame < 4 * cycle; ++frame) {
                const auto slots = render::PlanSuperResolutionSlots(retention, sequence);
                passed = passed && slots.write < retention.SlotCount() && slots.write != previous;
                if (slots.resurrects) {
                    const uint32 written = writtenAt[slots.resurrected];
                    passed = passed && slots.resurrected != slots.write &&
                             slots.resurrected != previous && written != 0;
                    const uint32 age = frame + 1 - written;
                    passed = passed && age > 1 && age <= cycle;
                    if (interval == 1 && frame >= cycle) {
                        passed = passed && age % 2 == 1;
                    }
                }

                // 한 바퀴 뒤에는 언제나 되살릴 프레임이 있다.
                passed = passed && (slots.resurrects || frame < cycle);
                writtenAt[slots.write] = frame + 1;
                previous = slots.write;
                sequence = slots.next;
            }

            CHECK(passed);
        }
    }
}

} // namespace super_resolution_history_tests_file
