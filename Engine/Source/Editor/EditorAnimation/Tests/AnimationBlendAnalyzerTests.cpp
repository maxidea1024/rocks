#include "AnimationBlendDetailsTestBench.h"

// 놓은 표본을 잰 자리로 옮기기다(Docs/Design/AnimationBlend 10.6.2절).
namespace rocks::editor::animation_blend_analyzer_tests {

using namespace animation_blend_details_test_support;

TEST(EditorAnimation_BlendAnalyzerNeedsAnalysis) {
    BlendCellsBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.analyzer.UsesAnalysis() && !bench.analyzer.WouldMove(0, {}));
    CHECK(bench.analyzer.AnalyzeSamples().Error() == ErrorCode::NotReady);
    REQUIRE(bench.AnalyzeBoth());
    CHECK(bench.analyzer.UsesAnalysis(0) && !bench.analyzer.UsesAnalysis(1));
    // 한 장 표본이 하나라도 있으면 재지 않는다.
    REQUIRE(bench.ChangeBlend([](AnimationBlend& blend) noexcept {
        blend.samples[1].useSingleFrame = true;
        return true;
    }));
    CHECK(!bench.analyzer.UsesAnalysis());
    bench.analyzer.Release();
    CHECK(bench.analyzer.Measure(0, 0).Error() == ErrorCode::NotReady);
}

TEST(EditorAnimation_BlendAnalyzerMovesSample) {
    BlendCellsBench bench;
    REQUIRE(bench.ready && bench.AnalyzeBoth());
    const usize records = bench.assets.History().UndoCount();
    const auto measured = bench.analyzer.Measure(1, 0);
    REQUIRE(measured);
    CHECK(Near(measured.Value(), 400.0, 1.0));
    CHECK(bench.analyzer.WouldMove(1, {}) && bench.analyzer.WouldMove(1, 0));
    // 분석하지 않는 축과 없는 표본이다.
    CHECK(!bench.analyzer.WouldMove(1, 1) && !bench.analyzer.WouldMove(9, {}));
    REQUIRE(bench.analyzer.MoveSample(1, {}));
    CHECK(Near(bench.At(1).position.x, 400.0, 1.0) && Near(bench.assets.Stored(1), 400.0, 1.0));
    CHECK(bench.assets.History().UndoCount() == records + 1 && bench.notices == 0);
    // 이미 그 자리다.
    CHECK(!bench.analyzer.WouldMove(1, {}));
    // 끄는 동안에는 잠깐 꺼진다.
    REQUIRE(bench.assets.edits.BeginEdit(Text::FromValue("Drag")));
    CHECK(!bench.analyzer.WouldMove(0, {}));
    bench.assets.edits.EndEdit(false);
}

TEST(EditorAnimation_BlendAnalyzerDuplicates) {
    BlendCellsBench bench;
    REQUIRE(bench.ready && bench.AnalyzeBoth());
    REQUIRE(bench.ChangeBlend([](AnimationBlend& blend) noexcept {
        blend.samples[1].includeInAnalyzeAll = false;
        return true;
    }));
    const auto added = bench.analyzer.Duplicate(1);
    REQUIRE(added);
    REQUIRE(added.Value() == 2 && bench.assets.edits.Samples().Size() == 3);
    CHECK(Near(bench.At(2).position.x, 400.0, 1.0) && bench.At(1).position.x == 300.0f);
    CHECK(bench.assets.edits.SampleClip(2) == FixedId(RunId) && !bench.At(2).includeInAnalyzeAll);
    // 그 자리에 이미 있으면 더하지 않고 알린다. 단추는 켜져 있어 까닭을 볼 수 있다.
    CHECK(bench.analyzer.WouldMove(1, {}));
    CHECK(!bench.analyzer.Duplicate(1) && bench.assets.failures == 1);
    CHECK(bench.assets.edits.Samples().Size() == 3);
}

TEST(EditorAnimation_BlendAnalyzerMovesAllAtOnce) {
    BlendCellsBench bench;
    REQUIRE(bench.ready && bench.AnalyzeBoth());
    const usize records = bench.assets.History().UndoCount();
    REQUIRE(bench.analyzer.AnalyzeSamples());
    CHECK(Near(bench.At(0).position.x, 100.0, 1.0) && Near(bench.At(1).position.x, 400.0, 1.0));
    CHECK(bench.assets.History().UndoCount() == records + 1 && bench.notices == 0);
    // 움직일 것이 없으면 기록하지 않는다.
    REQUIRE(bench.analyzer.AnalyzeSamples());
    CHECK(bench.assets.History().UndoCount() == records + 1);
    // 뺀 표본은 그대로다.
    REQUIRE(bench.SetSpeed(WalkId, 200.0f) && bench.SetSpeed(RunId, 500.0f));
    REQUIRE(bench.ChangeBlend([](AnimationBlend& blend) noexcept {
        blend.samples[0].includeInAnalyzeAll = false;
        return true;
    }));
    REQUIRE(bench.analyzer.AnalyzeSamples());
    CHECK(Near(bench.At(0).position.x, 100.0, 1.0) && Near(bench.At(1).position.x, 500.0, 1.0));
}

// 재지 못한 표본은 두고 나머지를 옮긴다. 몇 개인지 알린다.
TEST(EditorAnimation_BlendAnalyzerReportsUnmeasured) {
    BlendCellsBench bench;
    REQUIRE(bench.ready && bench.AnalyzeSpeed() && bench.SetSpeed(RunId, 400.0f));
    // Walk에는 소스가 없다.
    REQUIRE(bench.assets.Change<AnimationClip>(bench.assets.Asset(WalkId),
                                               [](AnimationClip& clip) noexcept {
                                                   clip.source.frameCount = 0;
                                                   return true;
                                               }));
    REQUIRE(bench.assets.edits.Revision() != 0 && !bench.analyzer.Measure(0, 0));
    CHECK(!bench.analyzer.WouldMove(0, {}));
    REQUIRE(bench.analyzer.AnalyzeSamples());
    CHECK(bench.At(0).position.x == 0.0f && Near(bench.At(1).position.x, 400.0, 1.0));
    CHECK(bench.notices == 1 && !bench.lastNotice.IsEmpty());
    CHECK(!bench.analyzer.MoveSample(0, {}) && !bench.analyzer.Duplicate(0));
    CHECK(bench.notices == 3 && bench.assets.edits.Samples().Size() == 2);
}

} // namespace rocks::editor::animation_blend_analyzer_tests
