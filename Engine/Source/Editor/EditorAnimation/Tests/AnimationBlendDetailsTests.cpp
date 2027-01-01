#include "AnimationBlendDetailsTestBench.h"

#include <Animation/Skeleton.h>

// 블렌드의 속성 화면이다(Docs/Design/AnimationBlend 10.6.2절).
namespace rocks::editor::animation_blend_details_tests {

using namespace animation_blend_details_test_support;

TEST(EditorAnimation_BlendDetailsOrderAndRows) {
    BlendDetailsBench bench;
    REQUIRE(bench.ready);
    const StringView order[] = {"Axis Settings", "Analysis", "Blend Samples", "Input Interpolation",
                                "Sample Smoothing"};
    for (uint32 index = 0; index < 5; ++index) {
        CHECK(bench.IsTagged(bench.Source().RootKey(index), order[index]));
    }

    // 축은 하나이고, 행의 차례는 이름, 범위, 눈금, 붙이기, 감기, 완화다.
    const uint64 axis = bench.Row("Axis Settings", "Horizontal Axis");
    REQUIRE(axis != 0 && bench.Row("Axis Settings", "Vertical Axis") == 0);
    const StringView rows[] = {"name",       "min",       "max",          "gridDivisions",
                               "snapToGrid", "wrapInput", "smoothingTime"};
    REQUIRE(bench.Source().ChildCount(axis) >= 7);
    for (uint32 index = 0; index < 7; ++index) {
        CHECK(bench.IsTagged(bench.Source().ChildKey(axis, index), rows[index]));
    }

    // 배열 그대로의 행은 없다. 축이 하나면 대각선과 배율 축도 없다.
    CHECK(bench.Row("Axis Settings", "axes") == 0 && bench.Row("Analysis", "analysis") == 0);
    CHECK(bench.Row("Input Interpolation", "diagonal") == 0);
    CHECK(bench.Row("Input Interpolation", "rateAxis") == 0);
    CHECK(bench.Row("Input Interpolation", "ScaleAnimation") != 0);
    // 가산이 아니라 미리 보기의 바탕을 묻지 않는다.
    CHECK(bench.Row("Preview", "previewBaseClip") == 0);
    CHECK(bench.IsNamed(bench.Row("Blend Samples", "Count"), "2 Samples"));
    CHECK(bench.IsNamed(bench.Row("Blend Samples", "Sample1"), "Run (1)"));
}

TEST(EditorAnimation_BlendDetailsEditAxis) {
    BlendDetailsBench bench;
    REQUIRE(bench.ready);
    const uint64 top = bench.Row("Axis Settings", "max");
    const SharedPtr<ui::Element> max = bench.Cell(top);
    const SharedPtr<ui::Element> divisions =
        bench.Cell(bench.Row("Axis Settings", "gridDivisions"));
    REQUIRE(max && divisions && Number(max.Get()) == Optional<double>(600.0));
    // 눈금에 붙이면 표본도 붙는다.
    REQUIRE(bench.ChangeBlend([](AnimationBlend& blend) noexcept {
        blend.samples[1].position.x = 330.0f;
        return true;
    }));
    const SharedPtr<ui::Element> snap = bench.Cell(bench.Row("Axis Settings", "snapToGrid"));
    REQUIRE(snap && Press(Part<ui::CheckBox>(snap)));
    CHECK(bench.assets.edits.Axes()[0].snapToGrid && Near(bench.At(1).position.x, 300.0));

    // 붙이는 동안에는 눈금의 간격을 지킨다.
    REQUIRE(Enter(max.Get(), 1200.0));
    CHECK(bench.assets.edits.Axes()[0].max == 1200.0f);
    CHECK(Number(divisions.Get()) == Optional<double>(12.0));
    REQUIRE(Enter(divisions.Get(), 0.0));
    CHECK(bench.assets.edits.Axes()[0].gridDivisions == 12 && bench.assets.failures == 1);
    CHECK(Number(divisions.Get()) == Optional<double>(12.0));

    bench.Frame();
    const uint64 snapRow = bench.Row("Axis Settings", "snapToGrid");
    REQUIRE(bench.CanReset(snapRow));
    bench.Source().OnResetToDefault(snapRow);
    CHECK(!bench.assets.edits.Axes()[0].snapToGrid);
}

TEST(EditorAnimation_BlendDetailsChooseFunction) {
    BlendDetailsBench bench;
    REQUIRE(bench.ready);
    // 가져온 에셋은 분석이 비어 있을 수 있다.
    REQUIRE(bench.ChangeBlend([](AnimationBlend& blend) noexcept {
        blend.analysis.Clear();
        return true;
    }));
    CHECK(bench.Row("Analysis", "Analyze") == 0);
    CHECK(bench.Row("Analysis", "HorizontalSettings") == 0);
    const SharedPtr<ui::Element> cell = bench.Cell(bench.Row("Analysis", "HorizontalFunction"));
    ui::TextComboBox* const list = Part<ui::TextComboBox>(cell);
    REQUIRE(list != nullptr && list->SelectedIndex() == 0);
    const usize records = bench.assets.History().UndoCount();
    REQUIRE(list->Select(static_cast<int32>(AnimationBlendAnalysisFunction::Velocity)));
    CHECK(bench.assets.History().UndoCount() == records + 1);
    bench.Frame();
    CHECK(bench.IsNamed(bench.Row("Analysis", "Analyze"), "Analyze 2 Samples"));
    CHECK(bench.Row("Analysis", "bone") != 0 && bench.Row("Blend Samples", "Move") != 0);

    // 함수를 되돌리면 설정도 사라진다.
    const uint64 row = bench.Row("Analysis", "HorizontalFunction");
    REQUIRE(bench.CanReset(row));
    bench.Source().OnResetToDefault(row);
    bench.Frame();
    CHECK(bench.Row("Analysis", "bone") == 0 && bench.Row("Blend Samples", "Move") == 0);
}

TEST(EditorAnimation_BlendDetailsAnalyzeButton) {
    BlendDetailsBench bench;
    REQUIRE(bench.ready && bench.AnalyzeBoth());
    bench.Frame();
    const SharedPtr<ui::Element> cell = bench.Cell(bench.Row("Analysis", "Analyze"));
    REQUIRE(Press(Part<ui::Button>(cell)));
    CHECK(Near(bench.At(0).position.x, 100.0, 1.0) && Near(bench.At(1).position.x, 400.0, 1.0));
    // 한 장 표본이 있으면 안내만 남는다.
    REQUIRE(bench.ChangeBlend([](AnimationBlend& blend) noexcept {
        blend.samples[0].useSingleFrame = true;
        return true;
    }));
    bench.Frame();
    CHECK(bench.Row("Analysis", "Analyze") == 0 && bench.Row("Analysis", "bone") == 0);
    const SharedPtr<ui::Element> notice = bench.WholeRow(bench.Row("Analysis", "SingleFrame"));
    REQUIRE(notice);
    CHECK(HasText(notice.Get(), "Analysis does not work with single frame samples."));
}

TEST(EditorAnimation_BlendDetailsSamples) {
    BlendDetailsBench bench;
    REQUIRE(bench.ready);
    // 처음에는 접혀 있다.
    ui::PropertyGridItem item;
    REQUIRE(bench.Source().Describe(bench.Row("Blend Samples", "Sample1"), item));
    CHECK(!bench.Source().InitialExpansion(item, false, true));

    const SharedPtr<ui::Element> header = bench.WholeRow(bench.Row("Blend Samples", "Sample1"));
    REQUIRE(header && HasText(header.Get(), "Run (1)"));
    CHECK(TipShows(Part<ui::Button>(header), "Select this sample in the blend grid"));
    REQUIRE(Press(Part<ui::Button>(header)));
    CHECK(bench.selected == Optional<uint32>(1));

    // 문제가 생기면 툴팁이 까닭이다. 클립을 바꾸면 이름이 따라간다. 다시 짓지 않는다.
    REQUIRE(bench.ChangeBlend([](AnimationBlend& blend) noexcept {
        blend.samples[1].position.x = 0.0f;
        return true;
    }));
    CHECK(!TipShows(Part<ui::Button>(header), "Select this sample in the blend grid"));
    REQUIRE(bench.assets.edits.ReplaceClip(1, FixedId(JogId)));
    bench.Follow();
    CHECK(HasText(header.Get(), "Jog (1)"));

    REQUIRE(bench.assets.edits.RemoveSample("Remove", 0));
    bench.Frame();
    CHECK(bench.IsNamed(bench.Row("Blend Samples", "Count"), "1 Sample"));
    CHECK(bench.Row("Blend Samples", "Sample1") == 0);
    const SharedPtr<ui::Element> count = bench.Cell(bench.Row("Blend Samples", "Count"));
    REQUIRE(Press(Part<ui::Button>(count)));
    CHECK(bench.assets.edits.Samples().IsEmpty());
    bench.Frame();
    CHECK(bench.Row("Blend Samples", "Count") == 0);
}

TEST(EditorAnimation_BlendDetailsScaleAnimation) {
    BlendDetailsBench bench;
    REQUIRE(bench.ready);
    const auto rate = [&bench]() noexcept {
        AnimationBlendRateAxis axis = AnimationBlendRateAxis::None;
        CHECK(bench.assets.edits.ReadBlend(Delegate<void(const AnimationBlend&)>::CreateLambda(
            [&axis](const AnimationBlend& blend) noexcept { axis = blend.rateAxis; })));
        return axis;
    };
    const SharedPtr<ui::Element> cell =
        bench.Cell(bench.Row("Input Interpolation", "ScaleAnimation"));
    REQUIRE(cell);
    const bool wasOn = IsChecked(cell.Get());
    CHECK(wasOn == (rate() == AnimationBlendRateAxis::First));
    REQUIRE(Press(Part<ui::CheckBox>(cell)));
    CHECK((rate() == AnimationBlendRateAxis::First) != wasOn);
}

TEST(EditorAnimation_BlendDetailsBoneProfile) {
    BlendDetailsBench bench;
    REQUIRE(bench.ready);
    auto upper = bench.assets.env.names.TryIntern("Upper");
    auto gone = bench.assets.env.names.TryIntern("Gone");
    REQUIRE(upper && gone);
    REQUIRE(bench.assets.Change<Skeleton>(
        bench.assets.Asset(SkeletonId), [&](Skeleton& skeleton) noexcept {
            BoneBlendProfile profile(bench.assets.env.allocator);
            profile.name = upper.Value();
            return skeleton.blendProfiles.TryPushBack(Move(profile)).IsOk();
        }));
    REQUIRE(bench.ChangeBlend([&](AnimationBlend& blend) noexcept {
        blend.boneProfile = gone.Value();
        return true;
    }));
    bench.Frame();
    // 없는 이름은 그대로 보이고 오류로 표시한다.
    uint64 row = bench.Row("Sample Smoothing", "boneProfile");
    ui::PropertyGridItem item;
    REQUIRE(row != 0 && bench.Source().Describe(row, item));
    CHECK(item.nameWarningIsError &&
          ShowsAs(item.nameWarning.text, "The skeleton has no blend profile named Gone."));
    // 이름의 툴팁은 필드의 설명 그대로다.
    CHECK(!ShowsAs(item.toolTip.text, "The skeleton has no blend profile named Gone."));
    SharedPtr<ui::Element> cell = bench.Cell(row);
    ui::TextComboBox* list = Part<ui::TextComboBox>(cell);
    REQUIRE(list != nullptr && list->OptionCount() == 3 && list->SelectedIndex() == 2);
    REQUIRE(list->Select(1));
    bench.Frame();
    row = bench.Row("Sample Smoothing", "boneProfile");
    REQUIRE(row != 0 && bench.Source().Describe(row, item));
    CHECK(item.nameWarning.text.IsEmpty() && bench.CanReset(row));
    cell = bench.Cell(row);
    list = Part<ui::TextComboBox>(cell);
    CHECK(list != nullptr && list->OptionCount() == 2 && list->SelectedIndex() == 1);
}

// 표본이 가장 많아도 행이 모두 있다.
TEST(EditorAnimation_BlendDetailsManySamples) {
    BlendDetailsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ChangeBlend([](AnimationBlend& blend) noexcept {
        while (blend.samples.Size() < AnimationBlendMaxSamples) {
            AnimationBlendSample sample;
            sample.position.x = 2.0f * static_cast<float>(blend.samples.Size());
            if (!blend.samples.TryPushBack(sample)) {
                return false;
            }
        }

        return true;
    }));
    bench.Frame();
    CHECK(bench.Row("Blend Samples", "Sample255") != 0);
    CHECK(bench.Row("Sample Smoothing", "boneProfile") != 0);
}

TEST(EditorAnimation_BlendDetailsRelease) {
    BlendDetailsBench bench;
    REQUIRE(bench.ready);
    const SharedPtr<ui::Element> max = bench.Cell(bench.Row("Axis Settings", "max"));
    REQUIRE(max);
    bench.details->Release();
    bench.cells.Refresh();
    CHECK(!Enter(max.Get(), 900.0) && bench.assets.edits.Axes()[0].max == 600.0f);
    bench.details->Refresh();
}

} // namespace rocks::editor::animation_blend_details_tests
