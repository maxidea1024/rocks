#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Events/AnimationEventDetails.h"
#include "AnimationCompositionDetailsTestBench.h"
#include "AnimationEventCommandsTestBench.h"

#include <AnimationTestFixtures/AimEventSettings.generated.h>
#include <AnimationTestFixtures/AnimationTestFixtures.module.generated.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// 고른 이벤트의 속성 행이다(Docs/Design/AnimationComposition 13.16.8절). 컴포지션의 속성 화면을
// 거쳐 본다.
namespace animation_event_details_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_event_commands_test_support;
using namespace rocks::editor::inspector_rows_test_support;
using animation_composition_details_test_support::ShowInInspector;
using animation_fixture::AimEventSettings;

constexpr StringView EventRows = AnimationEventDetails::EventCategory;
constexpr StringView TriggerRows = AnimationEventDetails::TriggerCategory;
constexpr StringView LinkRows = AnimationEventDetails::LinkCategory;

// 이벤트는 EventCommandsBench의 것이다: Hit(0), Swing(1), Step(2).
struct EventDetailsBench : EventCommandsBench {
    EventDetailsBench() noexcept
        : cells(screen.allocator), editors(screen.allocator), rows(screen.allocator) {
        auto made =
            SharedPtr<AnimationCompositionItemDetails>::TryMake(screen.allocator, screen.allocator);
        ready = ready && made && RegisterDefaultValueEditors(editors);
        if (ready) {
            details = made.Value();
            ready = details
                        ->Start({.edits = &assets.edits,
                                 .cells = &cells,
                                 .eventEditing = &eventEditing,
                                 .eventCommands = commands->Events()})
                        .IsOk();
        }
    }

    ~EventDetailsBench() noexcept {
        if (rows.view) {
            CHECK(rows.view->SetTargets({}));
        }

        rows.view.Reset();
        if (details) {
            details->Release();
        }

        cells.Clear();
    }

    // 창의 프레임 하나다.
    void Frame() noexcept {
        (void)assets.edits.Revision();
        details->Refresh();
        cells.Refresh();
    }

    // 고르고 프레임 하나를 지난다.
    bool Show(std::initializer_list<ui::TrackItemId> items) noexcept {
        if (!details->SetItems(Span<const ui::TrackItemId>(items.begin(), items.size()))) {
            return false;
        }

        Frame();
        return rows.view
                   ? true
                   : ShowInInspector(rows, assets, screen, editors, details->Layouts(), target);
    }

    bool Has(StringView category, StringView tag) const noexcept {
        return rows.Row(category, tag) != 0;
    }

    SharedPtr<ui::Element> Cell(StringView category, StringView tag) noexcept {
        return rows.Cell(rows.Row(category, tag));
    }

    // 칸의 콤보에서 choice를 고른다.
    bool Choose(StringView category, StringView tag, usize choice) noexcept {
        const SharedPtr<ui::Element> cell = Cell(category, tag);
        ui::TextComboBox* const list = Part<ui::TextComboBox>(cell);
        return list != nullptr && list->IsEnabled() && list->Select(choice);
    }

    // 칸의 글을 바꾸고 확정한다.
    bool SetText(StringView tag, StringView text) noexcept {
        const SharedPtr<ui::Element> cell = Cell(EventRows, tag);
        ui::EditableTextBox* const box = Part<ui::EditableTextBox>(cell);
        return box != nullptr && box->IsEnabled() &&
               box->Editor().PerformAccessibleAction(ui::AccessibleAction::SetText, {.text = text});
    }

    bool ShowsText(StringView tag, StringView text) noexcept {
        const SharedPtr<ui::Element> cell = Cell(EventRows, tag);
        ui::EditableTextBox* const box = Part<ui::EditableTextBox>(cell);
        return box != nullptr && box->Editor().GetText() == text;
    }

    // 이름이 name인 첫 이벤트다. 정렬이 바뀌어도 찾는다.
    const ClipEvent* Named(StringView name) noexcept {
        for (const ClipEvent& event : List()) {
            if (event.name == assets.N(name)) {
                return &event;
            }
        }

        return nullptr;
    }

    // 이벤트를 에셋에서 바로 고친다.
    template <class Fn>
    bool ModifyEvent(usize index, Fn&& fn) noexcept {
        const bool isDone = assets.Modify([&](AnimationComposition& composition) noexcept {
            fn(composition.events[index]);
            return true;
        });
        (void)assets.edits.Revision();
        return isDone;
    }

    AnimationCells cells;
    InspectorValueEditors editors;
    InspectorRows rows;
    ObjectHandle target{};
    SharedPtr<AnimationCompositionItemDetails> details;
};

TEST(EditorAnimation_EventDetailsEditOne) {
    EventDetailsBench bench;
    REQUIRE(bench.ready && bench.Show({bench.Event(0)}) && bench.details->HasItems());
    CHECK(bench.rows.IsNamed(bench.rows.Category(EventRows), "Event: Hit"));
    // 시점 이벤트에는 길이가 없고, 문제가 없으면 까닭도 없다.
    CHECK(bench.Has(EventRows, "Settings") && !bench.Has(EventRows, "Duration") &&
          !bench.Has(EventRows, "Issue"));

    const SharedPtr<ui::Element> time = bench.Cell(EventRows, "Time");
    REQUIRE(time && Number(time.Get()) == Optional<double>(1.5) && Enter(time.Get(), 0.5));
    CHECK(bench.Steps() == bench.steps + 1 && bench.Named("Hit")->time == 0.5f);
    // 음수는 0이다.
    REQUIRE(Enter(time.Get(), -1.0));
    CHECK(bench.Named("Hit")->time == 0.0f && Number(time.Get()) == Optional<double>(0.0));

    // 가중치와 확률은 0부터 1까지다.
    const SharedPtr<ui::Element> weight = bench.Cell(EventRows, "TriggerWeight");
    REQUIRE(weight && Enter(weight.Get(), 0.5));
    CHECK(bench.Named("Hit")->triggerWeightThreshold == 0.5f);
    const SharedPtr<ui::Element> chance = bench.Cell(TriggerRows, "Chance");
    REQUIRE(chance && Enter(chance.Get(), 0.25));
    CHECK(bench.Named("Hit")->triggerChance == 0.25f);
    REQUIRE(Enter(chance.Get(), 4.0));
    CHECK(bench.Named("Hit")->triggerChance == 1.0f);

    const SharedPtr<ui::Element> server = bench.Cell(TriggerRows, "OnDedicatedServer");
    const SharedPtr<ui::Element> follower = bench.Cell(TriggerRows, "OnFollower");
    REQUIRE(server && follower && IsChecked(server.Get()) && !IsChecked(follower.Get()));
    REQUIRE(Press(Part<ui::CheckBox>(server)) && Press(Part<ui::CheckBox>(follower)));
    CHECK(!bench.Named("Hit")->triggerOnDedicatedServer && bench.Named("Hit")->triggerOnFollower);
    CHECK(!IsChecked(server.Get()) && IsChecked(follower.Get()));
}

// 거르는 LOD는 LOD로 거를 때만 고친다.
TEST(EditorAnimation_EventDetailsFilter) {
    EventDetailsBench bench;
    REQUIRE(bench.ready && bench.Show({bench.Event(0)}));
    const SharedPtr<ui::Element> lod = bench.Cell(TriggerRows, "FilterLod");
    ui::NumericEntryBox* const box = Part<ui::NumericEntryBox>(lod);
    REQUIRE(box != nullptr && !box->IsEnabled());
    REQUIRE(bench.Choose(TriggerRows, "FilterType", 1));
    CHECK(bench.Named("Hit")->filterType == ClipEventFilterType::Lod);
    REQUIRE(box->IsEnabled() && Enter(lod.Get(), 2.0));
    CHECK(bench.Named("Hit")->filterLod == 2);
    REQUIRE(bench.Choose(TriggerRows, "FilterType", 0));
    CHECK(!box->IsEnabled() && bench.Named("Hit")->filterLod == 2);
}

TEST(EditorAnimation_EventDetailsLink) {
    EventDetailsBench bench;
    REQUIRE(bench.ready && bench.Show({bench.Event(0)}));
    // Absolute, Relative, Proportional이다.
    REQUIRE(bench.Choose(LinkRows, "LinkMethod", 2));
    CHECK(bench.Named("Hit")->linkMethod == AnimationLinkMethod::Proportional);
    // First Slot, DefaultSlot, UpperBody다.
    REQUIRE(bench.Choose(LinkRows, "LinkSlot", 2));
    CHECK(bench.Named("Hit")->linkSlot == bench.assets.N("UpperBody"));
    REQUIRE(bench.Choose(LinkRows, "LinkSlot", 0));
    CHECK(bench.Named("Hit")->linkSlot.IsNone());
    const SharedPtr<ui::Element> immediate = bench.Cell(LinkRows, "Immediate");
    REQUIRE(Press(Part<ui::CheckBox>(immediate)));
    CHECK(bench.Named("Hit")->immediate && bench.Steps() == bench.steps + 4);

    // 없는 슬롯이면 그 이름을 끝에 보인다. 여러 값이 아니다.
    REQUIRE(bench.ModifyEvent(
        0, [&](ClipEvent& event) noexcept { event.linkSlot = bench.assets.N("Gone"); }));
    bench.Frame();
    const SharedPtr<ui::Element> slot = bench.Cell(LinkRows, "LinkSlot");
    ui::TextComboBox* const list = Part<ui::TextComboBox>(slot);
    REQUIRE(list != nullptr && list->SelectedIndex() == 3 && list->Select(1));
    CHECK(bench.Named("Hit")->linkSlot == bench.assets.N("DefaultSlot"));
}

TEST(EditorAnimation_EventDetailsNames) {
    EventDetailsBench bench;
    REQUIRE(bench.ready && bench.Show({bench.Event(0)}));
    REQUIRE(bench.ShowsText("Name", "Hit") && bench.ShowsText("Type", ""));
    REQUIRE(bench.SetText("Name", "Punch") && bench.SetText("Type", "Sound"));
    REQUIRE(bench.Named("Punch") != nullptr);
    CHECK(bench.Named("Punch")->type == bench.assets.N("Sound"));
    CHECK(bench.Steps() == bench.steps + 2 && bench.notices == 0);
    // 제목이 이름을 따라간다.
    bench.Frame();
    CHECK(bench.rows.IsNamed(bench.rows.Category(EventRows), "Event: Punch"));

    // 종류는 비울 수 있고 이름은 비울 수 없다.
    REQUIRE(bench.SetText("Type", ""));
    CHECK(bench.Named("Punch")->type.IsNone());
    REQUIRE(bench.SetText("Name", ""));
    CHECK(bench.notices == 1 && bench.Named("Punch") != nullptr);
    CHECK(bench.ShowsText("Name", "Punch"));
}

TEST(EditorAnimation_EventDetailsDuration) {
    EventDetailsBench bench;
    REQUIRE(bench.ready && bench.Show({bench.Event(1)}));
    const SharedPtr<ui::Element> duration = bench.Cell(EventRows, "Duration");
    REQUIRE(duration && Number(duration.Get()) == Optional<double>(0.25));
    REQUIRE(Enter(duration.Get(), 0.5));
    CHECK(Near(bench.Named("Swing")->duration, 0.5) && bench.Named("Swing")->time == 1.75f);
    // 구간은 구간으로 남는다.
    REQUIRE(Enter(duration.Get(), 0.0));
    CHECK(bench.Named("Swing")->duration > 0.0f);
    // 하나라도 시점이면 길이는 없다.
    REQUIRE(bench.Show({bench.Event(0), bench.Event(1)}));
    CHECK(!bench.Has(EventRows, "Duration"));
}

// 값이 다르면 비어 보이고, 쓰면 한 단계로 모두에 쓴다.
TEST(EditorAnimation_EventDetailsEditMany) {
    EventDetailsBench bench;
    REQUIRE(bench.ready && bench.Show({bench.Event(2), bench.Event(1)}));
    CHECK(bench.rows.IsNamed(bench.rows.Category(EventRows), "2 Events"));
    const SharedPtr<ui::Element> time = bench.Cell(EventRows, "Time");
    REQUIRE(time && !Number(time.Get()) && Part<ui::NumericEntryBox>(time)->IsEnabled());
    CHECK(
        HasText(bench.Cell(EventRows, "Settings").Get(), "Select one event to edit its settings"));

    const SharedPtr<ui::Element> chance = bench.Cell(TriggerRows, "Chance");
    REQUIRE(chance && Number(chance.Get()) == Optional<double>(1.0) && Enter(chance.Get(), 0.5));
    CHECK(bench.Steps() == bench.steps + 1);
    CHECK(bench.Named("Swing")->triggerChance == 0.5f &&
          bench.Named("Step")->triggerChance == 0.5f);
    CHECK(bench.Named("Hit")->triggerChance == 1.0f);

    // 섞인 칸을 누르면 모두 꺼지고, 다시 누르면 모두 켜진다.
    const SharedPtr<ui::Element> immediate = bench.Cell(LinkRows, "Immediate");
    ui::CheckBox* const check = Part<ui::CheckBox>(immediate);
    REQUIRE(check != nullptr && check->GetState() == ui::CheckState::Indeterminate && Press(check));
    CHECK(check->GetState() == ui::CheckState::Unchecked);
    CHECK(!bench.Named("Swing")->immediate && !bench.Named("Step")->immediate);
    REQUIRE(Press(check));
    CHECK(check->GetState() == ui::CheckState::Checked);
    CHECK(bench.Named("Swing")->immediate && bench.Named("Step")->immediate);

    const SharedPtr<ui::Element> slot = bench.Cell(LinkRows, "LinkSlot");
    ui::TextComboBox* const list = Part<ui::TextComboBox>(slot);
    REQUIRE(list != nullptr && list->SelectedIndex() < 0);
    REQUIRE(list->Select(1));
    CHECK(bench.Named("Swing")->linkSlot == bench.assets.N("DefaultSlot") &&
          bench.Named("Step")->linkSlot == bench.assets.N("DefaultSlot"));

    REQUIRE(bench.ShowsText("Name", "") && bench.SetText("Name", "Foot"));
    CHECK(bench.List()[1].name == bench.assets.N("Foot") &&
          bench.List()[2].name == bench.assets.N("Foot"));
    CHECK(bench.Steps() == bench.steps + 5 && bench.ShowsText("Name", "Foot"));
}

// 되돌리기 화살표는 기본값과 다르거나 섞였을 때만 있다. 시간에는 없다.
TEST(EditorAnimation_EventDetailsReset) {
    EventDetailsBench bench;
    REQUIRE(bench.ready && bench.Show({bench.Event(1), bench.Event(2)}));
    const uint64 slot = bench.rows.Row(LinkRows, "LinkSlot");
    CHECK(!bench.rows.CanReset(bench.rows.Row(EventRows, "Time")));
    CHECK(!bench.rows.CanReset(bench.rows.Row(TriggerRows, "Chance")));
    REQUIRE(bench.rows.CanReset(slot));
    bench.rows.Source().OnResetToDefault(slot);
    CHECK(bench.Named("Swing")->linkSlot.IsNone() && bench.Steps() == bench.steps + 1);
    bench.Frame();
    CHECK(!bench.rows.CanReset(bench.rows.Row(LinkRows, "LinkSlot")));
}

// 설정의 행은 에셋에서의 자리를 가리킨다. 정렬이 바뀌어도 같은 이벤트의 것이다.
TEST(EditorAnimation_EventDetailsSettingsFollowTheEvent) {
    EventDetailsBench bench;
    REQUIRE(bench.ready &&
            generated::AnimationTestFixtures::RegisterModuleTypes(bench.assets.env.modules));
    bool hasSettings = false;
    REQUIRE(bench.ModifyEvent(2, [&](ClipEvent& event) noexcept {
        hasSettings =
            event.settings
                .Emplace<AimEventSettings>(bench.assets.env.types, bench.assets.env.allocator)
                .IsOk();
    }));
    REQUIRE(hasSettings && bench.Show({bench.Event(2)}));
    const auto showsStrength = [&bench]() noexcept {
        const uint64 row = bench.rows.Row(EventRows, "Settings");
        return row != 0 && bench.rows.FindBelow(row, "strength") != 0;
    };
    CHECK(showsStrength());

    const SharedPtr<ui::Element> time = bench.Cell(EventRows, "Time");
    REQUIRE(time && Enter(time.Get(), 0.25));
    CHECK(bench.List()[0].name == bench.assets.N("Step"));
    bench.Frame();
    CHECK(showsStrength());
    REQUIRE(bench.Show({bench.Event(1)}));
    CHECK(bench.Has(EventRows, "Settings") && !showsStrength());
}

// 다른 것을 고른 뒤 늦게 온 확정은 치던 것에 쓴다.
TEST(EditorAnimation_EventDetailsLateCommitKeepsItsEvent) {
    EventDetailsBench bench;
    REQUIRE(bench.ready && bench.Show({bench.Event(0)}));
    const SharedPtr<ui::Element> chance = bench.Cell(TriggerRows, "Chance");
    REQUIRE(chance && bench.Show({bench.Event(1)}) && Enter(chance.Get(), 0.5));
    CHECK(bench.Named("Hit")->triggerChance == 0.5f);
    CHECK(bench.Named("Swing")->triggerChance == 1.0f);

    // 없어진 이벤트의 칸은 아무 일도 하지 않는다.
    REQUIRE(bench.Select(bench.Event(0)) && bench.Lanes().DeleteSelected() && bench.Refresh());
    const usize steps = bench.Steps();
    (void)Enter(chance.Get(), 0.75);
    CHECK(bench.Steps() == steps && bench.List().Size() == 2);
}

TEST(EditorAnimation_EventDetailsReadOnly) {
    EventDetailsBench bench;
    REQUIRE(bench.ready && bench.Show({bench.Event(0)}));
    const SharedPtr<ui::Element> time = bench.Cell(EventRows, "Time");
    const SharedPtr<ui::Element> name = bench.Cell(EventRows, "Name");
    const SharedPtr<ui::Element> server = bench.Cell(TriggerRows, "OnDedicatedServer");
    const SharedPtr<ui::Element> method = bench.Cell(LinkRows, "LinkMethod");
    REQUIRE(time && name && server && method);
    for (const bool isReadOnly : {true, false}) {
        bench.assets.document->SetReadOnly(isReadOnly);
        bench.Frame();
        CHECK(Part<ui::NumericEntryBox>(time)->IsEnabled() == !isReadOnly);
        CHECK(Part<ui::EditableTextBox>(name)->IsEnabled() == !isReadOnly);
        CHECK(Part<ui::CheckBox>(server)->IsEnabled() == !isReadOnly);
        CHECK(Part<ui::TextComboBox>(method)->IsEnabled() == !isReadOnly);
    }

    CHECK(bench.Steps() == bench.steps);
}

// 문제가 있으면 까닭을 맨 위에 보이고, 고치면 사라진다.
TEST(EditorAnimation_EventDetailsShowTheIssue) {
    EventDetailsBench bench;
    REQUIRE(bench.ready &&
            bench.ModifyEvent(0, [](ClipEvent& event) noexcept { event.triggerChance = 2.0f; }));
    REQUIRE(bench.Show({bench.Event(0)}) && bench.Has(EventRows, "Issue"));
    const SharedPtr<ui::Element> issue = bench.rows.WholeRow(bench.rows.Row(EventRows, "Issue"));
    ui::TextLabel* const label = Part<ui::TextLabel>(issue);
    REQUIRE(label != nullptr);
    CHECK(!label->BoundText().IsEmpty());
    const SharedPtr<ui::Element> chance = bench.Cell(TriggerRows, "Chance");
    REQUIRE(chance && Enter(chance.Get(), 0.5));
    bench.Frame();
    CHECK(!bench.Has(EventRows, "Issue"));
}

// 세그먼트와 함께 고르면 둘 다 보인다. 이벤트를 놓으면 그 범주가 사라진다.
TEST(EditorAnimation_EventDetailsWithSegments) {
    constexpr StringView SegmentRows = "Composition Segment";
    EventDetailsBench bench;
    REQUIRE(bench.ready && bench.Show({bench.Event(0), bench.Segment(0, 0)}));
    CHECK(bench.Has(EventRows, "Time") && bench.Has(SegmentRows, "PlayRate"));
    REQUIRE(bench.Show({bench.Segment(0, 0)}));
    CHECK(!bench.Has(EventRows, "Time") && !bench.Has(LinkRows, "Immediate") &&
          bench.Has(SegmentRows, "PlayRate"));
}

} // namespace animation_event_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
