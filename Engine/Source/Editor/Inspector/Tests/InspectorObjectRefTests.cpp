#include "InspectorTestFixture.h"

#include "../Private/InspectorBuilder.h"

#include <Base/Compiler.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/TextCollator.h>
#include <Object/ClassRef.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <World/LevelScript.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>

// Inspector 객체 참조 시험이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 4): 후보(World의 Actor·
// Component, 기대 형식·ExcludedTypes, 표시 이름 — Actor label·빈 label은 타입 이름·Component는
// "{Actor}.{타입}", 표시 이름 순, 파괴 대기·WorldSettings 빠짐 — 41장 41.5절 3), 값 칸(검색 콤보
// 선택지·고름·쓰기·NoClear·다시 보이기의 후보 다시 읽기·대상마다 다른 값), Use Selected(선택 순서의
// 처음 맞는 객체)·찾아가기(선택 바꾸기), 지운 객체를 가리키던 값.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::inspector_test_fixture;

namespace inspector_object_ref_tests_file {

using editor::InspectorObjectChoice;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using editor::SelectionMode;
using world_fixture::CommandShapeProbeComponent;
using world_fixture::InspectorProbeComponent;

namespace {

constexpr StringView TargetRow = "CommandShapeProbeComponent/Links/target";
constexpr StringView PartRow = "CommandShapeProbeComponent/Links/part";
constexpr StringView OtherPartRow = "CommandShapeProbeComponent/Links/otherPart";
constexpr StringView KindRow = "CommandShapeProbeComponent/Kinds/kind";

// 참조 칸 줄의 자식 순서다(콤보, Use Selected, 찾아가기).
constexpr usize ComboChild = 0;
constexpr usize UseChild = 1;
constexpr usize BrowseChild = 2;

// 값 칸을 만드는 등록부와 시험 셰이퍼다.
struct CellSetup {
    CellSetup(Fixture& fixture, InspectorSource& source) noexcept : editors(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(editors).IsOk();
        if (made) {
            source.SetValueEditors(&editors, InspectorUiContext{.shaper = made.Value()});
        }
    }

    InspectorValueEditors editors;
    bool ready = false;
};

// 시험 장면이다: Actor 셋(label "Door"·빈 label·"Anchor")에 CommandShapeProbeComponent 하나씩,
// "Anchor" Actor에 InspectorProbeComponent 하나 더.
struct Scene {
    explicit Scene(Fixture& fixture) noexcept {
        door = fixture.MakeProbe<CommandShapeProbeComponent>();
        doorActor = fixture.lastActor;
        plain = fixture.MakeProbe<CommandShapeProbeComponent>();
        plainActor = fixture.lastActor;
        anchor = fixture.MakeProbe<CommandShapeProbeComponent>();
        anchorActor = fixture.lastActor;
        auto extra = fixture.world->AddComponent<InspectorProbeComponent>(anchorActor);
        extraPart = extra ? extra.Value() : ObjectHandle{};
        ready = !door.IsNull() && !plain.IsNull() && !anchor.IsNull() && !extraPart.IsNull() &&
                Label(fixture, doorActor, "Door") && Label(fixture, anchorActor, "Anchor");
    }

    static bool Label(Fixture& fixture, ObjectHandle actor, StringView label) noexcept {
        return fixture.world
            ->With<Actor>(actor, [label](Actor& value) noexcept { return value.SetLabel(label); })
            .IsOk();
    }

    ObjectHandle door;
    ObjectHandle doorActor;
    ObjectHandle plain;
    ObjectHandle plainActor;
    ObjectHandle anchor;
    ObjectHandle anchorActor;
    ObjectHandle extraPart;
    bool ready = false;
};

// object 형의 표시 이름이다(후보 이름 기대 값).
String TypeName(Fixture& fixture, ObjectHandle object) noexcept {
    String name(fixture.allocator);
    auto lease = fixture.world->Objects().AcquireType(fixture.world->Access(), object);
    CHECK(lease.IsOk());
    if (lease) {
        CHECK(TypeDisplayNameSource(lease.Value().Schema(), name).IsOk());
    }

    return name;
}

// choices에서 object의 표시 이름이다(없으면 빈 view).
StringView NameOf(const Array<InspectorObjectChoice>& choices, ObjectHandle object) noexcept {
    for (const InspectorObjectChoice& choice : choices) {
        if (choice.object == object) {
            return choice.displayName.View();
        }
    }

    return {};
}

bool Sorted(const Array<InspectorObjectChoice>& choices) noexcept {
    for (usize index = 1; index < choices.Size(); ++index) {
        if (TextCollator::Root().Compare(choices[index - 1].displayName.View(),
                                         choices[index].displayName.View(),
                                         TextCompareLevel::Identical) > 0) {
            return false;
        }
    }

    return true;
}

ObjectHandle ReadReference(InspectorSource& source, StringView row, Allocator& allocator) noexcept {
    FieldValue value(allocator);
    CHECK(source.Handle(source.FindKey(row)).Read(value).IsOk());
    return value.reference;
}

// row 값 칸(참조 줄)이다. 칸 Element를 holder에 쥐고 줄을 돌려준다(아니면 null).
ui::HorizontalStack* MakeLine(Fixture& fixture, InspectorSource& source, StringView row,
                              SharedPtr<ui::Element>& holder) noexcept {
    auto element =
        source.MakeValueElement(Describe(source, source.FindKey(row)), fixture.allocator);
    CHECK(element.IsOk());
    holder = element ? element.Value() : SharedPtr<ui::Element>{};
    auto* line = ui::ElementCast<ui::HorizontalStack>(holder.Get());
    return line != nullptr && line->ChildCount() > BrowseChild ? line : nullptr;
}

ui::SearchableComboBox* PickerOf(ui::HorizontalStack& line) noexcept {
    return ui::ElementCast<ui::SearchableComboBox>(line.ChildAt(ComboChild));
}

ui::Button* ButtonOf(ui::HorizontalStack& line, usize child) noexcept {
    return ui::ElementCast<ui::Button>(line.ChildAt(child));
}

// picker 선택지에서 text의 번호다(없으면 −1).
int32 OptionIndex(const ui::SearchableComboBox& picker, StringView text) noexcept {
    for (usize index = 0; index < picker.OptionCount(); ++index) {
        if (picker.OptionAt(index) == text) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

void Press(ui::Button& button) noexcept {
    (void)button.SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
    (void)button.SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
}

bool Select(Fixture& fixture, Span<const ObjectHandle> objects) noexcept {
    return fixture.document->Selection()
        .Apply({.mode = SelectionMode::Replace, .handles = objects})
        .IsOk();
}

} // namespace

// 후보: Actor 참조는 Actor만(label, 빈 label은 타입 이름), Component 참조는 Component만
// ("{Actor}.{타입}"), ExcludedTypes는 그 형을 뺀다. 표시 이름 순이고 파괴 대기 Actor와 그
// Component는 빠진다. 참조 행이 아니면 Unsupported, 빈 handle은 NotFound다.
TEST(InspectorObjectRef_Choices) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Scene scene(fixture);
    REQUIRE(scene.ready);
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {scene.door};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const String actorName = TypeName(fixture, scene.plainActor);
    const String probeName = TypeName(fixture, scene.door);
    const String extraName = TypeName(fixture, scene.extraPart);
    Array<InspectorObjectChoice> choices(fixture.allocator);
    REQUIRE(source.Handle(source.FindKey(TargetRow)).ObjectChoices(choices).IsOk());
    CHECK(NameOf(choices, scene.doorActor) == StringView("Door"));
    CHECK(NameOf(choices, scene.anchorActor) == StringView("Anchor"));
    CHECK(NameOf(choices, scene.plainActor) == actorName.View());
    CHECK(NameOf(choices, scene.door).IsEmpty() && NameOf(choices, scene.extraPart).IsEmpty());
    CHECK(Sorted(choices));

    REQUIRE(source.Handle(source.FindKey(PartRow)).ObjectChoices(choices).IsOk());
    StringBuilder<> doorPart(fixture.allocator);
    REQUIRE(doorPart.TryAppendFormat("Door.{}", probeName.View()));
    StringBuilder<> anchorExtra(fixture.allocator);
    REQUIRE(anchorExtra.TryAppendFormat("Anchor.{}", extraName.View()));
    CHECK(NameOf(choices, scene.door) == doorPart.View());
    CHECK(NameOf(choices, scene.extraPart) == anchorExtra.View());
    CHECK(NameOf(choices, scene.doorActor).IsEmpty());
    CHECK(Sorted(choices));

    REQUIRE(source.Handle(source.FindKey(OtherPartRow)).ObjectChoices(choices).IsOk());
    CHECK(NameOf(choices, scene.extraPart) == anchorExtra.View());
    CHECK(NameOf(choices, scene.door).IsEmpty() && NameOf(choices, scene.anchor).IsEmpty());

    // 파괴 대기 Actor와 그 Component는 후보가 아니다.
    REQUIRE(fixture.world->DestroyActor(scene.plainActor).IsOk());
    REQUIRE(source.Handle(source.FindKey(TargetRow)).ObjectChoices(choices).IsOk());
    CHECK(NameOf(choices, scene.plainActor).IsEmpty() &&
          !NameOf(choices, scene.doorActor).IsEmpty());
    REQUIRE(source.Handle(source.FindKey(PartRow)).ObjectChoices(choices).IsOk());
    CHECK(NameOf(choices, scene.plain).IsEmpty());

    CHECK(source.Handle(source.FindKey(KindRow)).ObjectChoices(choices).Error() ==
          ErrorCode::Unsupported);
    CHECK(editor::FieldHandle().ObjectChoices(choices).Error() == ErrorCode::NotFound);
}

// 후보: Level의 WorldSettings와 그 Component는 Actor·Component 참조 후보 어디에도 없다
// (Docs/Design/RocksStrata 41장 41.5절 3 — UE IsActorDisplayable).
TEST(InspectorObjectRef_ChoicesSkipWorldSettings) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Scene scene(fixture);
    REQUIRE(scene.ready);
    const ObjectHandle settings = fixture.world->WorldSettingsActor();
    REQUIRE(!settings.IsNull());
    // 편집 명령은 WorldSettings에 Component를 붙이지 않으므로 World API로 붙인다(빈 단언 막기).
    auto settingsPart = fixture.world->AddComponent<SceneComponent>(settings);
    REQUIRE(settingsPart);

    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {scene.door};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    Array<InspectorObjectChoice> choices(fixture.allocator);
    REQUIRE(source.Handle(source.FindKey(TargetRow)).ObjectChoices(choices).IsOk());
    CHECK(NameOf(choices, settings).IsEmpty() && !NameOf(choices, scene.doorActor).IsEmpty());
    REQUIRE(source.Handle(source.FindKey(PartRow)).ObjectChoices(choices).IsOk());
    CHECK(!NameOf(choices, scene.door).IsEmpty());
    CHECK(NameOf(choices, settingsPart.Value()).IsEmpty() && NameOf(choices, settings).IsEmpty());
}

// 후보: 레벨 스크립트와 그 Component도 없다(Docs/Design/LevelScript 11.10절).
TEST(InspectorObjectRef_ChoicesSkipLevelScript) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Scene scene(fixture);
    REQUIRE(scene.ready);
    auto script = fixture.world->SetLevelScript(fixture.world->PersistentLevel(),
                                                ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(script);
    auto part = fixture.world->AddComponent<SceneComponent>(script.Value());
    REQUIRE(part);

    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {scene.door};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    Array<InspectorObjectChoice> choices(fixture.allocator);
    REQUIRE(source.Handle(source.FindKey(TargetRow)).ObjectChoices(choices).IsOk());
    CHECK(NameOf(choices, script.Value()).IsEmpty() && !NameOf(choices, scene.doorActor).IsEmpty());
    REQUIRE(source.Handle(source.FindKey(PartRow)).ObjectChoices(choices).IsOk());
    CHECK(NameOf(choices, part.Value()).IsEmpty() && !NameOf(choices, scene.door).IsEmpty());

    // Use Selected도 레벨 스크립트와 그 Component를 건너뛰고 다음 것을 고른다.
    const auto select = [&](Span<const ObjectHandle> objects) noexcept {
        editor::CommandHeader header;
        header.document = fixture.document->Id();
        return fixture.commands.Select(header, {SelectionMode::Replace, objects}).IsSuccess();
    };
    const auto target = source.Handle(source.FindKey(TargetRow));
    const ObjectHandle scriptFirst[] = {script.Value(), part.Value(), scene.doorActor};
    REQUIRE(select(scriptFirst));
    auto picked = target.SelectedObject();
    CHECK(picked && picked.Value() == scene.doorActor);
    const ObjectHandle onlyScript[] = {script.Value(), part.Value()};
    REQUIRE(select(onlyScript));
    CHECK(target.SelectedObject().Error() == ErrorCode::NotFound);
}

// 값 칸: "None" + 후보이고 고름은 지금 값이다. 코드 고름은 쓰지 않고 사용자 고름은 "Edit {Name}"
// 쓰기 하나다. NoClear 행은 "None"이 없다. 칸을 만든 뒤 생긴 객체를 가리키면 다시 보이기가 후보를
// 다시 읽는다. 대상마다 값이 다르면 고름이 없고 찾아가기가 꺼진다.
TEST(InspectorObjectRef_ValueCell) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Scene scene(fixture);
    REQUIRE(scene.ready);
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {scene.door};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CellSetup setup(fixture, source);
    REQUIRE(setup.ready);

    SharedPtr<ui::Element> cell;
    ui::HorizontalStack* line = MakeLine(fixture, source, TargetRow, cell);
    REQUIRE(line != nullptr);
    ui::SearchableComboBox* picker = PickerOf(*line);
    REQUIRE(picker != nullptr && picker->Combo() != nullptr);
    CHECK(picker->OptionAt(0) == StringView("None") && picker->Combo()->SelectedIndex() == 0);
    const int32 door = OptionIndex(*picker, "Door");
    REQUIRE(door > 0);
    REQUIRE(ButtonOf(*line, BrowseChild) != nullptr);
    CHECK(!ButtonOf(*line, BrowseChild)->IsEnabled());

    const usize before = fixture.History().UndoCount();
    REQUIRE(picker->Combo()->Select(door, ui::SelectionCause::Direct).IsOk());
    CHECK(fixture.History().UndoCount() == before);
    CHECK(ReadReference(source, TargetRow, fixture.allocator).IsNull());
    REQUIRE(picker->Combo()->Select(0, ui::SelectionCause::Direct).IsOk());
    REQUIRE(picker->Combo()->Select(door, ui::SelectionCause::Pointer).IsOk());
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Target"));
    CHECK(ReadReference(source, TargetRow, fixture.allocator) == scene.doorActor);

    line = MakeLine(fixture, source, TargetRow, cell);
    REQUIRE(line != nullptr);
    picker = PickerOf(*line);
    REQUIRE(picker != nullptr);
    CHECK(picker->Combo()->SelectedIndex() == door);
    CHECK(ButtonOf(*line, BrowseChild)->IsEnabled());

    // 칸을 만든 뒤 생긴 Actor를 가리키면 다시 보이기가 후보를 다시 읽어 고른다.
    REQUIRE(!fixture.MakeProbe<CommandShapeProbeComponent>().IsNull());
    const ObjectHandle late = fixture.lastActor;
    REQUIRE(Scene::Label(fixture, late, "Zed"));
    FieldValue value(fixture.allocator);
    value.kind = ValueKind::ObjectReference;
    value.reference = late;
    auto written = source.Handle(source.FindKey(TargetRow)).Set(value);
    REQUIRE(written.IsOk() && written.Value().IsSuccess());
    source.SyncCells(nullptr);
    const int32 zed = OptionIndex(*picker, "Zed");
    CHECK(zed > 0 && picker->Combo()->SelectedIndex() == zed);

    // NoClear: "None"이 없고 빈 값은 고름 없음이다.
    line = MakeLine(fixture, source, PartRow, cell);
    REQUIRE(line != nullptr);
    picker = PickerOf(*line);
    REQUIRE(picker != nullptr);
    CHECK(OptionIndex(*picker, "None") == -1 && picker->Combo()->SelectedIndex() == -1);

    // 대상마다 값이 다르면 고름이 없고 찾아가기가 꺼진다.
    const ObjectHandle both[] = {scene.door, scene.plain};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    line = MakeLine(fixture, source, TargetRow, cell);
    REQUIRE(line != nullptr);
    CHECK(PickerOf(*line)->Combo()->SelectedIndex() == -1);
    CHECK(!ButtonOf(*line, BrowseChild)->IsEnabled());
}

// 약한 참조가 가리키던 객체를 지우면 "None"이고, 실행 취소로 돌아오면 다시 그 객체다.
TEST(InspectorObjectRef_ShowsNoneForADeletedObject) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Scene scene(fixture);
    REQUIRE(scene.ready);
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {scene.door};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CellSetup setup(fixture, source);
    REQUIRE(setup.ready);
    const editor::FieldHandle part = source.Handle(source.FindKey(OtherPartRow));
    auto written = part.SetReference(scene.extraPart);
    REQUIRE(written.IsOk() && written.Value().IsSuccess());

    SharedPtr<ui::Element> cell;
    ui::HorizontalStack* line = MakeLine(fixture, source, OtherPartRow, cell);
    REQUIRE(line != nullptr);
    ui::SearchableComboBox* picker = PickerOf(*line);
    REQUIRE(picker != nullptr && picker->Combo() != nullptr);
    const int32 shown = picker->Combo()->SelectedIndex();
    CHECK(shown > 0);

    editor::WorldCommands structure(fixture.allocator, fixture.documents);
    editor::CommandHeader header;
    header.document = fixture.document->Id();
    const ObjectHandle gone[] = {scene.anchorActor};
    REQUIRE(structure.DestroyObjects(header, gone).IsSuccess());
    // 필드에는 handle이 남아 있다.
    CHECK(ReadReference(source, OtherPartRow, fixture.allocator) == scene.extraPart);
    auto read = part.ReadReference();
    REQUIRE(read.IsOk());
    CHECK(read.Value().object.IsNull() && !read.Value().isMissing);
    source.SyncCells(nullptr);
    CHECK(picker->Combo()->SelectedIndex() == OptionIndex(*picker, "None"));
    CHECK(part.SelectReferenced().Error() == ErrorCode::NotFound);

    REQUIRE(fixture.History().Undo().IsOk());
    read = part.ReadReference();
    REQUIRE(read.IsOk());
    CHECK(read.Value().object == scene.extraPart);
    source.SyncCells(nullptr);
    CHECK(picker->Combo()->SelectedIndex() == shown);
}

// Use Selected는 선택 순서에서 처음 맞는 객체를 쓰고(맞는 것이 없으면 쓰지 않는다), 찾아가기는
// 가리키는 객체 하나로 선택을 바꾼다(null·다른 값은 NotFound).
TEST(InspectorObjectRef_UseSelectedAndBrowse) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Scene scene(fixture);
    REQUIRE(scene.ready);
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {scene.door};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CellSetup setup(fixture, source);
    REQUIRE(setup.ready);

    const editor::FieldHandle target = source.Handle(source.FindKey(TargetRow));
    const editor::FieldHandle part = source.Handle(source.FindKey(PartRow));
    CHECK(target.SelectedObject().Error() == ErrorCode::NotFound);
    CHECK(target.SelectReferenced().Error() == ErrorCode::NotFound);

    // 선택 [Anchor의 Component, Door Actor]: Actor 참조는 Door, Component 참조는 Anchor의 것.
    const ObjectHandle picked[] = {scene.anchor, scene.doorActor};
    REQUIRE(Select(fixture, picked));
    auto actor = target.SelectedObject();
    REQUIRE(actor.IsOk());
    CHECK(actor.Value() == scene.doorActor);
    auto component = part.SelectedObject();
    REQUIRE(component.IsOk());
    CHECK(component.Value() == scene.anchor);

    SharedPtr<ui::Element> cell;
    ui::HorizontalStack* line = MakeLine(fixture, source, TargetRow, cell);
    REQUIRE(line != nullptr && ButtonOf(*line, UseChild) != nullptr);
    Press(*ButtonOf(*line, UseChild));
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Target"));
    CHECK(ReadReference(source, TargetRow, fixture.allocator) == scene.doorActor);

    // 맞는 선택이 없으면 쓰지 않는다.
    const ObjectHandle parts[] = {scene.anchor};
    REQUIRE(Select(fixture, parts));
    const usize before = fixture.History().UndoCount();
    Press(*ButtonOf(*line, UseChild));
    CHECK(fixture.History().UndoCount() == before);
    CHECK(ReadReference(source, TargetRow, fixture.allocator) == scene.doorActor);

    // 찾아가기: 가리키는 Door Actor 하나로 선택을 바꾼다.
    auto selected = target.SelectReferenced();
    REQUIRE(selected.IsOk());
    CHECK(selected.Value().IsSuccess());
    const Span<const ObjectHandle> now = fixture.document->Selection().Elements();
    REQUIRE(now.Size() == 1u);
    CHECK(now[0] == scene.doorActor);

    // 단추로도 같다(선택을 먼저 다른 것으로 둔다).
    REQUIRE(Select(fixture, parts));
    line = MakeLine(fixture, source, TargetRow, cell);
    REQUIRE(line != nullptr);
    Press(*ButtonOf(*line, BrowseChild));
    REQUIRE(fixture.document->Selection().Elements().Size() == 1u);
    CHECK(fixture.document->Selection().Elements()[0] == scene.doorActor);

    // 대상마다 값이 다르면 NotFound다.
    const ObjectHandle both[] = {scene.door, scene.plain};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    CHECK(source.Handle(source.FindKey(TargetRow)).SelectReferenced().Error() ==
          ErrorCode::NotFound);
    CHECK(source.Handle(source.FindKey(KindRow)).SelectedObject().Error() ==
          ErrorCode::Unsupported);
}

} // namespace inspector_object_ref_tests_file

#endif
