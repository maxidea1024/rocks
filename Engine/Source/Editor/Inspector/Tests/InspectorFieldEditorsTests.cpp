#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Input/InputEvent.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextLabel.h>
#include <WorldTestFixtures/InspectorOptionsFixture.generated.h>
#include <WorldTestFixtures/InspectorOptionsFixture.h>

// Inspector 필드 공장과 글자 붙은 후보 콤보 시험이다(Docs/Design/Localization 8.4절 "LZ5e5b 구현
// 규칙" LZ5e5b3 — UE details customization이 속성 하나의 값 칸을 바꾸는 몫, SCulturePicker 글자):
// 필드 공장은 그 필드 자신의 행에서 후보 콤보·값 종류 공장보다 앞이고 원소 행에는 쓰지 않는다.
// 글자 붙은 칸은 항목 글자만 labeler 글자이고 저장 값은 값이다. Offered 칸은 맨 앞이 빈 값
// "None" 항목이다(LZ5e5c — UE SCulturePicker CanSelectNone). 머리 글자는 따로 줄 수 있고(LZ19b),
// 화면 언어만 바뀌어도 글자를 다시 짓는다(LZ19c).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::inspector_test_fixture;

namespace inspector_field_editors_tests_file {

using editor::InspectorOptionLabeler;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueArgs;
using editor::InspectorValueCell;
using editor::InspectorValueEditors;
using editor::InspectorValueFactory;
using editor::InspectorView;
using world_fixture::InspectorOptionsProbeComponent;

namespace {

constexpr StringView QualityRow = "InspectorOptionsProbeComponent/Options/quality";
constexpr StringView TagsRow = "InspectorOptionsProbeComponent/Options/tags";
constexpr StringView FirstTagRow = "InspectorOptionsProbeComponent/Options/tags/0";
constexpr StringView ShownOnlyRow = "InspectorOptionsProbeComponent/Options/shownOnly";
constexpr StringView PlainRow = "InspectorOptionsProbeComponent/Options/plain";
constexpr StringView ChannelRow = "InspectorOptionsProbeComponent/Options/channel";
constexpr StringView TestOwner = "InspectorFieldEditorsTests";
// labeler가 실패하는 후보 값이다(그 항목은 값 글자 그대로).
constexpr StringView UnnamedOption = "High";
// 화면 언어 시험의 창 크기다(모든 행이 보인다).
constexpr Vec2 LanguageTestViewSize{640, 900};

// 지금 글자 앞붙이다(다시 보이기가 글자를 다시 짓는지 본다).
StringView labelPrefix = "Quality: ";

Result<void> PrefixLabel(StringView value, String& out) noexcept {
    if (value == UnnamedOption) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto assigned = out.TryAssign(labelPrefix); !assigned) {
        return assigned;
    }

    return out.TryAppend(value);
}

// 지금 머리 글자 앞붙이다.
StringView headerPrefix = "";
// 머리 글자 labeler만 실패할 값이다(그 머리는 항목 글자 — 빈 뷰면 없음).
StringView unnamedHeader;

// 빈 값이면 "Current", 아니면 앞붙이와 값이다.
Result<void> HeaderLabel(StringView value, String& out) noexcept {
    if (value == UnnamedOption || (!value.IsEmpty() && value == unnamedHeader)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto assigned = out.TryAssign(headerPrefix); !assigned) {
        return assigned;
    }

    return out.TryAppend(value.IsEmpty() ? StringView("Current") : value);
}

Result<InspectorValueCell> MakePrefixedCell(const InspectorValueArgs& args) noexcept {
    return editor::MakeLabeledOptionsCell(
        args, {.item = InspectorOptionLabeler::CreateStatic(&PrefixLabel)},
        editor::InspectorEmptyOption::Hidden);
}

// 머리 글자를 따로 주는 칸이다.
Result<InspectorValueCell> MakeHeaderCell(const InspectorValueArgs& args) noexcept {
    return editor::MakeLabeledOptionsCell(
        args,
        {.item = InspectorOptionLabeler::CreateStatic(&PrefixLabel),
         .header = InspectorOptionLabeler::CreateStatic(&HeaderLabel)},
        editor::InspectorEmptyOption::Hidden);
}

// 빈 값 항목이 있는 칸이다(빈 값에 labeler를 부르면 "Quality: "가 보인다 — "None"이 아니다).
Result<InspectorValueCell> MakeOfferedCell(const InspectorValueArgs& args) noexcept {
    return editor::MakeLabeledOptionsCell(
        args,
        {.item = InspectorOptionLabeler::CreateStatic(&PrefixLabel),
         .header = InspectorOptionLabeler::CreateStatic(&HeaderLabel)},
        editor::InspectorEmptyOption::Offered);
}

Result<InspectorValueCell> MakeUnusedCell(const InspectorValueArgs&) noexcept {
    return Result<InspectorValueCell>::Failure(ErrorCode::Unsupported);
}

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

// row 값 칸을 holder에 쥐고 후보 콤보를 돌려준다(콤보가 아니면 null).
ui::SearchableComboBox* MakeCombo(Fixture& fixture, InspectorSource& source, StringView row,
                                  SharedPtr<ui::Element>& holder) noexcept {
    auto element =
        source.MakeValueElement(Describe(source, source.FindKey(row)), fixture.allocator);
    CHECK(element.IsOk());
    holder = element ? element.Value() : SharedPtr<ui::Element>{};
    auto* combo = ui::ElementCast<ui::SearchableComboBox>(holder.Get());
    return combo != nullptr && combo->Combo() != nullptr ? combo : nullptr;
}

// 콤보 머리에 지금 보이는 글자다(없으면 빈 뷰).
StringView ShownHeader(const ui::SearchableComboBox& combo) noexcept {
    const ui::Element* head = combo.Combo()->ChildCount() > 0 ? combo.Combo()->ChildAt(0) : nullptr;
    const auto* label = head != nullptr ? ui::ElementCast<ui::TextLabel>(head) : nullptr;
    return label != nullptr ? label->GetText() : StringView{};
}

// element 아래(자신 포함)의 첫 검색 콤보다(없으면 null).
const ui::SearchableComboBox* FindComboUnder(const ui::Element& element) noexcept {
    if (const auto* combo = ui::ElementCast<ui::SearchableComboBox>(&element); combo != nullptr) {
        return combo;
    }

    for (usize index = 0; index < element.ChildCount(); ++index) {
        const ui::Element* child = element.ChildAt(index);
        const ui::SearchableComboBox* found = child != nullptr ? FindComboUnder(*child) : nullptr;
        if (found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

bool HasOptions(const ui::SearchableComboBox& combo, Span<const StringView> expected) noexcept {
    if (combo.OptionCount() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (combo.OptionAt(index) != expected[index]) {
            return false;
        }
    }

    return true;
}

Guid FieldIdOf(const InspectorSource& source, StringView row) noexcept {
    const FieldSchema* field = source.FieldOf(source.FindKey(row));
    CHECK(field != nullptr);
    return field != nullptr ? field->id : Guid{};
}

String ReadQuality(Fixture& fixture, ObjectHandle probe) noexcept {
    String text(fixture.allocator);
    (void)fixture.world->With<InspectorOptionsProbeComponent>(
        probe, [&](InspectorOptionsProbeComponent& value) noexcept {
            CHECK(text.TryAssign(value.quality.View()).IsOk());
            return Result<void>::Success();
        });
    return text;
}

// row 값 글자다(Name 행은 표시 글자, None은 빈 글자).
String ReadRowText(InspectorSource& source, StringView row, Allocator& allocator) noexcept {
    FieldValue value(allocator);
    String text(allocator);
    const editor::FieldHandle handle = source.Handle(source.FindKey(row));
    if (handle.Read(value) && !(value.kind == ValueKind::Name && value.name.IsNone())) {
        CHECK((value.kind == ValueKind::Name ? handle.NameText(value.name, text)
                                             : text.TryAssign(value.string.View()))
                  .IsOk());
    }

    return text;
}

constexpr StringView RefusedText = "Taken";

// "Taken"만 막는 글 칸이다.
Result<InspectorValueCell> MakeRefusingCell(const InspectorValueArgs& args) noexcept {
    return editor::MakeCheckedTextCell(
        args, editor::InspectorTextCheck::CreateLambda([](StringView text) noexcept {
            return text == RefusedText ? Text::FromValue("in use") : Text();
        }));
}

// 상자의 글 전체를 text로 다시 친다.
void Type(ui::EditableTextBox& box, StringView text) noexcept {
    // 초점이 있는 칸만 글을 받는다.
    box.Editor().OnFocusReceived(0);
    box.Editor().SelectAllText();
    for (usize index = 0; index < text.ByteCount(); ++index) {
        (void)box.Editor().SendKey(0,
                                   input::InputEvent::Text(static_cast<uint8>(text.Data()[index])));
    }
}

void PressEnter(ui::EditableTextBox& box) noexcept {
    (void)box.Editor().SendKey(0, input::InputEvent::KeyDown(input::Key::Enter));
}

} // namespace

// 등록부: 빈 ID·빈 주인·null 공장 InvalidArgument, 두 번 AlreadyRegistered, Find는 필드 공장을
// 돌려주지 않고, UnregisterOwner가 지운다.
TEST(InspectorFieldEditors_Registry) {
    Fixture fixture;
    InspectorValueEditors editors(fixture.allocator);
    REQUIRE(editor::RegisterDefaultValueEditors(editors).IsOk());
    const Guid field{7, 9};
    const InspectorValueFactory unused = &MakeUnusedCell;
    CHECK(editors.RegisterField(Guid{}, TestOwner, unused).Error() == ErrorCode::InvalidArgument);
    CHECK(editors.RegisterField(field, "", unused).Error() == ErrorCode::InvalidArgument);
    CHECK(editors.RegisterField(field, TestOwner, nullptr).Error() == ErrorCode::InvalidArgument);
    REQUIRE(editors.RegisterField(field, TestOwner, unused).IsOk());
    CHECK(editors.RegisterField(field, TestOwner, unused).Error() == ErrorCode::AlreadyRegistered);
    CHECK(editors.FindField(field) == unused);
    CHECK(editors.FindField(Guid{}) == nullptr);
    CHECK(editors.FindField(Guid{7, 10}) == nullptr);
    CHECK(editors.Find(ValueType{ValueKind::Opaque, TypeId{}}) == nullptr);
    CHECK(editors.Find(ValueType{ValueKind::Utf8String, TypeId{}}) != unused);
    CHECK(editors.UnregisterOwner(TestOwner) == 1u);
    CHECK(editors.FindField(field) == nullptr);
}

// 필드 공장이 그 필드 행의 후보 콤보보다 앞이다: 항목은 labeler 글자, 고르면 값을 쓴다(코드
// 고름은 쓰지 않는다). labeler가 실패한 항목은 값 글자다. 지금 값이 후보 밖이면 맨 앞 글자다.
TEST(InspectorFieldEditors_LabeledOptions) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorOptionsProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CellSetup setup(fixture, source);
    REQUIRE(setup.ready);
    labelPrefix = "Quality: ";
    REQUIRE(setup.editors.RegisterField(FieldIdOf(source, QualityRow), TestOwner, &MakePrefixedCell)
                .IsOk());

    SharedPtr<ui::Element> cell;
    ui::SearchableComboBox* quality = MakeCombo(fixture, source, QualityRow, cell);
    REQUIRE(quality != nullptr);
    const StringView labeled[] = {"Quality: Low", "High"};
    CHECK(HasOptions(*quality, Span<const StringView>(labeled)));
    CHECK(quality->Combo()->SelectedIndex() == -1);

    const usize before = fixture.History().UndoCount();
    REQUIRE(quality->Combo()->Select(1, ui::SelectionCause::Direct).IsOk());
    CHECK(fixture.History().UndoCount() == before);
    CHECK(ReadQuality(fixture, probe).IsEmpty());
    REQUIRE(quality->Combo()->Select(0, ui::SelectionCause::Pointer).IsOk());
    CHECK(fixture.History().UndoCount() == before + 1);
    CHECK(ReadQuality(fixture, probe).View() == StringView("Low"));

    // 다시 보이기는 고름과 글자를 다시 짓는다(에디터 UI 언어가 바뀐 경우와 같다).
    labelPrefix = "Q: ";
    source.ReadValues();
    source.SyncCells(nullptr);
    const StringView relabeled[] = {"Q: Low", "High"};
    CHECK(HasOptions(*quality, Span<const StringView>(relabeled)));
    CHECK(quality->Combo()->SelectedIndex() == 0);

    // 지금 값이 후보 밖이면 맨 앞에 그 글자로 더한다.
    (void)fixture.world->With<InspectorOptionsProbeComponent>(
        probe, [](InspectorOptionsProbeComponent& value) noexcept {
            CHECK(value.quality.TryAssign(StringView("Custom")).IsOk());
            return Result<void>::Success();
        });
    quality = MakeCombo(fixture, source, QualityRow, cell);
    REQUIRE(quality != nullptr);
    const StringView withCustom[] = {"Q: Custom", "Q: Low", "High"};
    CHECK(HasOptions(*quality, Span<const StringView>(withCustom)));
    CHECK(quality->Combo()->SelectedIndex() == 0);
    REQUIRE(quality->Combo()->Select(2, ui::SelectionCause::Pointer).IsOk());
    CHECK(ReadQuality(fixture, probe).View() == StringView("High"));
    CHECK(setup.editors.UnregisterOwner(TestOwner) == 1u);
}

// 머리 글자를 따로 주면 고른 값과 빈 값의 머리가 그 글자이고 목록은 항목 글자다. 머리 글자
// labeler가 실패한 값은 항목 글자이고, 머리 글자만 바뀌어도 다시 보이기가 다시 짓는다.
TEST(InspectorFieldEditors_HeaderLabels) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorOptionsProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CellSetup setup(fixture, source);
    REQUIRE(setup.ready);
    labelPrefix = "Quality: ";
    headerPrefix = "";
    REQUIRE(setup.editors.RegisterField(FieldIdOf(source, QualityRow), TestOwner, &MakeHeaderCell)
                .IsOk());

    SharedPtr<ui::Element> cell;
    ui::SearchableComboBox* quality = MakeCombo(fixture, source, QualityRow, cell);
    REQUIRE(quality != nullptr);
    const StringView labeled[] = {"Quality: Low", "High"};
    CHECK(HasOptions(*quality, Span<const StringView>(labeled)));
    CHECK(quality->PinnedCount() == 0u);
    CHECK(quality->HeaderAt(0) == "Low");
    CHECK(quality->HeaderAt(1) == "High");
    CHECK(quality->Combo()->SelectedIndex() == -1);
    CHECK(ShownHeader(*quality) == "Current");

    REQUIRE(quality->Combo()->Select(0, ui::SelectionCause::Pointer).IsOk());
    CHECK(ReadQuality(fixture, probe).View() == StringView("Low"));
    CHECK(ShownHeader(*quality) == "Low");

    headerPrefix = "H: ";
    source.ReadValues();
    source.SyncCells(nullptr);
    CHECK(HasOptions(*quality, Span<const StringView>(labeled)));
    CHECK(ShownHeader(*quality) == "H: Low");
    headerPrefix = "";
    // 머리 글자 labeler만 실패하면 값이 아니라 항목 글자다.
    unnamedHeader = "Low";
    source.ReadValues();
    source.SyncCells(nullptr);
    CHECK(ShownHeader(*quality) == "Quality: Low");
    unnamedHeader = StringView();
    CHECK(setup.editors.UnregisterOwner(TestOwner) == 1u);
}

// 화면 언어만 바뀌면(값·문서는 그대로) 보기가 다음 프레임에 칸을 다시 읽어 글자를 새 언어로 짓는다
// (Localization 8.4절 LZ19c). 언어가 그대로인 프레임은 다시 읽지 않는다.
TEST(InspectorFieldEditors_LanguageChangeRelabels) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    FixedTextContextProvider provider(TextContextSnapshot::Source());
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorOptionsProbeComponent>();
    REQUIRE(!probe.IsNull());
    const ObjectHandle one[] = {probe};
    InspectorSource rows(fixture.allocator);
    REQUIRE(rows.SetTargets(fixture.Targets(one)).IsOk());
    InspectorValueEditors editors(fixture.allocator);
    REQUIRE(editor::RegisterDefaultValueEditors(editors).IsOk());
    REQUIRE(
        editors.RegisterField(FieldIdOf(rows, QualityRow), TestOwner, &MakePrefixedCell).IsOk());

    auto shaper = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(shaper.IsOk());
    auto view = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                  shaper.Value(), ui::Platform{});
    REQUIRE(view.IsOk());
    REQUIRE(view.Value()->Initialize({.editors = &editors}).IsOk());
    REQUIRE(view.Value()->SetTargets(fixture.Targets(one)).IsOk());

    // 보기는 부모 아래에 있어야 다음 프레임 일을 건다(에디터에서는 패널이다).
    auto overlay = SharedPtr<ui::Overlay>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(overlay.IsOk());
    REQUIRE(overlay.Value()->TryAddChild(view.Value()).IsOk());
    ui::Application app(fixture.allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(overlay.Value());
    const auto frame = [&app]() noexcept {
        return app.UpdatePaintCache(ui::Geometry::Root(LanguageTestViewSize, {}), 1).IsOk();
    };
    const auto shownOption = [&view]() noexcept {
        const uint64 key = view.Value()->FindField(QualityRow).Key();
        const ui::Element* row = view.Value()->Grid()->RowElement(key);
        const ui::SearchableComboBox* combo = row != nullptr ? FindComboUnder(*row) : nullptr;
        return combo != nullptr ? combo->OptionAt(0) : StringView{};
    };
    labelPrefix = "Quality: ";
    REQUIRE(frame());
    CHECK(shownOption() == "Quality: Low");

    // 글자를 짓는 법이 바뀌어도 언어가 그대로면 칸은 그대로다.
    labelPrefix = "Q: ";
    REQUIRE(frame());
    REQUIRE(frame());
    CHECK(shownOption() == "Quality: Low");

    const usize undoCount = fixture.History().UndoCount();
    provider.Set(GermanTextContext({}));
    REQUIRE(frame());
    REQUIRE(frame());
    CHECK(shownOption() == "Q: Low");
    CHECK(fixture.History().UndoCount() == undoCount);
    app.Shutdown();
}

// 원소 행에는 필드 공장을 쓰지 않고(배열 필드의 공장은 원소 행이 아니다), 읽기 전용 행의 글자 붙은
// 칸은 꺼진 콤보다. 후보 함수가 없는 행에서도 필드 공장이 값 종류 공장(글자 상자)보다 앞이다(후보
// 읽기 실패 — 지금 값만, 빈 값이면 항목 없음). 빈 labeler는 InvalidArgument다.
TEST(InspectorFieldEditors_ScopeAndReadOnly) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorOptionsProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CellSetup setup(fixture, source);
    REQUIRE(setup.ready);
    labelPrefix = "Quality: ";
    REQUIRE(
        setup.editors.RegisterField(FieldIdOf(source, TagsRow), TestOwner, &MakeUnusedCell).IsOk());
    REQUIRE(
        setup.editors.RegisterField(FieldIdOf(source, ShownOnlyRow), TestOwner, &MakePrefixedCell)
            .IsOk());
    REQUIRE(setup.editors.RegisterField(FieldIdOf(source, PlainRow), TestOwner, &MakePrefixedCell)
                .IsOk());

    REQUIRE(source.Handle(source.FindKey(TagsRow)).EditContainer(editor::ContainerOp::Add).IsOk());
    REQUIRE(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    SharedPtr<ui::Element> cell;
    ui::SearchableComboBox* tag = MakeCombo(fixture, source, FirstTagRow, cell);
    REQUIRE(tag != nullptr);
    const StringView channels[] = {"Music", "Voice"};
    CHECK(HasOptions(*tag, Span<const StringView>(channels)));

    ui::SearchableComboBox* shownOnly = MakeCombo(fixture, source, ShownOnlyRow, cell);
    REQUIRE(shownOnly != nullptr);
    CHECK(!shownOnly->IsEnabled());
    const StringView labeled[] = {"Quality: Low", "High"};
    CHECK(HasOptions(*shownOnly, Span<const StringView>(labeled)));

    ui::SearchableComboBox* plain = MakeCombo(fixture, source, PlainRow, cell);
    REQUIRE(plain != nullptr);
    CHECK(plain->OptionCount() == 0u);

    const editor::FieldHandle handle = source.Handle(source.FindKey(QualityRow));
    const ui::PropertyGridItem item = Describe(source, source.FindKey(QualityRow));
    const InspectorUiContext context{};
    const InspectorValueArgs args{
        .handle = handle, .item = item, .allocator = fixture.allocator, .ui = context};
    CHECK(editor::MakeLabeledOptionsCell(args, {}, editor::InspectorEmptyOption::Offered).Error() ==
          ErrorCode::InvalidArgument);
    // 머리 글자만으로는 만들지 않는다(항목 글자가 있어야 한다).
    CHECK(editor::MakeLabeledOptionsCell(
              args, {.header = InspectorOptionLabeler::CreateStatic(&HeaderLabel)},
              editor::InspectorEmptyOption::Offered)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(setup.editors.UnregisterOwner(TestOwner) == 3u);
}

// Offered: 빈 값 항목이 맨 앞이고 글자는 "None"(labeler를 부르지 않는다), 지금 값이 비면 그
// 항목을 고르고, 후보 밖 값은 그 뒤, 그 항목을 고르면 String 행은 빈 문자열·Name 행은 None을
// 쓴다.
TEST(InspectorFieldEditors_EmptyOption) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorOptionsProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CellSetup setup(fixture, source);
    REQUIRE(setup.ready);
    labelPrefix = "Quality: ";
    REQUIRE(setup.editors.RegisterField(FieldIdOf(source, QualityRow), TestOwner, &MakeOfferedCell)
                .IsOk());
    REQUIRE(setup.editors.RegisterField(FieldIdOf(source, ChannelRow), TestOwner, &MakeOfferedCell)
                .IsOk());

    SharedPtr<ui::Element> cell;
    ui::SearchableComboBox* quality = MakeCombo(fixture, source, QualityRow, cell);
    REQUIRE(quality != nullptr);
    const StringView offered[] = {"None", "Quality: Low", "High"};
    CHECK(HasOptions(*quality, Span<const StringView>(offered)));
    CHECK(quality->Combo()->SelectedIndex() == 0);
    // 빈 값 항목은 검색과 무관하게 보이는 고정 항목이고 머리도 "None"이다(머리 글자 labeler를
    // 부르지 않는다).
    CHECK(quality->PinnedCount() == 1u);
    CHECK(ShownHeader(*quality) == "None");
    CHECK(quality->HeaderAt(1) == "Low");

    REQUIRE(quality->Combo()->Select(1, ui::SelectionCause::Pointer).IsOk());
    CHECK(ReadQuality(fixture, probe).View() == StringView("Low"));
    source.ReadValues();
    source.SyncCells(nullptr);
    CHECK(HasOptions(*quality, Span<const StringView>(offered)));
    CHECK(quality->Combo()->SelectedIndex() == 1);
    REQUIRE(quality->Combo()->Select(0, ui::SelectionCause::Pointer).IsOk());
    CHECK(ReadQuality(fixture, probe).IsEmpty());

    // 후보 밖 값은 빈 값 항목 다음이다.
    (void)fixture.world->With<InspectorOptionsProbeComponent>(
        probe, [](InspectorOptionsProbeComponent& value) noexcept {
            CHECK(value.quality.TryAssign(StringView("Custom")).IsOk());
            return Result<void>::Success();
        });
    source.ReadValues();
    source.SyncCells(nullptr);
    const StringView withCustom[] = {"None", "Quality: Custom", "Quality: Low", "High"};
    CHECK(HasOptions(*quality, Span<const StringView>(withCustom)));
    CHECK(quality->Combo()->SelectedIndex() == 1);

    // Name 행: 고른 값을 쓰고, 빈 값 항목은 None을 쓴다.
    ui::SearchableComboBox* channel = MakeCombo(fixture, source, ChannelRow, cell);
    REQUIRE(channel != nullptr);
    const StringView channels[] = {"None", "Quality: Music", "Quality: Voice"};
    CHECK(HasOptions(*channel, Span<const StringView>(channels)));
    CHECK(channel->Combo()->SelectedIndex() == 0);
    REQUIRE(channel->Combo()->Select(2, ui::SelectionCause::Pointer).IsOk());
    source.ReadValues();
    CHECK(ReadRowText(source, ChannelRow, fixture.allocator).View() == StringView("Voice"));
    REQUIRE(channel->Combo()->Select(0, ui::SelectionCause::Pointer).IsOk());
    bool none = false;
    (void)fixture.world->With<InspectorOptionsProbeComponent>(
        probe, [&](InspectorOptionsProbeComponent& value) noexcept {
            none = value.channel.IsNone();
            return Result<void>::Success();
        });
    CHECK(none);
    source.ReadValues();
    source.SyncCells(nullptr);
    CHECK(channel->Combo()->SelectedIndex() == 0);
    CHECK(setup.editors.UnregisterOwner(TestOwner) == 2u);
}

// Offered와 여러 대상: 값이 다르면 빈 값 항목이 있어도 고름 없음이고, 빈 값 항목을 고르면 모든
// 대상에 빈 값을 쓴다.
TEST(InspectorFieldEditors_EmptyOptionMixedTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorOptionsProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorOptionsProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    (void)fixture.world->With<InspectorOptionsProbeComponent>(
        first, [](InspectorOptionsProbeComponent& value) noexcept {
            CHECK(value.quality.TryAssign(StringView("Low")).IsOk());
            return Result<void>::Success();
        });
    (void)fixture.world->With<InspectorOptionsProbeComponent>(
        second, [](InspectorOptionsProbeComponent& value) noexcept {
            CHECK(value.quality.TryAssign(StringView("High")).IsOk());
            return Result<void>::Success();
        });
    InspectorSource source(fixture.allocator);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    CellSetup setup(fixture, source);
    REQUIRE(setup.ready);
    labelPrefix = "Quality: ";
    REQUIRE(setup.editors.RegisterField(FieldIdOf(source, QualityRow), TestOwner, &MakeOfferedCell)
                .IsOk());

    SharedPtr<ui::Element> cell;
    ui::SearchableComboBox* quality = MakeCombo(fixture, source, QualityRow, cell);
    REQUIRE(quality != nullptr);
    const StringView offered[] = {"None", "Quality: Low", "High"};
    CHECK(HasOptions(*quality, Span<const StringView>(offered)));
    CHECK(quality->Combo()->SelectedIndex() == -1);
    REQUIRE(quality->Combo()->Select(0, ui::SelectionCause::Pointer).IsOk());
    CHECK(ReadQuality(fixture, first).IsEmpty());
    CHECK(ReadQuality(fixture, second).IsEmpty());
    CHECK(setup.editors.UnregisterOwner(TestOwner) == 1u);
}

// 필드 공장의 칸 폭: 등록할 때 준 폭이 그 행에만 쓰이고, 주지 않은 공장과 등록을 푼 필드는
// 기본이다.
TEST(InspectorFieldEditors_ValueWidth) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorOptionsProbeComponent>();
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CellSetup setup(fixture, source);
    REQUIRE(setup.ready);
    const ui::PropertyGridValueWidth width{.min = 40.0f, .max = 321.0f};
    const Guid quality = FieldIdOf(source, QualityRow);
    const auto plain = Describe(source, source.FindKey(PlainRow)).valueWidth;
    REQUIRE(setup.editors.RegisterField(quality, TestOwner, &MakePrefixedCell, width).IsOk());
    REQUIRE(setup.editors.RegisterField(FieldIdOf(source, PlainRow), TestOwner, &MakePrefixedCell)
                .IsOk());
    const auto shown = Describe(source, source.FindKey(QualityRow)).valueWidth;
    REQUIRE(shown.HasValue());
    CHECK(shown->max == width.max);
    CHECK(Describe(source, source.FindKey(PlainRow)).valueWidth == plain);

    CHECK(setup.editors.UnregisterOwner(TestOwner) == 2u);
    CHECK(!setup.editors.FieldValueWidth(quality).HasValue());
}

// 칸이 이웃 필드를 함께 고친다: 경로와 대상을 알고, 대상마다 부른 편집이 undo 하나다. 제목이 비면
// 행 제목이다.
TEST(InspectorFieldEditors_EditsNeighborFields) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle both[] = {fixture.MakeProbe<InspectorOptionsProbeComponent>(),
                                 fixture.MakeProbe<InspectorOptionsProbeComponent>()};
    InspectorSource source(fixture.allocator);
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    const editor::FieldHandle handle = source.Handle(source.FindKey(QualityRow));
    const Guid fields[] = {FieldIdOf(source, QualityRow), FieldIdOf(source, PlainRow)};
    REQUIRE(handle.Path().steps.Size() == 1);
    CHECK(handle.Path().steps[0].fieldId == fields[0]);
    REQUIRE(handle.Targets().Size() == 2);
    CHECK(handle.Targets()[0] == both[0] && handle.Targets()[1] == both[1]);
    CHECK(handle.CanEditTargets());

    const auto change = Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
        [&fixture](ObjectHandle object, uint32) noexcept {
            auto written = fixture.world->With<InspectorOptionsProbeComponent>(
                object, [](InspectorOptionsProbeComponent& value) noexcept {
                    auto first = value.quality.TryAssign("Low");
                    return first ? value.plain.TryAssign("pair") : Move(first);
                });
            return written ? Result<bool>::Success(true) : Result<bool>::Failure(written.Error());
        });
    const usize before = fixture.History().UndoCount();
    auto edited = handle.EditTargets(fields, change, {});
    REQUIRE(edited.IsOk());
    CHECK(edited.Value().IsSuccess());
    CHECK(fixture.History().UndoCount() == before + 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Quality"));
    source.ReadValues();
    for (const ObjectHandle probe : both) {
        CHECK(ReadQuality(fixture, probe).View() == StringView("Low"));
    }

    CHECK(ReadRowText(source, PlainRow, fixture.allocator).View() == StringView("pair"));
    REQUIRE(handle.EditTargets(fields, change, "Pair").IsOk());

    editor::CommandHeader header;
    header.document = fixture.document->Id();
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(ReadQuality(fixture, both[1]).IsEmpty());

    // 없는 행과 고칠 수 없는 원본이다.
    const editor::FieldHandle missing = source.Handle(1);
    CHECK(missing.Path().steps.IsEmpty() && missing.Targets().IsEmpty());
    CHECK(!missing.CanEditTargets());
    CHECK(missing.EditTargets(fields, change, {}).Error() == ErrorCode::NotFound);
    InspectorSource shownOnly(fixture.allocator);
    REQUIRE(shownOnly.SetTargets({.document = fixture.document.Get(), .objects = both}).IsOk());
    const editor::FieldHandle locked = shownOnly.Handle(shownOnly.FindKey(QualityRow));
    CHECK(locked.Targets().Size() == 2 && !locked.CanEditTargets());
    CHECK(locked.EditTargets(fields, change, {}).Error() == ErrorCode::PermissionDenied);
}

// 검사하는 글 칸: 치는 동안 까닭을 보이고, 걸린 글은 쓰지 않는다. Enter는 글과 까닭을 두고, 초점을
// 잃으면 앞 값으로 돌린다. 지난 글은 쓴다.
TEST(InspectorFieldEditors_CheckedText) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorOptionsProbeComponent>();
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CellSetup setup(fixture, source);
    REQUIRE(setup.ready);
    REQUIRE(setup.editors.RegisterField(FieldIdOf(source, QualityRow), TestOwner, &MakeRefusingCell)
                .IsOk());
    auto element =
        source.MakeValueElement(Describe(source, source.FindKey(QualityRow)), fixture.allocator);
    REQUIRE(element.IsOk());
    auto* box = ui::ElementCast<ui::EditableTextBox>(element.Value().Get());
    REQUIRE(box != nullptr);

    Type(*box, "Free");
    CHECK(!box->HasError());
    PressEnter(*box);
    CHECK(ReadQuality(fixture, probe).View() == StringView("Free"));
    source.ReadValues();
    source.SyncCells(nullptr);

    const usize before = fixture.History().UndoCount();
    Type(*box, RefusedText);
    CHECK(box->HasError());
    PressEnter(*box);
    CHECK(box->HasError() && box->Editor().GetText() == RefusedText);
    CHECK(ReadQuality(fixture, probe).View() == StringView("Free"));
    Type(*box, "Takes");
    CHECK(!box->HasError());
    Type(*box, RefusedText);
    box->Editor().OnFocusLost(0);
    CHECK(!box->HasError() && box->Editor().GetText() == StringView("Free"));
    CHECK(ReadQuality(fixture, probe).View() == StringView("Free"));
    CHECK(fixture.History().UndoCount() == before);

    // Enter는 초점을 놓지 않아 칸이 다시 보이지 않는다. 이어 친 글도 확정한 값을 기준으로 되돌린다.
    Type(*box, "Next");
    PressEnter(*box);
    Type(*box, RefusedText);
    box->Editor().OnFocusLost(0);
    CHECK(box->Editor().GetText() == StringView("Next"));
    CHECK(ReadQuality(fixture, probe).View() == StringView("Next"));
    // 확정하기 전의 글로 되돌려 친 것도 새 글이다.
    Type(*box, "Free");
    box->Editor().OnFocusLost(0);
    CHECK(ReadQuality(fixture, probe).View() == StringView("Free"));

    // 다른 화면이 값을 고치면 치던 글과 까닭이 함께 사라진다.
    Type(*box, RefusedText);
    REQUIRE(box->HasError());
    source.ReadValues();
    source.SyncCells(nullptr);
    CHECK(!box->HasError() && box->Editor().GetText() == StringView("Free"));

    const editor::FieldHandle handle = source.Handle(source.FindKey(QualityRow));
    const ui::PropertyGridItem item = Describe(source, source.FindKey(QualityRow));
    const InspectorUiContext context{};
    const InspectorValueArgs args{
        .handle = handle, .item = item, .allocator = fixture.allocator, .ui = context};
    CHECK(editor::MakeCheckedTextCell(args, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(setup.editors.UnregisterOwner(TestOwner) == 1u);
}

} // namespace inspector_field_editors_tests_file

#endif
