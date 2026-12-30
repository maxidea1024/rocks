#include "../Private/Editors/ReferenceValueEditor.h"
#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorFieldOptions.h>
#include <Inspector/InspectorValueEditors.h>
#include <Object/PropertyPath.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <WorldTestFixtures/EntityReferenceFixture.generated.h>
#include <WorldTestFixtures/InspectorFixture.generated.h>

// 엔티티 참조 행과 배치가 후보를 주는 Guid 행 시험이다(Docs/Design/RocksStrata 29장 ST6d16):
// 객체 참조와 같은 칸(None, 후보, Use Selected, 찾아가기), 필터와 NoClear, 배열 원소, 풀리지 않는
// 값의 "Not Loaded", 대상마다 다른 값, 읽기 전용. Guid 행은 이름으로 보이고 Guid로 쓴다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_entity_ref_tests_file {

using editor::InspectorClassLayoutCall;
using editor::InspectorClassLayouts;
using editor::InspectorEmptyOption;
using editor::InspectorFieldOptions;
using editor::InspectorLayoutBuilder;
using editor::InspectorObjectChoice;
using editor::InspectorReferenceValue;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using editor::InspectorValueState;
using editor::SelectionMode;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using ui::SelectionCause;
using world_fixture::EntityReferenceProbeComponent;
using world_fixture::InspectorProbeComponent;

namespace {

constexpr StringView LayoutOwner = "EntityRefTests";
constexpr StringView TargetRow = "EntityReferenceProbeComponent/Links/target";
constexpr StringView PartRow = "EntityReferenceProbeComponent/Links/part";
constexpr StringView OthersRow = "EntityReferenceProbeComponent/Links/others";
constexpr StringView FirstOtherRow = "EntityReferenceProbeComponent/Links/others/0";
constexpr StringView ShownRow = "EntityReferenceProbeComponent/Links/shown";
constexpr StringView ChoiceRow = "EntityReferenceProbeComponent/Links/choice";

constexpr Guid EastId{0x1111222233334444ull, 0x5555666677778888ull};
constexpr Guid WestId{0x99990000aaaabbbbull, 0xccccddddeeeeffffull};
constexpr Guid LostId{0x0123456789abcdefull, 0xfedcba9876543210ull};

// 참조 칸 줄의 자식 순서다(콤보, Use Selected, 찾아가기).
constexpr usize ComboChild = 0;
constexpr usize UseChild = 1;
constexpr usize BrowseChild = 2;

// 후보를 늘 읽지 못하는 참조 칸이다. 읽은 횟수를 센다.
struct BrokenReferenceTraits {
    using Choice = InspectorObjectChoice;
    using Key = ObjectHandle;
    static constexpr StringView ListVerb = "list the choices of";

    static Result<void> List(const editor::FieldHandle&, Array<Choice>&) noexcept {
        ++lists;
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    static StringView NameOf(const Choice&) noexcept {
        return {};
    }

    static Key KeyOf(const Choice&) noexcept {
        return {};
    }

    static editor::ReferenceCurrent<Key> Read(const editor::FieldHandle&) noexcept {
        return current;
    }

    static inline usize lists = 0;
    static inline editor::ReferenceCurrent<Key> current;
};

// Actor 셋에 probe 하나씩이다: "Door"와 "Plain"은 엔티티 참조 probe, "Other"는 다른 Component.
struct EntityRefScene {
    explicit EntityRefScene(const InspectorClassLayouts* classLayouts = nullptr) noexcept
        : editors(fixture.allocator), source(fixture.allocator) {
        if (!fixture.Start()) {
            return;
        }

        door = fixture.MakeProbe<EntityReferenceProbeComponent>();
        doorActor = fixture.lastActor;
        plain = fixture.MakeProbe<EntityReferenceProbeComponent>();
        plainActor = fixture.lastActor;
        other = fixture.MakeProbe<InspectorProbeComponent>();
        otherActor = fixture.lastActor;
        auto shaper = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = !door.IsNull() && !plain.IsNull() && !other.IsNull() && shaper &&
                Label(doorActor, "Door") && Label(plainActor, "Plain") &&
                Label(otherActor, "Other") && editor::RegisterDefaultValueEditors(editors);
        if (ready) {
            source.SetValueEditors(&editors, InspectorUiContext{.shaper = shaper.Value()});
            source.SetClassLayouts(classLayouts);
        }
    }

    bool Label(ObjectHandle actor, StringView label) noexcept {
        return fixture.world
            ->With<Actor>(actor, [label](Actor& value) noexcept { return value.SetLabel(label); })
            .IsOk();
    }

    bool Show(Span<const ObjectHandle> targets) noexcept {
        return source.SetTargets(fixture.Targets(targets)).IsOk();
    }

    bool Select(ObjectHandle object) noexcept {
        const ObjectHandle one[] = {object};
        return fixture.document->Selection()
            .Apply({.mode = SelectionMode::Replace, .handles = one})
            .IsOk();
    }

    editor::FieldHandle Row(StringView row) noexcept {
        return source.Handle(source.FindKey(row));
    }

    InspectorReferenceValue Value(StringView row) noexcept {
        auto read = Row(row).ReadReference();
        CHECK(read.IsOk());
        return read ? read.Value() : InspectorReferenceValue{};
    }

    // row의 칸을 만들어 쥐고 참조 줄을 준다. 참조 줄이 아니면 null이다.
    ui::HorizontalStack* Line(StringView row) noexcept {
        auto element =
            source.MakeValueElement(Describe(source, source.FindKey(row)), fixture.allocator);
        CHECK(element.IsOk());
        cell = element ? element.Value() : SharedPtr<ui::Element>{};
        auto* line = ui::ElementCast<ui::HorizontalStack>(cell.Get());
        return line != nullptr && line->ChildCount() > BrowseChild ? line : nullptr;
    }

    Fixture fixture;
    InspectorValueEditors editors;
    InspectorSource source;
    SharedPtr<ui::Element> cell;
    ObjectHandle door{};
    ObjectHandle doorActor{};
    ObjectHandle plain{};
    ObjectHandle plainActor{};
    ObjectHandle other{};
    ObjectHandle otherActor{};
    bool ready = false;
};

ui::SearchableComboBox* PickerOf(ui::HorizontalStack& line) noexcept {
    auto* picker = ui::ElementCast<ui::SearchableComboBox>(line.ChildAt(ComboChild));
    return picker != nullptr && picker->Combo() != nullptr ? picker : nullptr;
}

ui::Button* ButtonOf(ui::HorizontalStack& line, usize child) noexcept {
    return ui::ElementCast<ui::Button>(line.ChildAt(child));
}

int32 OptionOf(const ui::SearchableComboBox& picker, StringView text) noexcept {
    for (usize index = 0; index < picker.OptionCount(); ++index) {
        if (picker.OptionAt(index) == text) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

void PressButton(ui::Button& button) noexcept {
    (void)button.SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
    (void)button.SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
}

bool Offers(const Array<InspectorObjectChoice>& choices, ObjectHandle object) noexcept {
    for (const InspectorObjectChoice& choice : choices) {
        if (choice.object == object) {
            return true;
        }
    }

    return false;
}

String GuidText(const Guid& guid, Allocator& allocator) noexcept {
    String text(allocator);
    StringBuilder<> builder(allocator);
    CHECK(builder.TryAppendFormat("{}", guid));
    CHECK(text.TryAssign(builder.View()));
    return text;
}

// EastId와 WestId를 내고 이름을 붙인다. 모르는 값은 "Lost"다.
InspectorFieldOptions GuidOptions() noexcept {
    InspectorFieldOptions options;
    options.list = Delegate<Result<void>(Array<String>&)>::CreateLambda(
        [](Array<String>& out) noexcept -> Result<void> {
            const Guid ids[] = {EastId, WestId};
            for (const Guid& id : ids) {
                if (auto added = out.TryPushBack(GuidText(id, out.GetAllocator())); !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
    options.label =
        editor::InspectorOptionLabeler::CreateLambda([](StringView value, String& out) noexcept {
            auto id = TryParseGuid(value);
            const bool isEast = id && id.Value() == EastId;
            const bool isWest = id && id.Value() == WestId;
            return out.TryAssign(isEast ? StringView("East")
                                        : (isWest ? StringView("West") : StringView("Lost")));
        });
    options.empty = InspectorEmptyOption::Offered;
    return options;
}

} // namespace

// 후보는 필터를 지킨다: 필터 없는 행은 Actor와 Component 모두, part는 그 Component만이고 "None"이
// 없다. 고르면 "Edit {이름}" 하나로 쓰고 같은 것을 다시 고르면 기록이 없다. "None"은 비운다.
TEST(InspectorEntityRef_CellPicksObjects) {
    EntityRefScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle one[] = {scene.door};
    REQUIRE(scene.Show(one));

    Array<InspectorObjectChoice> choices(scene.fixture.allocator);
    REQUIRE(scene.Row(TargetRow).ObjectChoices(choices).IsOk());
    CHECK(Offers(choices, scene.doorActor) && Offers(choices, scene.plain) &&
          Offers(choices, scene.other));
    REQUIRE(scene.Row(PartRow).ObjectChoices(choices).IsOk());
    CHECK(Offers(choices, scene.door) && Offers(choices, scene.plain));
    CHECK(!Offers(choices, scene.plainActor) && !Offers(choices, scene.other));

    ui::HorizontalStack* line = scene.Line(TargetRow);
    REQUIRE(line != nullptr);
    ui::SearchableComboBox* picker = PickerOf(*line);
    REQUIRE(picker != nullptr);
    CHECK(picker->OptionAt(0) == StringView("None") && picker->Combo()->SelectedIndex() == 0);
    CHECK(OptionOf(*picker, "Not Loaded") == -1);
    CHECK(!ButtonOf(*line, BrowseChild)->IsEnabled());
    const int32 plain = OptionOf(*picker, "Plain");
    REQUIRE(plain > 0);

    const usize records = scene.fixture.History().UndoCount();
    REQUIRE(picker->Combo()->Select(plain, SelectionCause::Pointer).IsOk());
    CHECK(scene.fixture.History().UndoCount() == records + 1);
    CHECK(scene.fixture.History().NextUndoTitle() == StringView("Edit Target"));
    CHECK(scene.Value(TargetRow).object == scene.plainActor);
    auto again = scene.Row(TargetRow).SetReference(scene.plainActor);
    CHECK(again.IsOk() && again.Value().IsSuccess());
    CHECK(scene.fixture.History().UndoCount() == records + 1);

    // 찾아가기는 가리키는 Actor를 고르고, Use Selected는 고른 것을 쓴다.
    line = scene.Line(TargetRow);
    REQUIRE(line != nullptr);
    REQUIRE(ButtonOf(*line, BrowseChild)->IsEnabled());
    PressButton(*ButtonOf(*line, BrowseChild));
    REQUIRE(scene.fixture.document->Selection().Elements().Size() == 1u);
    CHECK(scene.fixture.document->Selection().Elements()[0] == scene.plainActor);
    REQUIRE(scene.Select(scene.other));
    PressButton(*ButtonOf(*line, UseChild));
    CHECK(scene.Value(TargetRow).object == scene.other);

    picker = PickerOf(*line);
    REQUIRE(picker != nullptr);
    REQUIRE(picker->Combo()->Select(0, SelectionCause::Pointer).IsOk());
    CHECK(scene.Value(TargetRow).object.IsNull() && !scene.Value(TargetRow).isMissing);

    line = scene.Line(PartRow);
    REQUIRE(line != nullptr && PickerOf(*line) != nullptr);
    CHECK(OptionOf(*PickerOf(*line), "None") == -1);

    // 고칠 수 없는 행은 고르기가 꺼지고 쓰기를 거부한다.
    line = scene.Line(ShownRow);
    REQUIRE(line != nullptr && PickerOf(*line) != nullptr);
    CHECK(!PickerOf(*line)->IsEnabled());
    CHECK(scene.Row(ShownRow).SetReference(scene.plainActor).Error() ==
          ErrorCode::PermissionDenied);
    CHECK(scene.Row(ChoiceRow).ReadReference().Error() == ErrorCode::Unsupported);
    CHECK(editor::FieldHandle().SetReference(scene.plainActor).Error() == ErrorCode::NotFound);
}

// 가리키던 Actor를 지우면 "Not Loaded"가 맨 뒤에 붙어 골라져 있고, 그것을 골라도 쓰지 않으며
// 찾아가기는 꺼진다. "None"은 비우고 항목이 사라진다. 대상마다 다르면 고름이 없다.
TEST(InspectorEntityRef_MissingAndMixedValues) {
    EntityRefScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle one[] = {scene.door};
    REQUIRE(scene.Show(one));
    auto set = scene.Row(TargetRow).SetReference(scene.otherActor);
    REQUIRE(set.IsOk() && set.Value().IsSuccess());
    ui::HorizontalStack* line = scene.Line(TargetRow);
    REQUIRE(line != nullptr && PickerOf(*line) != nullptr);

    REQUIRE(scene.fixture.world->DestroyActor(scene.otherActor).IsOk());
    REQUIRE(scene.fixture.world->Settle().IsOk());
    scene.source.ReadValues();
    scene.source.SyncCells(nullptr);
    CHECK(scene.Value(TargetRow).isMissing);
    ui::SearchableComboBox* picker = PickerOf(*line);
    const int32 missing = OptionOf(*picker, "Not Loaded");
    REQUIRE(missing > 0 && static_cast<usize>(missing) + 1 == picker->OptionCount());
    CHECK(picker->Combo()->SelectedIndex() == missing);
    CHECK(!ButtonOf(*line, BrowseChild)->IsEnabled());

    const usize records = scene.fixture.History().UndoCount();
    line = scene.Line(TargetRow);
    REQUIRE(line != nullptr && PickerOf(*line) != nullptr);
    picker = PickerOf(*line);
    CHECK(picker->Combo()->SelectedIndex() == missing);
    REQUIRE(picker->Combo()->Select(-1, SelectionCause::Direct).IsOk());
    REQUIRE(picker->Combo()->Select(missing, SelectionCause::Pointer).IsOk());
    CHECK(scene.fixture.History().UndoCount() == records);
    CHECK(scene.Value(TargetRow).isMissing);
    REQUIRE(picker->Combo()->Select(0, SelectionCause::Pointer).IsOk());
    CHECK(!scene.Value(TargetRow).isMissing && scene.Value(TargetRow).object.IsNull());
    scene.source.SyncCells(nullptr);
    CHECK(OptionOf(*picker, "Not Loaded") == -1 && picker->Combo()->SelectedIndex() == 0);

    // 두 대상이 다른 것을 가리킨다. 하나를 고르면 둘 다 그것이다.
    set = scene.Row(TargetRow).SetReference(scene.plainActor);
    REQUIRE(set.IsOk() && set.Value().IsSuccess());
    const ObjectHandle both[] = {scene.door, scene.plain};
    REQUIRE(scene.Show(both));
    CHECK(scene.Value(TargetRow).state == InspectorValueState::Multiple);
    line = scene.Line(TargetRow);
    REQUIRE(line != nullptr && PickerOf(*line) != nullptr);
    CHECK(PickerOf(*line)->Combo()->SelectedIndex() == -1);
    CHECK(!ButtonOf(*line, BrowseChild)->IsEnabled());
    set = scene.Row(TargetRow).SetReference(scene.doorActor);
    REQUIRE(set.IsOk() && set.Value().IsSuccess());
    CHECK(set.Value().outcome.written == 2);
    CHECK(scene.Value(TargetRow).state == InspectorValueState::Single);
    CHECK(scene.Value(TargetRow).object == scene.doorActor);
}

// 배열 원소의 행도 같은 칸이고 그 원소만 쓴다.
TEST(InspectorEntityRef_ArrayElements) {
    EntityRefScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle one[] = {scene.door};
    REQUIRE(scene.Show(one));
    REQUIRE(scene.Row(OthersRow).EditContainer(editor::ContainerOp::Add).IsOk());
    REQUIRE(scene.source.Rebuild().IsOk());
    ui::HorizontalStack* line = scene.Line(FirstOtherRow);
    REQUIRE(line != nullptr && PickerOf(*line) != nullptr);
    const int32 plain = OptionOf(*PickerOf(*line), "Plain");
    REQUIRE(plain > 0);
    REQUIRE(PickerOf(*line)->Combo()->Select(plain, SelectionCause::Pointer).IsOk());
    CHECK(scene.Value(FirstOtherRow).object == scene.plainActor);
    CHECK(scene.Value(TargetRow).object.IsNull());
}

// 배치가 후보를 준 Guid 행은 이름의 콤보다. 0은 None, 후보 밖 값은 맨 앞에 더해 고른다. 고르면
// Guid로 쓴다. 배치가 없으면 보통 Guid 칸이다.
TEST(InspectorEntityRef_GuidOptions) {
    {
        EntityRefScene plain;
        REQUIRE(plain.ready);
        const ObjectHandle one[] = {plain.door};
        REQUIRE(plain.Show(one));
        Array<String> options(plain.fixture.allocator);
        CHECK(plain.Row(ChoiceRow).ValueOptions(options).Error() == ErrorCode::Unsupported);
    }

    SystemAllocator allocator;
    InspectorClassLayouts layouts(allocator);
    REQUIRE(layouts
                .Register(GeneratedType<EntityReferenceProbeComponent>::Id(), LayoutOwner,
                          InspectorClassLayoutCall::CreateLambda(
                              [](InspectorLayoutBuilder& layout) noexcept {
                                  return layout.SetFieldOptions("choice", GuidOptions());
                              }))
                .IsOk());
    EntityRefScene scene(&layouts);
    REQUIRE(scene.ready);
    const ObjectHandle one[] = {scene.door};
    REQUIRE(scene.Show(one));
    const auto combo = [&scene]() noexcept {
        auto element = scene.source.MakeValueElement(
            Describe(scene.source, scene.source.FindKey(ChoiceRow)), scene.fixture.allocator);
        CHECK(element.IsOk());
        scene.cell = element ? element.Value() : SharedPtr<ui::Element>{};
        return ui::ElementCast<ui::SearchableComboBox>(scene.cell.Get());
    };
    const auto read = [&scene]() noexcept {
        FieldValue value(scene.fixture.allocator);
        CHECK(scene.Row(ChoiceRow).Read(value).IsOk());
        return value.guid;
    };

    ui::SearchableComboBox* box = combo();
    REQUIRE(box != nullptr && box->Combo() != nullptr);
    REQUIRE(box->OptionCount() == 3u);
    CHECK(box->OptionAt(0) == StringView("None") && box->OptionAt(1) == StringView("East") &&
          box->OptionAt(2) == StringView("West"));
    CHECK(box->Combo()->SelectedIndex() == 0);
    REQUIRE(box->Combo()->Select(2, SelectionCause::Pointer).IsOk());
    CHECK(read() == WestId);
    CHECK(scene.fixture.History().NextUndoTitle() == StringView("Edit Choice"));
    REQUIRE(box->Combo()->Select(0, SelectionCause::Pointer).IsOk());
    CHECK(read() == Guid{});

    FieldValue lost(scene.fixture.allocator);
    lost.kind = ValueKind::Guid;
    lost.guid = LostId;
    auto set = scene.Row(ChoiceRow).Set(lost);
    REQUIRE(set.IsOk() && set.Value().IsSuccess());
    box = combo();
    REQUIRE(box != nullptr && box->Combo() != nullptr && box->OptionCount() == 4u);
    CHECK(box->OptionAt(1) == StringView("Lost") && box->Combo()->SelectedIndex() == 1);
}

// 후보를 읽지 못하면 값이 바뀔 때까지 다시 읽지 않는다. 행은 갱신마다 값을 맞추므로 같은 경고가
// 되풀이되면 안 된다.
TEST(InspectorEntityRef_FailedListIsNotRepeated) {
    using Traits = BrokenReferenceTraits;
    SystemAllocator allocator;
    editor::ReferenceEdit<Traits> edit(allocator);
    Traits::lists = 0;
    Traits::current = {.same = true, .pickable = true, .isMissing = true};
    bool relisted = false;
    CHECK(edit.CurrentIndex(relisted) == -1 && relisted);
    CHECK(edit.CurrentIndex(relisted) == -1 && !relisted);
    CHECK(Traits::lists == 1);
    Traits::current = {.same = true, .pickable = true, .key = ObjectHandle{1, 3, 1}};
    CHECK(edit.CurrentIndex(relisted) == -1 && relisted);
    CHECK(edit.CurrentIndex(relisted) == -1 && !relisted);
    CHECK(Traits::lists == 2);
}

} // namespace inspector_entity_ref_tests_file

#endif
