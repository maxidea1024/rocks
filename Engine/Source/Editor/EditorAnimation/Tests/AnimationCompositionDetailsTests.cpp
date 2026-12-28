#include "AnimationCompositionDetailsTestBench.h"

#include <Animation/BoneBlendProfile.h>
#include <Animation/Skeleton.h>
#include <Base/InitializerList.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// 컴포지션의 두 속성 화면이다(Docs/Design/AnimationComposition 13.14.8절).
namespace rocks::editor::animation_composition_details_tests {

using namespace animation_composition_details_test_support;

constexpr StringView SectionRows = "Composition Section";
constexpr StringView SegmentRows = "Composition Segment";

// ---- 에셋 ----

TEST(EditorAnimation_CompositionDetailsOrder) {
    AssetDetailsBench bench;
    REQUIRE(bench.ready);
    const StringView order[] = {"Blend Option", "Animation", "Time Stretch", "Sync"};
    for (uint32 index = 0; index < 4; ++index) {
        CHECK(bench.IsTagged(bench.Source().RootKey(index), order[index]));
    }

    // 프로필은 블렌드 안에 없고 범주의 끝에 있다.
    REQUIRE(bench.BlendRow("blendIn", "time") != 0);
    CHECK(bench.BlendRow("blendIn", "boneProfile") == 0 &&
          bench.BlendRow("blendOut", "boneProfile") == 0);
    CHECK(bench.IsNamed(bench.Row("Blend Option", BlendInTag), "Blend In Profile"));
    CHECK(bench.IsNamed(bench.Row("Blend Option", BlendOutTag), "Blend Out Profile"));
}

// BlendMask는 고를 수 없다. 없는 이름은 보이고 까닭이 붙는다.
TEST(EditorAnimation_CompositionDetailsChooseProfile) {
    AssetDetailsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Change<Skeleton>(
        bench.assets.Asset(SkeletonId), [&](Skeleton& skeleton) noexcept {
            for (const bool isMask : {true, false}) {
                BoneBlendProfile profile(skeleton.blendProfiles.GetAllocator());
                profile.name = bench.assets.N(isMask ? "Mask" : "Slow");
                profile.mode =
                    isMask ? BoneBlendProfileMode::BlendMask : BoneBlendProfileMode::TimeFactor;
                if (!skeleton.blendProfiles.TryPushBack(Move(profile))) {
                    return false;
                }
            }

            return true;
        }));
    bench.Frame();
    ui::TextComboBox* list = bench.List("Blend Option", BlendInTag);
    REQUIRE(list != nullptr && list->SelectedIndex() == 0);
    const usize steps = bench.Steps();
    REQUIRE(list->Select(1));
    CHECK(bench.Steps() == steps + 1);
    CHECK(bench.assets.Reads([&](const AnimationComposition& composition) noexcept {
        return composition.blendIn.boneProfile == bench.assets.N("Slow") &&
               composition.blendOut.boneProfile.IsNone();
    }));

    REQUIRE(bench.assets.Modify([&](AnimationComposition& composition) noexcept {
        composition.blendIn.boneProfile = bench.assets.N("Gone");
        return true;
    }));
    bench.Frame();
    list = bench.List("Blend Option", BlendInTag);
    REQUIRE(list != nullptr && list->SelectedIndex() == 2);
    CHECK(bench.HasWarning(bench.Row("Blend Option", BlendInTag)));
    CHECK(!bench.HasWarning(bench.Row("Blend Option", BlendOutTag)));
    REQUIRE(list->Select(0));
    bench.Frame();
    CHECK(!bench.HasWarning(bench.Row("Blend Option", BlendInTag)));
}

TEST(EditorAnimation_CompositionDetailsSyncSlotNeedsAGroup) {
    AssetDetailsBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.IsRowEnabled(bench.Row("Sync", "syncSlot")));
    REQUIRE(bench.assets.Modify([&](AnimationComposition& composition) noexcept {
        composition.syncGroup = bench.assets.N("Locomotion");
        return true;
    }));
    bench.Frame();
    CHECK(bench.IsRowEnabled(bench.Row("Sync", "syncSlot")));
    ui::TextComboBox* const list = bench.List("Sync", "syncSlot");
    REQUIRE(list != nullptr && list->SelectedIndex() == 0 && list->Select(2));
    CHECK(bench.assets.Reads([&](const AnimationComposition& composition) noexcept {
        return composition.syncSlot == bench.assets.N("UpperBody");
    }));
}

TEST(EditorAnimation_CompositionDetailsShowProblems) {
    AssetDetailsBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.HasWarning(bench.Row("Animation", "rateScale")));
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        composition.blendOut.time = -1.0f;
        composition.blendIn.easing = BlendEasing::Custom;
        return true;
    }));
    bench.Frame();
    CHECK(bench.HasWarning(bench.BlendRow("blendOut", "time")));
    CHECK(!bench.HasWarning(bench.BlendRow("blendIn", "time")));
    CHECK(bench.HasWarning(bench.BlendRow("blendIn", "customCurve")));
}

// ---- 고른 것 ----

TEST(EditorAnimation_CompositionItemDetailsShowOneSegment) {
    ItemDetailsBench bench;
    REQUIRE(bench.ready);
    const ui::TrackItemId items[] = {bench.Segment(0, 1)};
    REQUIRE(bench.Show(items) && bench.details->HasItems());
    // 에셋의 필드는 없다.
    CHECK(bench.Row("Blend Option", "blendIn") == 0 && bench.Row("Animation", "rateScale") == 0);
    CHECK(bench.Row(SectionRows, "Name") == 0 && bench.Row(SegmentRows, "Issue") == 0);
    const SharedPtr<ui::Element> rate = bench.Cell(bench.Row(SegmentRows, "PlayRate"));
    const SharedPtr<ui::Element> loops = bench.Cell(bench.Row(SegmentRows, "LoopCount"));
    REQUIRE(rate && loops && Number(rate.Get()) == Optional<double>(1.0));
    const usize steps = bench.Steps();
    REQUIRE(Enter(rate.Get(), 2.0));
    CHECK(bench.Steps() == steps + 1 && bench.Draft().FindSegmentValue(0, 1)->playRate == 2.0f);
    // 반복은 1보다 작아지지 않는다.
    REQUIRE(Enter(loops.Get(), 3.0));
    CHECK(bench.Draft().FindSegmentValue(0, 1)->loopCount == 3);
    REQUIRE(Enter(loops.Get(), 0.0));
    CHECK(bench.Draft().FindSegmentValue(0, 1)->loopCount == 1);

    // 되돌리기 화살표는 기본값을 쓴다.
    bench.Frame();
    const uint64 row = bench.Row(SegmentRows, "PlayRate");
    REQUIRE(bench.CanReset(row));
    bench.Source().OnResetToDefault(row);
    CHECK(bench.Draft().FindSegmentValue(0, 1)->playRate == 1.0f);
}

// 서로 다른 값은 비어 있어도 고칠 수 있고, 한 단계로 모두에 쓴다.
TEST(EditorAnimation_CompositionItemDetailsEditManySegments) {
    ItemDetailsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[1].segments[0].playRate = 2.0f;
        return true;
    }));
    (void)bench.assets.edits.Revision();
    const ui::TrackItemId items[] = {bench.Segment(0, 0), bench.Segment(1, 0)};
    REQUIRE(bench.Show(items));
    const SharedPtr<ui::Element> rate = bench.Cell(bench.Row(SegmentRows, "PlayRate"));
    REQUIRE(rate && !Number(rate.Get()));
    ui::NumericEntryBox* const box = Part<ui::NumericEntryBox>(rate);
    REQUIRE(box != nullptr && box->IsEnabled());
    const usize steps = bench.Steps();
    REQUIRE(bench.screen.SetRoot(rate) && bench.TypeInto(*box, "0.5"));
    CHECK(bench.Steps() == steps + 1);
    CHECK(bench.Draft().FindSegmentValue(0, 0)->playRate == 0.5f &&
          bench.Draft().FindSegmentValue(1, 0)->playRate == 0.5f);
    CHECK(bench.Draft().FindSegmentValue(0, 1)->playRate == 1.0f);

    // 길이는 같은 값이다. 하나라도 받지 않으면 모두 그대로다.
    const SharedPtr<ui::Element> end = bench.Cell(bench.Row(SegmentRows, "ClipEnd"));
    REQUIRE(end && Number(end.Get()) == Optional<double>(1.0));
    REQUIRE(Enter(end.Get(), 0.0));
    CHECK(bench.Draft().FindSegmentValue(0, 0)->clipEndTime == 1.0f && bench.assets.failures == 1);
    CHECK(Number(end.Get()) == Optional<double>(1.0));
}

TEST(EditorAnimation_CompositionItemDetailsShowSections) {
    ItemDetailsBench bench;
    REQUIRE(bench.ready);
    const ui::TrackItemId first[] = {bench.Section(0)};
    REQUIRE(bench.Show(first));
    // 첫 섹션의 시작은 고치지 않는다.
    SharedPtr<ui::Element> start = bench.Cell(bench.Row(SectionRows, "StartTime"));
    REQUIRE(start && !Part<ui::NumericEntryBox>(start)->IsEnabled());

    const ui::TrackItemId second[] = {bench.Section(1)};
    REQUIRE(bench.Show(second));
    start = bench.Cell(bench.Row(SectionRows, "StartTime"));
    REQUIRE(start && Enter(start.Get(), 1.5));
    CHECK(bench.moved == Optional<uint32>(NumberOfTrackItem(second[0])) && bench.movedTo == 1.5);
    const SharedPtr<ui::Element> name = bench.Cell(bench.Row(SectionRows, "Name"));
    ui::EditableTextBox* const box = Part<ui::EditableTextBox>(name);
    REQUIRE(box != nullptr && box->Editor().GetText() == "Loop");

    // 다음 섹션은 None, Default, Loop다.
    ui::TextComboBox* const next = bench.List(SectionRows, "NextSection");
    REQUIRE(next != nullptr && next->SelectedIndex() == 2 && next->Select(0));
    CHECK(bench.Draft().Sections()[1].nextSection.IsNone());
    ui::TextComboBox* const slot = bench.List(SectionRows, "LinkSlot");
    REQUIRE(slot != nullptr && slot->Select(2));
    CHECK(bench.Draft().Sections()[1].linkSlot == bench.assets.N("UpperBody"));
}

// 가리키는 섹션이 없으면 그 이름을 보인다. 여러 값이 아니다.
TEST(EditorAnimation_CompositionItemDetailsShowMissingNames) {
    ItemDetailsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Modify([&](AnimationComposition& composition) noexcept {
        composition.sections[1].nextSection = bench.assets.N("Gone");
        return true;
    }));
    (void)bench.assets.edits.Revision();
    const ui::TrackItemId items[] = {bench.Section(1)};
    REQUIRE(bench.Show(items));
    // None, Default, Loop 다음이다.
    ui::TextComboBox* const next = bench.List(SectionRows, "NextSection");
    REQUIRE(next != nullptr && next->SelectedIndex() == 3 && next->Select(2));
    CHECK(bench.Draft().Sections()[1].nextSection == bench.assets.N("Loop"));
    bench.Frame();
    ui::TextComboBox* const fixed = bench.List(SectionRows, "NextSection");
    REQUIRE(fixed != nullptr && fixed->SelectedIndex() == 2 && !fixed->Select(3));
}

// 다른 것을 고른 뒤 늦게 온 확정은 치던 것에 쓴다.
TEST(EditorAnimation_CompositionItemDetailsLateCommitKeepsItsItems) {
    ItemDetailsBench bench;
    REQUIRE(bench.ready);
    const ui::TrackItemId first[] = {bench.Segment(0, 0)};
    const ui::TrackItemId second[] = {bench.Segment(0, 1)};
    REQUIRE(bench.Show(first));
    const SharedPtr<ui::Element> rate = bench.Cell(bench.Row(SegmentRows, "PlayRate"));
    REQUIRE(rate && bench.Show(second));
    REQUIRE(Enter(rate.Get(), 2.0));
    CHECK(bench.Draft().FindSegmentValue(0, 0)->playRate == 2.0f);
    CHECK(bench.Draft().FindSegmentValue(0, 1)->playRate == 1.0f);

    // 같은 것을 다시 주면 바뀐 것이 아니다.
    const auto again = bench.details->SetItems(second);
    CHECK(again && !again.Value());
}

// 클립보다 긴 구간이면 까닭과 단추가 있다.
TEST(EditorAnimation_CompositionItemDetailsSyncTheLength) {
    ItemDetailsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments[2].clipEndTime = 3.0f;
        return true;
    }));
    (void)bench.assets.edits.Revision();
    const ui::TrackItemId items[] = {bench.Segment(0, 2)};
    REQUIRE(bench.Show(items));
    CHECK(bench.Row(SegmentRows, "Issue") != 0);
    const SharedPtr<ui::Element> reset = bench.WholeRow(bench.Row(SegmentRows, "SyncLength"));
    REQUIRE(reset && Press(Part<ui::Button>(reset)));
    CHECK(Near(bench.Draft().FindSegmentValue(0, 2)->clipEndTime, 1.0));
    bench.Frame();
    CHECK(bench.Row(SegmentRows, "Issue") == 0 && bench.Row(SegmentRows, "SyncLength") == 0);
}

} // namespace rocks::editor::animation_composition_details_tests
