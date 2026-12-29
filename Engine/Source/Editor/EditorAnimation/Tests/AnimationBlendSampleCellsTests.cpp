#include "AnimationBlendDetailsTestBench.h"

#include <Base/InitializerList.h>
#include <Inspector/InspectorAssetEntryBox.h>

// 표본 하나의 칸이다(Docs/Design/AnimationBlend 10.6.2절).
namespace rocks::editor::animation_blend_sample_cells_tests {

using namespace animation_blend_details_test_support;
using Row = AnimationBlendSampleRow;

TEST(EditorAnimation_BlendSampleCellsRows) {
    BlendCellsBench bench;
    REQUIRE(bench.ready);
    const AnimationBlendSampleCells& samples = *bench.samples;
    CHECK(samples.HasRow(Row::Horizontal) && !samples.HasRow(Row::Vertical));
    CHECK(!samples.HasRow(Row::Move) && !samples.HasRow(Row::Duplicate));
    CHECK(ShowsAs(samples.RowName(Row::Horizontal), "Speed"));
    CHECK(ShowsAs(samples.RowName(Row::RateScale), "Rate Scale"));
    REQUIRE(bench.AnalyzeBoth());
    CHECK(samples.HasRow(Row::Move) && samples.HasRow(Row::Duplicate));
    // 이름 칸이 단추인 행은 둘뿐이다.
    CHECK(bench.NameButton(Row::Move, 0) && !bench.NameButton(Row::RateScale, 0));
}

TEST(EditorAnimation_BlendSampleCellsWriteValues) {
    BlendCellsBench bench;
    REQUIRE(bench.ready);
    const SharedPtr<ui::Element> rate = bench.Value(Row::RateScale, 1);
    const SharedPtr<ui::Element> include = bench.Value(Row::IncludeInAnalyzeAll, 1);
    const SharedPtr<ui::Element> frame = bench.Value(Row::SingleFrame, 1);
    REQUIRE(rate && include && frame);
    REQUIRE(Number(rate.Get()) == Optional<double>(1.0) && Enter(rate.Get(), -0.5));
    CHECK(bench.At(1).rateScale == -0.5f && bench.At(0).rateScale == 1.0f);
    // 0은 받지 않고 까닭을 알린다.
    REQUIRE(Enter(rate.Get(), 0.0));
    CHECK(bench.At(1).rateScale == -0.5f && bench.assets.failures == 1);
    CHECK(Number(rate.Get()) == Optional<double>(-0.5));

    CHECK(IsChecked(include.Get()) && Press(Part<ui::CheckBox>(include)));
    CHECK(!bench.At(1).includeInAnalyzeAll && !IsChecked(include.Get()));

    // 한 장을 켜야 프레임을 고친다. 클립은 30프레임 1초다.
    CHECK(!Part<ui::NumericEntryBox>(frame)->IsEnabled());
    REQUIRE(Press(Part<ui::CheckBox>(frame)));
    CHECK(bench.At(1).useSingleFrame && Part<ui::NumericEntryBox>(frame)->IsEnabled());
    REQUIRE(Enter(frame.Get(), 15.0));
    CHECK(Near(bench.At(1).singleFrameTime, 0.5) && Number(frame.Get()) == Optional<double>(15.0));
    REQUIRE(Enter(frame.Get(), 99.0));
    CHECK(Near(bench.At(1).singleFrameTime, 1.0) && Number(frame.Get()) == Optional<double>(30.0));
    REQUIRE(Enter(frame.Get(), -4.0));
    CHECK(bench.At(1).singleFrameTime == 0.0f && Number(frame.Get()) == Optional<double>(0.0));
}

TEST(EditorAnimation_BlendSampleCellsMoveOneAxis) {
    BlendCellsBench bench;
    REQUIRE(bench.ready);
    const SharedPtr<ui::Element> speed = bench.Value(Row::Horizontal, 1);
    REQUIRE(speed && Number(speed.Get()) == Optional<double>(300.0));
    REQUIRE(Enter(speed.Get(), 450.0));
    CHECK(bench.At(1).position.x == 450.0f && bench.assets.Stored(1) == 450.0f);
    // 다른 표본의 자리다.
    REQUIRE(Enter(speed.Get(), 0.0));
    CHECK(bench.refused == 1 && bench.lastRefusal == ErrorCode::AlreadyExists);
    CHECK(bench.At(1).position.x == 450.0f && Number(speed.Get()) == Optional<double>(450.0));
    // 밖에서 옮긴 것을 따른다.
    REQUIRE(bench.ChangeBlend([](AnimationBlend& blend) noexcept {
        blend.samples[1].position.x = 120.0f;
        return true;
    }));
    CHECK(Number(speed.Get()) == Optional<double>(120.0));
}

// 칸에 놓인 클립을 쓴다. 놓을 수 있는 것만 받는다.
bool DropOn(ui::Element* root, const ui::DragEvent& event) noexcept {
    if (root == nullptr) {
        return false;
    }

    if (root->OnDragOver(event) == ui::DragOverReply::Accept) {
        return root->OnDrop(event);
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (DropOn(root->ChildAt(index), event)) {
            return true;
        }
    }

    return false;
}

TEST(EditorAnimation_BlendSampleCellsReplaceTheClip) {
    BlendCellsBench bench;
    REQUIRE(bench.ready && bench.assets.MakeClip("/Game/Horse_Run", ExtraId, OtherSkeletonId));
    const SharedPtr<ui::Element> clip = bench.Value(Row::Animation, 1);
    REQUIRE(clip && Part<InspectorAssetEntryBox>(clip) != nullptr);
    CHECK(HasText(clip.Get(), "Run"));
    const auto jog = bench.Drag(bench.Item("/Game/Jog", JogId));
    REQUIRE(jog && DropOn(clip.Get(), bench.EventAt(jog, {})));
    CHECK(bench.assets.edits.SampleClip(1) == FixedId(JogId) && bench.assets.failures == 0);
    CHECK(HasText(clip.Get(), "Jog"));
    // 스켈레톤이 다른 클립이다.
    const auto horse = bench.Drag(bench.Item("/Game/Horse_Run", ExtraId));
    REQUIRE(horse);
    CHECK(!DropOn(clip.Get(), bench.EventAt(horse, {})));
    CHECK(bench.assets.edits.SampleClip(1) == FixedId(JogId));
}

TEST(EditorAnimation_BlendSampleCellsMeasured) {
    BlendCellsBench bench;
    REQUIRE(bench.ready && bench.AnalyzeBoth());
    const SharedPtr<ui::Element> set = bench.Value(Row::Move, 1);
    const SharedPtr<ui::Element> shown = bench.Value(Row::Duplicate, 1);
    REQUIRE(set && shown && HasText(set.Get(), "Set Speed"));
    // 축이 하나면 단추도 하나다.
    CHECK(Part<ui::Button>(set, 1) == nullptr);
    REQUIRE(Press(Part<ui::Button>(set)));
    CHECK(Near(bench.At(1).position.x, 400.0, 1.0));
    bench.Follow();
    CHECK(!Part<ui::Button>(set)->IsEnabled());

    const SharedPtr<ui::Element> copy = bench.NameButton(Row::Duplicate, 0);
    REQUIRE(copy && Press(Part<ui::Button>(copy)));
    CHECK(bench.added == Optional<uint32>(2) && bench.assets.edits.Samples().Size() == 3);
}

// 없어진 표본의 칸은 비고 꺼진다. 놓은 뒤에는 아무 일도 하지 않는다.
TEST(EditorAnimation_BlendSampleCellsOutliveTheSample) {
    BlendCellsBench bench;
    REQUIRE(bench.ready);
    const SharedPtr<ui::Element> rate = bench.Value(Row::RateScale, 1);
    const SharedPtr<ui::Element> speed = bench.Value(Row::Horizontal, 1);
    const SharedPtr<ui::Element> first = bench.Value(Row::RateScale, 0);
    REQUIRE(rate && speed && first && bench.assets.edits.RemoveSample("Remove", 1));
    bench.Follow();
    CHECK(!Number(rate.Get()) && !Part<ui::NumericEntryBox>(rate)->IsEnabled());
    CHECK(!Enter(speed.Get(), 100.0) || bench.assets.edits.Samples().Size() == 1);
    CHECK(Number(first.Get()) == Optional<double>(1.0));

    bench.samples->Release();
    CHECK(!Part<ui::NumericEntryBox>(first)->IsEnabled());
    CHECK(!bench.Value(Row::RateScale, 0) && !bench.samples->HasRow(Row::Animation));
}

TEST(EditorAnimation_BlendSampleCellsReadOnly) {
    BlendCellsBench bench;
    REQUIRE(bench.ready);
    bench.assets.document->SetReadOnly(true);
    for (const Row row : {Row::Horizontal, Row::RateScale}) {
        const SharedPtr<ui::Element> cell = bench.Value(row, 1);
        REQUIRE(cell);
        CHECK(!Enter(cell.Get(), 50.0));
    }

    const SharedPtr<ui::Element> include = bench.Value(Row::IncludeInAnalyzeAll, 1);
    REQUIRE(include);
    CHECK(!Press(Part<ui::CheckBox>(include)) && bench.At(1).includeInAnalyzeAll);
}

// 격자의 오른쪽 메뉴에 표본의 칸이 있다. 값을 고쳐도 메뉴는 열려 있고, 옮기면 닫힌다.
TEST(EditorAnimation_BlendSampleCellsInTheMenu) {
    BlendCellsBench bench;
    REQUIRE(bench.ready && bench.AnalyzeBoth());
    auto args = bench.CommandArgs(&bench.shell.commands);
    args.samples = bench.samples;
    args.rowUi = bench.Ui();
    bench.commands->Release();
    REQUIRE(bench.commands->Start(Move(args)) && bench.OpenMenu(bench.Place(300)));
    ui::Element* const menu = bench.View().Menu()->MenuContent();
    REQUIRE(HasText(menu, "Rate Scale") && HasText(menu, "Speed") && bench.HasRow("Delete"));
    // 축, 배율, 프레임의 차례다.
    REQUIRE(Enter(menu, 2.0, 1));
    CHECK(bench.At(1).rateScale == 2.0f && bench.View().Menu()->IsOpen());
    // 속도는 배율만큼 빨라진다. 배율을 되돌려 잰 값을 400으로 둔다.
    REQUIRE(Enter(menu, 1.0, 1));
    REQUIRE(Enter(menu, 350.0, 0));
    CHECK(bench.At(1).position.x == 350.0f && bench.View().Menu()->IsOpen());

    ui::Button* move = nullptr;
    for (uint32 number = 0; move == nullptr; ++number) {
        ui::Button* const button = Part<ui::Button>(menu, number);
        REQUIRE(button != nullptr);
        move = HasText(button, "Move") ? button : nullptr;
    }

    REQUIRE(Press(move) && bench.screen.Paint());
    CHECK(Near(bench.At(1).position.x, 400.0, 1.0) && !bench.View().Menu()->IsOpen());

    // 빈 곳의 메뉴에는 없다.
    REQUIRE(bench.OpenMenu(bench.Place(550)));
    CHECK(!HasText(bench.View().Menu()->MenuContent(), "Rate Scale"));
    bench.View().Menu()->Close();
}

} // namespace rocks::editor::animation_blend_sample_cells_tests
