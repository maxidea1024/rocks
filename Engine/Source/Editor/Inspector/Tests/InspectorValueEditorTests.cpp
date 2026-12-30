#include "InspectorTestFixture.h"

#include "../Private/Editors/ValueEditorSupport.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorValueEditors.h>
#include <Platform/PlatformMath.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Layout/Frame.h>

// Inspector 값 칸 시험이다(Docs/Design/RocksStrata 29.5절 ST6b2b — 창 없이): 등록부
// 규칙(중복·잘못된 인자·struct 공장·주인 지우기), 기본 공장이 만드는 칸과 처음
// 값(숫자·체크·글자·Name·enum·struct 빈 칸), 대상 값이 다를 때의 모양(값 없음·미정·빈 글자 +
// 힌트·고름 없음), enum 머리 툴팁(열거자 도움말 — LZ5a3b3), 값 칸 오류(등록부 없음· 범주·없는
// 행), enum 콤보 고르기의 쓰기, 숫자 끌기
// 묶음(시작 값이면 취소·확정은 Transaction 하나· 같은 값은 쓰지 않음), 숫자 변환.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_value_editor_tests_file {

using editor::InspectorNumericEdit;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using editor::InspectorValueFactory;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorProbeComponent;
using world_fixture::InspectorProbeMode;

namespace {

constexpr StringView SpeedRow = "InspectorProbeComponent/Behavior/speed";
constexpr StringView VerboseRow = "InspectorProbeComponent/Behavior/verbose";
constexpr StringView ModeRow = "InspectorProbeComponent/Behavior/mode";
constexpr StringView NoteRow = "InspectorProbeComponent/Inspector Probe Component/note";
constexpr StringView TagRow = "InspectorProbeComponent/Inspector Probe Component/tag";
constexpr StringView RangeRow = "InspectorProbeComponent/Behavior|Limits/range";
// 기본 공장 수다(bool 1, 숫자 10, 글자 2, enum 1, Text 1, 읽기 전용 2, InstancedStruct 1,
// PropertyBag 1, ClassRef 1, 객체 참조 2, 에셋 참조 2, struct 15 — 벡터 8·Rotator 2·Quat 2·색 2·
// 엔티티 참조 1).
constexpr usize DefaultEditorCount = 39;

Result<editor::InspectorValueCell> NoValue(const editor::InspectorValueArgs&) noexcept {
    return Result<editor::InspectorValueCell>::Success(editor::InspectorValueCell{});
}

// 값 칸을 만드는 원본 준비다(기본 공장 등록부와 시험 셰이퍼).
struct ValueSetup {
    explicit ValueSetup(Fixture& fixture) noexcept
        : editors(fixture.allocator), source(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(editors).IsOk();
        if (made) {
            source.SetValueEditors(&editors, InspectorUiContext{.shaper = made.Value()});
        }
    }

    SharedPtr<ui::Element> Make(Fixture& fixture, StringView row) noexcept {
        const uint64 key = source.FindKey(row);
        CHECK(key != 0);
        auto element = source.MakeValueElement(Describe(source, key), fixture.allocator);
        CHECK(element.IsOk());
        return element ? element.Value() : SharedPtr<ui::Element>{};
    }

    InspectorValueEditors editors;
    InspectorSource source;
    bool ready = false;
};

// element 아래에서 처음 만나는 글자다(닫힌 콤보의 머리 글). 없으면 빈 값이다.
StringView FirstLabelText(const ui::Element& element) noexcept {
    if (const auto* label = ui::ElementCast<ui::TextLabel>(&element); label != nullptr) {
        return label->GetText();
    }

    for (usize index = 0; index < element.ChildCount(); ++index) {
        const ui::Element* child = element.ChildAt(index);
        const StringView text = child != nullptr ? FirstLabelText(*child) : StringView();
        if (!text.IsEmpty()) {
            return text;
        }
    }

    return {};
}

FieldValue Int32Value(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

} // namespace

TEST(InspectorValueEditors_RegistryRules) {
    SystemAllocator allocator;
    InspectorValueEditors editors(allocator);
    REQUIRE(editor::RegisterDefaultValueEditors(editors).IsOk());
    CHECK(editors.Size() == DefaultEditorCount);
    // 같은 열쇠 두 번·잘못된 인자는 거부한다.
    CHECK(editors.RegisterKind(ValueKind::Bool, "Custom", &NoValue).Error() ==
          ErrorCode::AlreadyRegistered);
    CHECK(editors.RegisterKind(ValueKind::Struct, "Custom", &NoValue).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(editors.RegisterKind(ValueKind::ObjectReference, "", &NoValue).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(editors.RegisterKind(ValueKind::ObjectReference, "Custom", nullptr).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(editors.RegisterStruct(TypeId{}, "Custom", &NoValue).Error() ==
          ErrorCode::InvalidArgument);

    // struct 필드는 그 TypeId 공장, 값 필드는 종류 공장이다.
    const TypeId rangeType = GeneratedType<world_fixture::InspectorProbeRange>::Id();
    REQUIRE(editors.RegisterStruct(rangeType, "Custom", &NoValue).IsOk());
    CHECK(editors.RegisterStruct(rangeType, "Other", &NoValue).Error() ==
          ErrorCode::AlreadyRegistered);
    FieldSchema structField;
    structField.value = {ValueKind::Struct, rangeType};
    CHECK(editors.Find(structField.value) == InspectorValueFactory(&NoValue));
    structField.value.type = GeneratedType<world_fixture::InspectorProbeTint>::Id();
    CHECK(editors.Find(structField.value) == nullptr);
    FieldSchema intField;
    intField.value = {ValueKind::Int32, {}};
    CHECK(editors.Find(intField.value) != nullptr);
    FieldSchema opaqueField;
    opaqueField.value = {ValueKind::Opaque, {}};
    CHECK(editors.Find(opaqueField.value) == nullptr);

    // 주인마다 지운다.
    CHECK(editors.UnregisterOwner("Custom") == 1u);
    CHECK(editors.UnregisterOwner("Custom") == 0u);
    CHECK(editors.UnregisterOwner(editor::InspectorDefaultEditorsOwner) == DefaultEditorCount);
    CHECK(editors.Size() == 0u);
    CHECK(editors.Find(intField.value) == nullptr);
}

TEST(InspectorValueEditors_DefaultElementsShowValues) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    fixture.WithProbe(probe, [](InspectorProbeComponent& value) noexcept {
        value.speed = 7;
        value.verbose = true;
        value.mode = InspectorProbeMode::Run;
        (void)value.note.TryAssign("hello");
    });

    ValueSetup setup(fixture);
    REQUIRE(setup.ready);
    const ObjectHandle one[] = {probe};
    REQUIRE(setup.source.SetTargets(fixture.Targets(one)).IsOk());
    // Name은 대상 Registry pool의 이름으로 쓴다.
    const editor::FieldHandle tag = setup.source.Handle(setup.source.FindKey(TagRow));
    auto hero = tag.MakeName("Hero");
    REQUIRE(hero.IsOk());
    FieldValue name(fixture.allocator);
    name.kind = ValueKind::Name;
    name.name = hero.Value();
    REQUIRE(tag.Set(name).IsOk());

    auto speed = setup.Make(fixture, SpeedRow);
    const auto* number = ui::ElementCast<ui::NumericEntryBox>(speed.Get());
    REQUIRE(number != nullptr);
    REQUIRE(number->Value().HasValue());
    CHECK(*number->Value() == 7.0);
    auto verbose = setup.Make(fixture, VerboseRow);
    const auto* check = ui::ElementCast<ui::CheckBox>(verbose.Get());
    REQUIRE(check != nullptr);
    CHECK(check->GetState() == ui::CheckState::Checked);
    auto note = setup.Make(fixture, NoteRow);
    const auto* noteBox = ui::ElementCast<ui::EditableTextBox>(note.Get());
    REQUIRE(noteBox != nullptr);
    CHECK(noteBox->Editor().GetText() == StringView("hello"));
    auto tagValue = setup.Make(fixture, TagRow);
    const auto* tagBox = ui::ElementCast<ui::EditableTextBox>(tagValue.Get());
    REQUIRE(tagBox != nullptr);
    CHECK(tagBox->Editor().GetText() == StringView("Hero"));
    // enum은 숨김 열거자(Debug)를 빼고 표시 이름(Running)으로 보인다.
    auto mode = setup.Make(fixture, ModeRow);
    auto* combo = ui::ElementCast<ui::TextComboBox>(mode.Get());
    REQUIRE(combo != nullptr);
    CHECK(combo->OptionCount() == 3u);
    CHECK(combo->OptionAt(0) == StringView("Idle"));
    CHECK(combo->OptionAt(1) == StringView("Running"));
    CHECK(combo->OptionAt(2) == StringView("Paused"));
    CHECK(combo->SelectedIndex() == 1);
    // 머리 툴팁은 고른 열거자의 도움말이다(LZ5a3b3 — Running만 도움말이 있다). 도움말 없는 선택지로
    // 바꾸면 툴팁이 없다(표시 이름이 아니라 도움말을 단다). 코드 고름(Direct)은 쓰지 않는다.
    REQUIRE(combo->Combo() != nullptr);
    CHECK(combo->Combo()->HasToolTip());
    REQUIRE(combo->Select(0, ui::SelectionCause::Direct).IsOk());
    CHECK(!combo->Combo()->HasToolTip());
    REQUIRE(combo->Select(2, ui::SelectionCause::Direct).IsOk());
    CHECK(!combo->Combo()->HasToolTip());
    REQUIRE(combo->Select(1, ui::SelectionCause::Direct).IsOk());
    CHECK(combo->Combo()->HasToolTip());
    // struct 머리는 빈 칸이다.
    auto range = setup.Make(fixture, RangeRow);
    CHECK(ui::ElementCast<ui::Frame>(range.Get()) != nullptr);

    // 범주·없는 행·등록부 없는 원본은 값 칸을 만들지 않는다.
    ui::PropertyGridItem item = Describe(setup.source, setup.source.RootKey(0));
    CHECK(setup.source.MakeValueElement(item, fixture.allocator).Error() == ErrorCode::Unsupported);
    item.key = 1;
    CHECK(setup.source.MakeValueElement(item, fixture.allocator).Error() == ErrorCode::NotFound);
    InspectorSource bare(fixture.allocator);
    REQUIRE(bare.SetTargets(fixture.Targets(one)).IsOk());
    CHECK(
        bare.MakeValueElement(Describe(bare, bare.FindKey(SpeedRow)), fixture.allocator).Error() ==
        ErrorCode::NotReady);
}

TEST(InspectorValueEditors_DifferentValuesShowMultiple) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    fixture.WithProbe(second, [](InspectorProbeComponent& value) noexcept {
        value.speed = 9;
        value.verbose = true;
        value.mode = InspectorProbeMode::Run;
        (void)value.note.TryAssign("other");
    });

    ValueSetup setup(fixture);
    REQUIRE(setup.ready);
    const ObjectHandle both[] = {first, second};
    REQUIRE(setup.source.SetTargets(fixture.Targets(both)).IsOk());
    auto speed = setup.Make(fixture, SpeedRow);
    const auto* number = ui::ElementCast<ui::NumericEntryBox>(speed.Get());
    REQUIRE(number != nullptr);
    CHECK(!number->Value().HasValue());
    auto verbose = setup.Make(fixture, VerboseRow);
    const auto* check = ui::ElementCast<ui::CheckBox>(verbose.Get());
    REQUIRE(check != nullptr);
    CHECK(check->GetState() == ui::CheckState::Indeterminate);
    auto note = setup.Make(fixture, NoteRow);
    const auto* noteBox = ui::ElementCast<ui::EditableTextBox>(note.Get());
    REQUIRE(noteBox != nullptr);
    CHECK(noteBox->Editor().GetText().IsEmpty());
    CHECK(noteBox->Editor().HintText().IsValid());
    auto mode = setup.Make(fixture, ModeRow);
    const auto* combo = ui::ElementCast<ui::TextComboBox>(mode.Get());
    REQUIRE(combo != nullptr);
    CHECK(combo->SelectedIndex() == -1);
}

TEST(InspectorValueEditors_EnumComboWritesSelection) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    ValueSetup setup(fixture);
    REQUIRE(setup.ready);
    const ObjectHandle one[] = {probe};
    REQUIRE(setup.source.SetTargets(fixture.Targets(one)).IsOk());
    auto mode = setup.Make(fixture, ModeRow);
    auto* combo = ui::ElementCast<ui::TextComboBox>(mode.Get());
    REQUIRE(combo != nullptr);
    CHECK(combo->SelectedIndex() == 0);

    // 코드가 고른 것은 쓰지 않고, 사용자가 고른 것은 Transaction 하나다.
    REQUIRE(combo->Select(1, ui::SelectionCause::Direct).IsOk());
    CHECK(fixture.History().UndoCount() == 0);
    REQUIRE(combo->Select(0, ui::SelectionCause::Pointer).IsOk());
    REQUIRE(combo->Select(1, ui::SelectionCause::Pointer).IsOk());
    InspectorProbeMode written = InspectorProbeMode::Idle;
    fixture.WithProbe(probe,
                      [&](InspectorProbeComponent& value) noexcept { written = value.mode; });
    CHECK(written == InspectorProbeMode::Run);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Mode"));
}

// 숨김 열거자 값이 이미 적혀 있으면 고름은 없지만 그 이름이 보인다. 다시 읽을 때도 값을 따라간다.
// 콤보로 고르면 보통 값이 되고, 대상마다 다르면 "Multiple Values"다.
TEST(InspectorValueEditors_EnumComboShowsHiddenValue) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle other = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull() && !other.IsNull());
    const auto setMode = [&](InspectorProbeMode mode) noexcept {
        fixture.WithProbe(probe,
                          [&](InspectorProbeComponent& value) noexcept { value.mode = mode; });
    };
    setMode(InspectorProbeMode::Debug);

    ValueSetup setup(fixture);
    REQUIRE(setup.ready);
    const ObjectHandle one[] = {probe};
    REQUIRE(setup.source.SetTargets(fixture.Targets(one)).IsOk());
    auto mode = setup.Make(fixture, ModeRow);
    auto* combo = ui::ElementCast<ui::TextComboBox>(mode.Get());
    REQUIRE(combo != nullptr);
    CHECK(combo->OptionCount() == 3u && combo->SelectedIndex() == -1);
    CHECK(FirstLabelText(*combo) == StringView("Debug"));

    setMode(InspectorProbeMode::Pause);
    setup.source.SyncCells(nullptr);
    CHECK(combo->SelectedIndex() == 2 && FirstLabelText(*combo) == StringView("Paused"));
    setMode(InspectorProbeMode::Debug);
    setup.source.SyncCells(nullptr);
    CHECK(combo->SelectedIndex() == -1 && FirstLabelText(*combo) == StringView("Debug"));
    REQUIRE(combo->Select(1, ui::SelectionCause::Pointer).IsOk());
    InspectorProbeMode written = InspectorProbeMode::Idle;
    fixture.WithProbe(probe,
                      [&](InspectorProbeComponent& value) noexcept { written = value.mode; });
    CHECK(written == InspectorProbeMode::Run);

    setMode(InspectorProbeMode::Debug);
    const ObjectHandle both[] = {probe, other};
    REQUIRE(setup.source.SetTargets(fixture.Targets(both)).IsOk());
    auto mixed = setup.Make(fixture, ModeRow);
    REQUIRE(mixed.Get() != nullptr);
    CHECK(FirstLabelText(*mixed.Get()) == StringView("Multiple Values"));
}

TEST(InspectorValueEditors_NumericDragAndCommit) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    InspectorNumericEdit edit;
    edit.handle = source.Handle(source.FindKey(SpeedRow));
    edit.kind = ValueKind::Int32;
    edit.allocator = &fixture.allocator;
    const auto speed = [&]() noexcept {
        int32 value = -1;
        fixture.WithProbe(
            probe, [&](InspectorProbeComponent& component) noexcept { value = component.speed; });
        return value;
    };

    // 시작 값으로 끝난 끌기는 기록 없이 취소한다.
    edit.BeginDrag();
    CHECK(edit.handle.IsDragging());
    CHECK(edit.start == 3.0);
    edit.Changed(10.0);
    CHECK(speed() == 10);
    edit.Committed(3.0);
    CHECK(!edit.handle.IsDragging());
    CHECK(speed() == 3);
    CHECK(fixture.History().UndoCount() == 0);

    // 끌기 확정은 Transaction 하나다(반올림 — 정수 칸).
    edit.BeginDrag();
    edit.Changed(11.0);
    edit.Committed(12.4);
    CHECK(speed() == 12);
    CHECK(fixture.History().UndoCount() == 1);

    // 끌기 밖 확정은 Set이다 — 같은 값이면 쓰지 않는다(UE와 같다).
    edit.Committed(12.0);
    CHECK(fixture.History().UndoCount() == 1);
    edit.Committed(13.0);
    CHECK(speed() == 13);
    CHECK(fixture.History().UndoCount() == 2);
    // 같은 값 Set은 명령 없이 성공이다.
    auto same = edit.handle.Set(Int32Value(fixture.allocator, 13));
    REQUIRE(same.IsOk());
    CHECK(same.Value().IsSuccess());
    CHECK(fixture.History().UndoCount() == 2);
}

TEST(InspectorValueEditors_NumberConversion) {
    SystemAllocator allocator;
    FieldValue value(allocator);
    REQUIRE(editor::NumberToField(ValueKind::Int32, 2.5, value).IsOk());
    CHECK(value.kind == ValueKind::Int32);
    CHECK(value.signedInteger == 3);
    REQUIRE(editor::NumberToField(ValueKind::UInt8, 300.0, value).IsOk());
    CHECK(value.unsignedInteger == 255u);
    REQUIRE(editor::NumberToField(ValueKind::UInt16, -4.0, value).IsOk());
    CHECK(value.unsignedInteger == 0u);
    REQUIRE(editor::NumberToField(ValueKind::Float32, 0.25, value).IsOk());
    CHECK(value.float32 == 0.25f);
    REQUIRE(editor::NumberToField(ValueKind::Float64, -1.5, value).IsOk());
    CHECK(value.float64 == -1.5);
    CHECK(editor::NumberToField(ValueKind::Bool, 1.0, value).Error() == ErrorCode::TypeMismatch);
    const double infinity = platform::PlatformMath::Infinity<double>();
    CHECK(editor::NumberToField(ValueKind::Int32, infinity, value).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(*editor::FieldNumber(value) == -1.5);
    FieldValue text(allocator);
    text.kind = ValueKind::Utf8String;
    CHECK(!editor::FieldNumber(text).HasValue());
}

// 값 칸 폭(UiToolkit 35.16절 — UE 값 위젯 GetDesiredWidth): 숫자 125·125, bool 0·0, enum
// 125·400, 글자·Name 125·600, 공장 없는 struct 머리 0·130, 배열 머리는 격자 기본(비움)이다.
TEST(InspectorValueEditors_ValueWidths) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    ValueSetup setup(fixture);
    REQUIRE(setup.ready);
    const ObjectHandle one[] = {probe};
    REQUIRE(setup.source.SetTargets(fixture.Targets(one)).IsOk());
    const auto widthOf = [&](StringView row) noexcept {
        const uint64 key = setup.source.FindKey(row);
        CHECK(key != 0);
        return Describe(setup.source, key).valueWidth;
    };

    CHECK(widthOf(SpeedRow) == ui::PropertyGridNumericValueWidth);
    CHECK(widthOf(VerboseRow) == ui::PropertyGridBoolValueWidth);
    CHECK(widthOf(ModeRow) == ui::PropertyGridComboValueWidth);
    CHECK(widthOf(NoteRow) == ui::PropertyGridTextValueWidth);
    CHECK(widthOf(TagRow) == ui::PropertyGridTextValueWidth);
    CHECK(widthOf(RangeRow) == ui::PropertyGridStructHeaderValueWidth);
    CHECK(!widthOf("InspectorProbeComponent/Behavior/values"));
}

} // namespace inspector_value_editor_tests_file

#endif
