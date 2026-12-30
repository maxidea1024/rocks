#include "InspectorTestFixture.h"
#include "../Private/Editors/ValueEditorSupport.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/CodeTextId.h>
#include <Localization/MetadataTextId.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>

// Inspector 형 고르기 후보와 ClassRef 칸 시험이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 3):
// 클래스 후보(Base 파생, Abstract는 AllowAbstract일 때만, HiddenInPicker·Deprecated 빠짐, 표시 이름
// 순), InstancedStruct 후보의 ExcludedTypes, 행 종류 오류, 클래스 콤보(None·NoClear, 고름·고르기의
// 쓰기·제목, 대상마다 다르면 고름 없음).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::inspector_test_fixture;

namespace inspector_class_tests_file {

using editor::InspectorSource;
using editor::InspectorTypeChoice;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using world_fixture::CommandShapeBase;
using world_fixture::CommandShapeKind;
using world_fixture::CommandShapeKindPlain;
using world_fixture::CommandShapeProbeComponent;

namespace {

constexpr StringView KindRow = "CommandShapeProbeComponent/Kinds/kind";
constexpr StringView AnyKindRow = "CommandShapeProbeComponent/Kinds/anyKind";
constexpr StringView BaseOnlyRow = "CommandShapeProbeComponent/Kinds/baseOnly";
constexpr StringView PayloadRow = "CommandShapeProbeComponent/Shapes/payload";
constexpr StringView KindName = "Command Shape Kind";
constexpr StringView PlainName = "Command Shape Kind Plain";

// 값 칸을 만드는 등록부와 시험 셰이퍼다.
struct ComboSetup {
    ComboSetup(Fixture& fixture, InspectorSource& source) noexcept : editors(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(editors).IsOk();
        if (made) {
            source.SetValueEditors(&editors, InspectorUiContext{.shaper = made.Value()});
        }
    }

    InspectorValueEditors editors;
    bool ready = false;
};

// row 값 칸(클래스 콤보)이다. 칸 Element를 holder에 쥐고 콤보를 돌려준다(아니면 null).
ui::TextComboBox* MakeCombo(Fixture& fixture, InspectorSource& source, StringView row,
                            SharedPtr<ui::Element>& holder) noexcept {
    auto element =
        source.MakeValueElement(Describe(source, source.FindKey(row)), fixture.allocator);
    CHECK(element.IsOk());
    holder = element ? element.Value() : SharedPtr<ui::Element>{};
    return ui::ElementCast<ui::TextComboBox>(holder.Get());
}

// RestrictFieldClass 시험 배치다(29장 ST6d 세부 2): kindList 원소를 관계없는 클래스(프로브 형)로,
// anyKind 행 후보를 Plain으로, 뒤 배치는 뿌리 Kind로 좁힌다. 빈 기반·빈 이름 거부는 기록해 둔다
// (시험이 시작할 때 거짓으로 되돌린다).
constexpr StringView RestrictListOwner = "RestrictListTest";
constexpr StringView RestrictOwner = "RestrictTest";
constexpr StringView RestrictLaterOwner = "RestrictLaterTest";
constexpr StringView AnyKindField = "anyKind";
constexpr StringView KindListField = "kindList";
constexpr StringView KindListRow = "CommandShapeProbeComponent/Kinds/kindList";
// 원소 후보를 읽지 못했을 때의 표지다(후보 수와 겹치지 않는다).
constexpr usize RestrictChoicesFailed = NumericLimits<usize>::Max();
bool restrictRejectsEmpty = false;

Result<void> LayoutRestrictListAway(editor::InspectorLayoutBuilder& layout) noexcept {
    return layout.RestrictFieldClass(KindListField,
                                     GeneratedType<CommandShapeProbeComponent>::Id());
}

Result<void> LayoutRestrictToPlain(editor::InspectorLayoutBuilder& layout) noexcept {
    return layout.RestrictFieldClass(AnyKindField, GeneratedType<CommandShapeKindPlain>::Id());
}

Result<void> LayoutRestrictToKind(editor::InspectorLayoutBuilder& layout) noexcept {
    auto emptyBase = layout.RestrictFieldClass(AnyKindField, TypeId{});
    auto emptyName = layout.RestrictFieldClass({}, GeneratedType<CommandShapeKind>::Id());
    restrictRejectsEmpty = !emptyBase && emptyBase.Error() == ErrorCode::InvalidArgument &&
                           !emptyName && emptyName.Error() == ErrorCode::InvalidArgument;
    return layout.RestrictFieldClass(AnyKindField, GeneratedType<CommandShapeKind>::Id());
}

TypeId ReadClass(InspectorSource& source, StringView row, Allocator& allocator) noexcept {
    FieldValue value(allocator);
    CHECK(source.Handle(source.FindKey(row)).Read(value).IsOk());
    return value.guid;
}

} // namespace

// 클래스 후보 이름은 타입 표시 이름 Text이고 콤보 선택지 문구는
// InspectorTypeComboText다(Docs/Design/ Localization 6.2절 LZ5a3b2): 번역 문맥이면 번역 글자,
// None이 있으면 0번은 "None"이고 후보는 한 칸 밀린다, 범위 밖은 무효 Text다.
TEST(InspectorClassRef_ChoiceTextsAreTypeTexts) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const TypeId kind = GeneratedType<CommandShapeKind>::Id();
    const TypeId plain = GeneratedType<CommandShapeKindPlain>::Id();
    Array<InspectorTypeChoice> choices(fixture.allocator);
    REQUIRE(source.Handle(source.FindKey(AnyKindRow)).ClassChoices(choices).IsOk());
    REQUIRE(choices.Size() == 2u);
    REQUIRE(choices[0].type == kind && choices[1].type == plain);

    const CatalogEntry entries[] = {
        {MetadataTextId(kind, Guid{}, MetadataTextKind::TypeDisplayName),
         CodeTextSourceRevision(KindName), "Befehlsform"},
        {MetadataTextId(plain, Guid{}, MetadataTextKind::TypeDisplayName),
         CodeTextSourceRevision(PlainName), "Schlichte Form"}};
    const TextContextSnapshot german = GermanTextContext(Span<const CatalogEntry>(entries));
    CHECK(ShownText(choices[0].displayName, german, fixture.allocator).View() ==
          StringView("Befehlsform"));
    CHECK(ShownText(choices[1].displayName, german, fixture.allocator).View() ==
          StringView("Schlichte Form"));

    const Span<const InspectorTypeChoice> view = choices.View();
    CHECK(ShownText(editor::InspectorTypeComboText(view, 0, true), german, fixture.allocator)
              .View() == StringView("None"));
    CHECK(ShownText(editor::InspectorTypeComboText(view, 1, true), german, fixture.allocator)
              .View() == StringView("Befehlsform"));
    CHECK(ShownText(editor::InspectorTypeComboText(view, 2, true), german, fixture.allocator)
              .View() == StringView("Schlichte Form"));
    CHECK(ShownText(editor::InspectorTypeComboText(view, 0, false), german, fixture.allocator)
              .View() == StringView("Befehlsform"));
    CHECK(!editor::InspectorTypeComboText(view, 3, true).IsValid());
    CHECK(!editor::InspectorTypeComboText(view, 2, false).IsValid());
}

// 클래스 후보: 보통 행은 Base 파생 가운데 Abstract·HiddenInPicker·Deprecated를 빼고, AllowAbstract
// 행은 Abstract 기반도 받는다(표시 이름 순). InstancedStruct 후보는 ExcludedTypes를 뺀다. 종류가
// 맞지 않는 행은 Unsupported다.
TEST(InspectorClassRef_Choices) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const TypeId kind = GeneratedType<CommandShapeKind>::Id();
    const TypeId plain = GeneratedType<CommandShapeKindPlain>::Id();
    Array<InspectorTypeChoice> choices(fixture.allocator);
    REQUIRE(source.Handle(source.FindKey(KindRow)).ClassChoices(choices).IsOk());
    REQUIRE(choices.Size() == 1u);
    CHECK(choices[0].type == plain && choices[0].displayName.SourcePattern() == PlainName);

    REQUIRE(source.Handle(source.FindKey(AnyKindRow)).ClassChoices(choices).IsOk());
    REQUIRE(choices.Size() == 2u);
    CHECK(choices[0].type == kind && choices[0].displayName.SourcePattern() == KindName);
    CHECK(choices[1].type == plain);

    REQUIRE(source.Handle(source.FindKey(BaseOnlyRow)).StructChoices(choices).IsOk());
    REQUIRE(choices.Size() == 1u);
    CHECK(choices[0].type == GeneratedType<CommandShapeBase>::Id());

    CHECK(source.Handle(source.FindKey(PayloadRow)).ClassChoices(choices).Error() ==
          ErrorCode::Unsupported);
    CHECK(source.Handle(source.FindKey(KindRow)).StructChoices(choices).Error() ==
          ErrorCode::Unsupported);
    CHECK(editor::FieldHandle().ClassChoices(choices).Error() == ErrorCode::NotFound);
}

// 배치 RestrictFieldClass(29장 ST6d 세부 2 — UE MetaClass 인스턴스 메타데이터): 좁힌 필드의 원소
// 행까지 기반 파생만이고 다른 최상위 필드는 그대로다. 같은 필드를 뒤 배치가 다시 좁히면 마지막
// 기록이 이긴다. 빈 기반·빈 이름은 InvalidArgument다. 배치를 지우면 좁힘이 없다.
TEST(InspectorLayout_RestrictFieldClass) {
    restrictRejectsEmpty = false;
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!probe.IsNull());
    REQUIRE(fixture.world->With<CommandShapeProbeComponent>(
        probe, [](CommandShapeProbeComponent& value) noexcept {
            return value.kindList.TryPushBack(ClassRef<CommandShapeKind>());
        }));
    InspectorSource source(fixture.allocator);
    editor::InspectorClassLayouts layouts(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {probe};
    const TypeId kind = GeneratedType<CommandShapeKind>::Id();
    const TypeId plain = GeneratedType<CommandShapeKindPlain>::Id();
    Array<InspectorTypeChoice> choices(fixture.allocator);
    const auto elementChoices = [&]() noexcept {
        const uint64 element = source.ChildKey(source.FindKey(KindListRow), 0);
        return source.Handle(element).ClassChoices(choices).IsOk() ? choices.Size()
                                                                   : RestrictChoicesFailed;
    };

    // 배치가 없으면 원소 행 후보는 Plain 하나, anyKind는 Kind·Plain이다.
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(elementChoices() == 1u);
    REQUIRE(source.Handle(source.FindKey(AnyKindRow)).ClassChoices(choices).IsOk());
    CHECK(choices.Size() == 2u);

    // kindList를 관계없는 클래스로 좁히면 원소 행 후보가 없고 다른 필드(anyKind)는 그대로다.
    const TypeId probeType = GeneratedType<CommandShapeProbeComponent>::Id();
    REQUIRE(layouts.Register(probeType, RestrictListOwner, &LayoutRestrictListAway).IsOk());
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(elementChoices() == 0u);
    REQUIRE(source.Handle(source.FindKey(AnyKindRow)).ClassChoices(choices).IsOk());
    CHECK(choices.Size() == 2u);

    // anyKind를 Plain으로 좁힌다.
    REQUIRE(layouts.Register(probeType, RestrictOwner, &LayoutRestrictToPlain).IsOk());
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    REQUIRE(source.Handle(source.FindKey(AnyKindRow)).ClassChoices(choices).IsOk());
    REQUIRE(choices.Size() == 1u);
    CHECK(choices[0].type == plain);

    // 뒤에 등록한 배치가 뿌리로 다시 좁히면 그 기록이 이겨 Abstract 뿌리도 돌아온다.
    REQUIRE(layouts.Register(probeType, RestrictLaterOwner, &LayoutRestrictToKind).IsOk());
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    REQUIRE(source.Handle(source.FindKey(AnyKindRow)).ClassChoices(choices).IsOk());
    REQUIRE(choices.Size() == 2u);
    CHECK(choices[0].type == kind && choices[1].type == plain);
    CHECK(restrictRejectsEmpty);

    CHECK(layouts.UnregisterOwner(RestrictListOwner) == 1u);
    CHECK(layouts.UnregisterOwner(RestrictOwner) == 1u);
    CHECK(layouts.UnregisterOwner(RestrictLaterOwner) == 1u);
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(elementChoices() == 1u);
    REQUIRE(source.Handle(source.FindKey(AnyKindRow)).ClassChoices(choices).IsOk());
    CHECK(choices.Size() == 2u);
}

// 클래스 콤보: 보통 행은 "None" + 후보이고 고름은 지금 값이다. 코드 고름은 쓰지 않고 사용자 고름은
// "Edit {Name}" 쓰기 하나다("None"은 비우기). NoClear 행은 "None"이 없고 빈 값은 고름 없음이다.
// 대상마다 값이 다르면 고름이 없다.
TEST(InspectorClassRef_ValueCell) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<CommandShapeProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {first};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    ComboSetup setup(fixture, source);
    REQUIRE(setup.ready);

    const TypeId kind = GeneratedType<CommandShapeKind>::Id();
    const TypeId plain = GeneratedType<CommandShapeKindPlain>::Id();
    SharedPtr<ui::Element> cell;
    ui::TextComboBox* combo = MakeCombo(fixture, source, KindRow, cell);
    REQUIRE(combo != nullptr);
    REQUIRE(combo->OptionCount() == 2u);
    CHECK(combo->OptionAt(0) == StringView("None") && combo->OptionAt(1) == PlainName);
    CHECK(combo->SelectedIndex() == 0);

    const usize before = fixture.History().UndoCount();
    REQUIRE(combo->Select(1, ui::SelectionCause::Direct).IsOk());
    CHECK(fixture.History().UndoCount() == before);
    CHECK(ReadClass(source, KindRow, fixture.allocator) == TypeId{});
    REQUIRE(combo->Select(0, ui::SelectionCause::Direct).IsOk());
    REQUIRE(combo->Select(1, ui::SelectionCause::Pointer).IsOk());
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Kind"));
    CHECK(ReadClass(source, KindRow, fixture.allocator) == plain);
    combo = MakeCombo(fixture, source, KindRow, cell);
    REQUIRE(combo != nullptr);
    CHECK(combo->SelectedIndex() == 1);
    REQUIRE(combo->Select(0, ui::SelectionCause::Pointer).IsOk());
    CHECK(ReadClass(source, KindRow, fixture.allocator) == TypeId{});

    // NoClear·AllowAbstract: "None"이 없고 빈 값은 고름 없음, 추상 기반도 고른다.
    combo = MakeCombo(fixture, source, AnyKindRow, cell);
    REQUIRE(combo != nullptr);
    REQUIRE(combo->OptionCount() == 2u);
    CHECK(combo->OptionAt(0) == KindName && combo->SelectedIndex() == -1);
    REQUIRE(combo->Select(0, ui::SelectionCause::Pointer).IsOk());
    CHECK(ReadClass(source, AnyKindRow, fixture.allocator) == kind);
    combo = MakeCombo(fixture, source, AnyKindRow, cell);
    REQUIRE(combo != nullptr);
    CHECK(combo->SelectedIndex() == 0);

    // 첫 대상만 값이 있으면 고름이 없다.
    REQUIRE(
        MakeCombo(fixture, source, KindRow, cell)->Select(1, ui::SelectionCause::Pointer).IsOk());
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    combo = MakeCombo(fixture, source, KindRow, cell);
    REQUIRE(combo != nullptr);
    CHECK(combo->SelectedIndex() == -1);
}

} // namespace inspector_class_tests_file

#endif
