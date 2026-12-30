#include "InspectorTestFixture.h"
#include "../Private/InspectorFieldLookup.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/CodeTextId.h>
#include <Localization/MetadataTextId.h>
#include <Localization/TextCollator.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>

// Inspector InstancedStruct 행 시험이다(Docs/Design/RocksStrata 29장 ST6b3c 세부 4): 모양 질의(비어
// 있음·형·대상마다 다름), 담긴 struct 멤버 자식(필드·배열 원소·Map 값), handle SetInstancedType →
// StructureChanged → Rebuild와 제목("Set Struct" — 같은 형 다시 고르기는 기본 값으로), 모두 빈
// 비우기(기록 없음), Base 제한 거부, struct 후보(담을 수 있음·Base 파생·표시 이름 순), 다른 쪽
// 편집의 형 바뀜, 형 콤보 칸(고름·고르기의 쓰기·다름은 고름 없음), FlattenStruct InstancedStruct
// 멤버의 범주 자리 행과 바깥 형 바뀜(31장 ST5g2).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::inspector_test_fixture;

namespace inspector_instanced_tests_file {

using editor::CommandStatus;
using editor::ContainerOp;
using editor::InspectorShape;
using editor::InspectorShapeState;
using editor::InspectorSource;
using editor::InspectorTypeChoice;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using world_fixture::CommandShapeBase;
using world_fixture::CommandShapeDerived;
using world_fixture::CommandShapeProbeComponent;
using world_fixture::CommandShapeSettings;

namespace {

constexpr StringView PayloadRow = "CommandShapeProbeComponent/Shapes/payload";
constexpr StringView RestrictedRow = "CommandShapeProbeComponent/Shapes/restricted";
constexpr StringView PayloadsRow = "CommandShapeProbeComponent/Shapes/payloads";
constexpr StringView RowsRow = "CommandShapeProbeComponent/Shapes/rows";
constexpr StringView FlatCategory = "CommandShapeProbeComponent/Flat";
constexpr StringView FlatPowerRow = "CommandShapeProbeComponent/Flat/flat/power";
// fixture struct 기본 값이다(CommandShapeBase::power·CommandShapeDerived::range).
constexpr int32 DefaultPower = 3;
constexpr float DefaultRange = 2.0f;
// 형 콤보의 "None" 번호다.
constexpr int32 NoneIndex = 0;

InspectorShape ShapeOf(InspectorSource& source, uint64 key) noexcept {
    auto shape = source.Handle(key).Shape();
    CHECK(shape.IsOk());
    return shape ? shape.Value() : InspectorShape{};
}

void RebuildIfChanged(InspectorSource& source) noexcept {
    if (source.StructureChanged()) {
        CHECK(source.Rebuild().IsOk());
    }
}

editor::CommandHeader UndoHeader(Fixture& fixture) noexcept {
    return {.requestId = 1,
            .document = fixture.document->Id(),
            .expectedRevision = editor::AnyRevision,
            .transactionId = 0,
            .origin = editor::CommandOrigin::User};
}

// choices 안 type의 번호다(없으면 −1).
int32 ChoiceIndex(const Array<InspectorTypeChoice>& choices, TypeId type) noexcept {
    for (usize index = 0; index < choices.Size(); ++index) {
        if (choices[index].type == type) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

} // namespace

// 빈 InstancedStruct 필드는 자식이 없고 값 행이 아니다. SetInstancedType(파생)은 "Set Struct" 하나
// → StructureChanged → Rebuild 뒤 담긴 struct 멤버(UE TFieldIterator처럼 자기 멤버 먼저, 기반 멤버
// 나중)가 자식이고 멤버 쓰기는 그 멤버
// 제목이다. 같은 형 다시 고르기는 기본 값으로 다시 만들고, 비우기 뒤 자식이 사라지며, 모두 빈
// 비우기는 기록을 남기지 않는다. undo도 다시 읽기에서 형 바뀜이다.
TEST(InspectorInstanced_FieldRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 payload = source.FindKey(PayloadRow);
    REQUIRE(payload != 0);
    CHECK(Describe(source, payload).kind == ui::PropertyGridItemKind::Property);
    CHECK(source.Handle(payload).Type().kind == ValueKind::InstancedStruct);
    CHECK(source.ChildCount(payload) == 0u);
    InspectorShape shape = ShapeOf(source, payload);
    CHECK(shape.state == InspectorShapeState::Same && !shape.set && shape.type == TypeId{});
    FieldValue read(fixture.allocator);
    CHECK(source.Handle(payload).Read(read).Error() == ErrorCode::Unsupported);
    CHECK(!source.CanWrite(payload));
    // 형 바꾸기는 InstancedStruct 행만이다.
    CHECK(source.Handle(source.FindKey(PayloadsRow)).SetInstancedType(TypeId{}).Error() ==
          ErrorCode::Unsupported);
    CHECK(source.Handle(payload).SetOptional(true).Error() == ErrorCode::Unsupported);

    // 모두 비어 있으면 비우기는 할 일이 없다.
    const usize before = fixture.History().UndoCount();
    auto cleared = source.Handle(payload).SetInstancedType(TypeId{});
    REQUIRE(cleared.IsOk());
    CHECK(cleared.Value().status == CommandStatus::Success);
    CHECK(fixture.History().UndoCount() == before);

    const TypeId derived = GeneratedType<CommandShapeDerived>::Id();
    auto set = source.Handle(payload).SetInstancedType(derived);
    REQUIRE(set.IsOk());
    CHECK(set.Value().status == CommandStatus::Success);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Struct"));
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    REQUIRE(source.FindKey(PayloadRow) == payload);
    shape = ShapeOf(source, payload);
    CHECK(shape.state == InspectorShapeState::Same && shape.set && shape.type == derived);
    REQUIRE(source.ChildCount(payload) == 2u);
    const uint64 power = source.ChildKey(payload, 1);
    const uint64 range = source.ChildKey(payload, 0);
    CHECK(Describe(source, power).persistId ==
          StringView("CommandShapeProbeComponent/Shapes/payload/power"));
    CHECK(Describe(source, range).persistId ==
          StringView("CommandShapeProbeComponent/Shapes/payload/range"));
    CHECK(source.MemberKey(payload, "range") == range);
    // 담긴 파생 struct의 상속 멤버 이름은 기반 struct 선언 id다(Docs/Design/Localization 6.2절
    // LZ5a3b1 — 수집기와 같은 id).
    {
        auto baseType =
            fixture.types.AcquireValueType(GeneratedType<CommandShapeBase>::Id(), TypeKind::Struct);
        auto derivedType = fixture.types.AcquireValueType(derived, TypeKind::Struct);
        REQUIRE(baseType.IsOk() && derivedType.IsOk());
        const usize powerIndex = editor::FindFieldByToolName(baseType.Value().Schema(), "power");
        const usize rangeIndex = editor::FindFieldByToolName(derivedType.Value().Schema(), "range");
        REQUIRE(powerIndex != TypeLease::NoField && rangeIndex != TypeLease::NoField);
        const CatalogEntry entries[] = {
            {MetadataTextId(GeneratedType<CommandShapeBase>::Id(),
                            baseType.Value().Schema().fields[powerIndex].id,
                            MetadataTextKind::FieldDisplayName),
             CodeTextSourceRevision("Power"), "Kraft"},
            {MetadataTextId(derived, derivedType.Value().Schema().fields[rangeIndex].id,
                            MetadataTextKind::FieldDisplayName),
             CodeTextSourceRevision("Range"), "Reichweite"}};
        const TextContextSnapshot german = GermanTextContext(Span<const CatalogEntry>(entries));
        CHECK(
            ShownText(Describe(source, power).displayName.text, german, fixture.allocator).View() ==
            StringView("Kraft"));
        CHECK(
            ShownText(Describe(source, range).displayName.text, german, fixture.allocator).View() ==
            StringView("Reichweite"));
    }
    REQUIRE(source.Handle(power).Read(read).IsOk());
    CHECK(read.signedInteger == DefaultPower);

    FieldValue far(fixture.allocator);
    far.kind = ValueKind::Float32;
    far.float32 = 5.0f;
    REQUIRE(source.Handle(range).Set(far).IsOk());
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Range"));
    CHECK(source.Handle(range).Read(read).IsOk() && read.float32 == 5.0f);
    CHECK(!source.StructureChanged());

    // 같은 형 다시 고르기는 기본 값으로 다시 만든다(UE InitializeAs — 모양은 그대로).
    REQUIRE(source.Handle(payload).SetInstancedType(derived).IsOk());
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Struct"));
    CHECK(!source.StructureChanged());
    CHECK(source.Handle(range).Read(read).IsOk() && read.float32 == DefaultRange);

    REQUIRE(source.Handle(payload).SetInstancedType(TypeId{}).IsOk());
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Struct"));
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(source.ChildCount(payload) == 0u);
    CHECK(!ShapeOf(source, payload).set);

    // undo(다른 쪽 편집)도 다시 읽기에서 형 바뀜으로 보인다.
    REQUIRE(fixture.commands.Undo(UndoHeader(fixture)).IsSuccess());
    source.ReadValues();
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(ShapeOf(source, payload).type == derived);
    CHECK(source.ChildCount(payload) == 2u);
}

// 후보는 담을 수 있는 struct이고 표시 이름 순이다. Base 제한 행은 Base 자신과 파생뿐이고, 제한 밖
// 형은 명령이 거부한다(결과 Rejected — 형은 그대로).
TEST(InspectorInstanced_ChoicesAndRestriction) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const TypeId base = GeneratedType<CommandShapeBase>::Id();
    const TypeId derived = GeneratedType<CommandShapeDerived>::Id();
    const TypeId settings = GeneratedType<CommandShapeSettings>::Id();
    Array<InspectorTypeChoice> choices(fixture.allocator);
    REQUIRE(source.Handle(source.FindKey(PayloadRow)).StructChoices(choices).IsOk());
    CHECK(ChoiceIndex(choices, base) >= 0 && ChoiceIndex(choices, derived) >= 0 &&
          ChoiceIndex(choices, settings) >= 0);
    for (usize index = 1; index < choices.Size(); ++index) {
        CHECK(TextCollator::Root().Compare(choices[index - 1].displayName.SourcePattern(),
                                           choices[index].displayName.SourcePattern(),
                                           TextCompareLevel::Identical) <= 0);
    }

    const uint64 restricted = source.FindKey(RestrictedRow);
    REQUIRE(restricted != 0);
    CHECK(source.Handle(restricted).Type().type == base);
    REQUIRE(source.Handle(restricted).StructChoices(choices).IsOk());
    REQUIRE(choices.Size() == 2u);
    CHECK(choices[0].type == base &&
          choices[0].displayName.SourcePattern() == StringView("Command Shape Base"));
    CHECK(choices[1].type == derived &&
          choices[1].displayName.SourcePattern() == StringView("Command Shape Derived"));
    // 후보 이름은 타입 표시 이름 Text이고 순서는 화면 언어로 보이는 글자 순이다(Docs/Design/
    // Localization 5.11절 LZ13c — 번역이 순서를 뒤집으면 따라 뒤집힌다).
    {
        const CatalogEntry entries[] = {
            {MetadataTextId(base, Guid{}, MetadataTextKind::TypeDisplayName),
             CodeTextSourceRevision("Command Shape Base"), "Zeta-Form"},
            {MetadataTextId(derived, Guid{}, MetadataTextKind::TypeDisplayName),
             CodeTextSourceRevision("Command Shape Derived"), "Alpha-Form"}};
        const TextContextSnapshot german = GermanTextContext(Span<const CatalogEntry>(entries));
        CHECK(ShownText(choices[0].displayName, german, fixture.allocator).View() ==
              StringView("Zeta-Form"));
        CHECK(ShownText(choices[1].displayName, german, fixture.allocator).View() ==
              StringView("Alpha-Form"));

        FixedTextContextProvider provider(german);
        const TextContextProviderScope installed(&provider);
        REQUIRE(source.Handle(restricted).StructChoices(choices).IsOk());
        REQUIRE(choices.Size() == 2u);
        CHECK(choices[0].type == derived && choices[1].type == base);
    }

    CHECK(source.Handle(source.FindKey(PayloadsRow)).StructChoices(choices).Error() ==
          ErrorCode::Unsupported);

    auto rejected = source.Handle(restricted).SetInstancedType(settings);
    REQUIRE(rejected.IsOk());
    CHECK(rejected.Value().status == CommandStatus::Rejected);
    CHECK(!source.StructureChanged());
    CHECK(!ShapeOf(source, restricted).set);

    REQUIRE(source.Handle(restricted).SetInstancedType(base).IsOk());
    RebuildIfChanged(source);
    REQUIRE(source.ChildCount(restricted) == 1u);
    CHECK(Describe(source, source.ChildKey(restricted, 0)).persistId ==
          StringView("CommandShapeProbeComponent/Shapes/restricted/power"));
}

// 배열 원소·Map 값 InstancedStruct는 원소 행이 Instanced이고 형을 고르면 멤버가 자식이다(원소 행
// 아래 ".../0/power"). 대상마다 형이 다르면 모양은 Different(자식 없음)이고 SetInstancedType은 모든
// 대상에 쓴다.
TEST(InspectorInstanced_ElementsAndTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<CommandShapeProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {first};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());

    const TypeId base = GeneratedType<CommandShapeBase>::Id();
    const TypeId derived = GeneratedType<CommandShapeDerived>::Id();
    const uint64 payloads = source.FindKey(PayloadsRow);
    REQUIRE(payloads != 0);
    REQUIRE(source.Handle(payloads).EditContainer(ContainerOp::Add).IsOk());
    RebuildIfChanged(source);
    REQUIRE(source.ChildCount(payloads) == 1u);
    const uint64 element = source.ChildKey(payloads, 0);
    CHECK(Describe(source, element).kind == ui::PropertyGridItemKind::ArrayElement);
    CHECK(source.Handle(element).Type().kind == ValueKind::InstancedStruct);
    CHECK(source.ChildCount(element) == 0u);
    REQUIRE(source.Handle(element).SetInstancedType(base).IsOk());
    RebuildIfChanged(source);
    REQUIRE(source.ChildCount(element) == 1u);
    CHECK(Describe(source, source.ChildKey(element, 0)).persistId ==
          StringView("CommandShapeProbeComponent/Shapes/payloads/0/power"));

    const uint64 rows = source.FindKey(RowsRow);
    REQUIRE(rows != 0);
    REQUIRE(source.Handle(rows).EditContainer(ContainerOp::Add).IsOk());
    RebuildIfChanged(source);
    REQUIRE(source.ChildCount(rows) == 1u);
    const uint64 value = source.ChildKey(rows, 0);
    CHECK(Describe(source, value).displayName.text.SourcePattern() == StringView("0"));
    REQUIRE(source.Handle(value).SetInstancedType(derived).IsOk());
    RebuildIfChanged(source);
    REQUIRE(source.ChildCount(value) == 2u);
    FieldValue read(fixture.allocator);
    REQUIRE(source.Handle(source.ChildKey(value, 0)).Read(read).IsOk());
    CHECK(read.float32 == DefaultRange);

    // 첫 대상만 형이 있으면 다름이다.
    const uint64 payload = source.FindKey(PayloadRow);
    REQUIRE(source.Handle(payload).SetInstancedType(base).IsOk());
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    const uint64 shared = source.FindKey(PayloadRow);
    InspectorShape shape = ShapeOf(source, shared);
    CHECK(shape.state == InspectorShapeState::Different && !shape.set && shape.type == TypeId{});
    CHECK(source.ChildCount(shared) == 0u);
    CHECK(!Describe(source, shared).undetermined && !Describe(source, shared).readOnly);

    REQUIRE(source.Handle(shared).SetInstancedType(derived).IsOk());
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    shape = ShapeOf(source, shared);
    CHECK(shape.state == InspectorShapeState::Same && shape.type == derived);
    CHECK(source.ChildCount(shared) == 2u);
}

// 형 콤보 칸: "None" + 후보이고 고름은 지금 형이다. 코드 고름은 쓰지 않고 사용자 고름은
// SetInstancedType이며("None"은 비우기), 대상마다 형이 다르면 고름이 없다.
TEST(InspectorInstanced_ValueCell) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<CommandShapeProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {first};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    InspectorValueEditors editors(fixture.allocator);
    REQUIRE(editor::RegisterDefaultValueEditors(editors).IsOk());
    auto shaper = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(shaper.IsOk());
    source.SetValueEditors(&editors, InspectorUiContext{.shaper = shaper.Value()});

    const auto makeCombo = [&]() noexcept -> SharedPtr<ui::Element> {
        const uint64 key = source.FindKey(RestrictedRow);
        auto element = source.MakeValueElement(Describe(source, key), fixture.allocator);
        CHECK(element.IsOk());
        return element ? element.Value() : SharedPtr<ui::Element>{};
    };

    const TypeId derived = GeneratedType<CommandShapeDerived>::Id();
    SharedPtr<ui::Element> cell = makeCombo();
    auto* combo = ui::ElementCast<ui::TextComboBox>(cell.Get());
    REQUIRE(combo != nullptr);
    // "None" + Base·Derived.
    REQUIRE(combo->OptionCount() == 3u);
    CHECK(combo->OptionAt(0) == StringView("None"));
    CHECK(combo->OptionAt(2) == StringView("Command Shape Derived"));
    CHECK(combo->SelectedIndex() == NoneIndex);

    const usize before = fixture.History().UndoCount();
    REQUIRE(combo->Select(2, ui::SelectionCause::Direct).IsOk());
    CHECK(fixture.History().UndoCount() == before);
    REQUIRE(combo->Select(NoneIndex, ui::SelectionCause::Direct).IsOk());
    REQUIRE(combo->Select(2, ui::SelectionCause::Pointer).IsOk());
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Struct"));
    REQUIRE(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(ShapeOf(source, source.FindKey(RestrictedRow)).type == derived);

    cell = makeCombo();
    combo = ui::ElementCast<ui::TextComboBox>(cell.Get());
    REQUIRE(combo != nullptr);
    CHECK(combo->SelectedIndex() == 2);
    REQUIRE(combo->Select(NoneIndex, ui::SelectionCause::Pointer).IsOk());
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(!ShapeOf(source, source.FindKey(RestrictedRow)).set);

    // 첫 대상만 형이 있으면 고름이 없다.
    REQUIRE(source.Handle(source.FindKey(RestrictedRow)).SetInstancedType(derived).IsOk());
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    cell = makeCombo();
    combo = ui::ElementCast<ui::TextComboBox>(cell.Get());
    REQUIRE(combo != nullptr);
    CHECK(combo->SelectedIndex() == -1);
}

// FlattenStruct InstancedStruct(31장 STD129 — 설정 화면 대리 객체): 비었으면 행도 범주도 없고,
// 차면 담긴 멤버가 바깥 마디 없이 범주 자리에 선다(경로는 InstancedStruct 행 자식과 같다 — 멤버
// 쓰기가 같은 명령이다). 바깥 쪽 형 바뀜은 다시 읽기가 구조 바뀜으로 보고, 대상마다 형이 다르면
// 행이 없다.
TEST(InspectorInstanced_FlattenRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandShapeProbeComponent>();
    const ObjectHandle other = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!probe.IsNull() && !other.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CHECK(source.FindKey(FlatCategory) == 0);
    CHECK(source.FindKey(FlatPowerRow) == 0);

    const auto setFlat = [&](ObjectHandle target, bool fill) noexcept {
        auto changed = fixture.world->With<CommandShapeProbeComponent>(
            target, [&](CommandShapeProbeComponent& value) noexcept -> Result<void> {
                if (!fill) {
                    value.flat.Reset();
                    return Result<void>::Success();
                }

                return value.flat.Emplace<CommandShapeDerived>(fixture.types, fixture.allocator);
            });
        CHECK(changed.IsOk());
    };

    setFlat(probe, true);
    source.ReadValues();
    REQUIRE(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    const uint64 category = source.FindKey(FlatCategory);
    REQUIRE(category != 0);
    REQUIRE(source.ChildCount(category) == 2u);
    const uint64 range = source.ChildKey(category, 0);
    const uint64 power = source.ChildKey(category, 1);
    CHECK(Describe(source, power).persistId == FlatPowerRow);
    CHECK(Describe(source, range).persistId ==
          StringView("CommandShapeProbeComponent/Flat/flat/range"));
    CHECK(source.FindKey("CommandShapeProbeComponent/Flat/flat") == 0);
    FieldValue read(fixture.allocator);
    REQUIRE(source.Handle(power).Read(read).IsOk());
    CHECK(read.signedInteger == DefaultPower);

    // 값만 바뀌면 구조는 그대로다. 멤버 쓰기는 보통 명령이다.
    FieldValue far(fixture.allocator);
    far.kind = ValueKind::Float32;
    far.float32 = 5.0f;
    REQUIRE(source.Handle(range).Set(far).IsOk());
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Range"));
    source.ReadValues();
    CHECK(!source.StructureChanged());
    CHECK(source.Handle(range).Read(read).IsOk() && read.float32 == 5.0f);

    // 대상마다 형이 다르면(하나는 빔) 행이 없다.
    const ObjectHandle both[] = {probe, other};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    CHECK(source.FindKey(FlatPowerRow) == 0);
    setFlat(other, true);
    source.ReadValues();
    REQUIRE(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(source.FindKey(FlatPowerRow) != 0);

    // 비우면 다시 짓기에서 행이 사라진다.
    setFlat(probe, false);
    source.ReadValues();
    REQUIRE(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(source.FindKey(FlatPowerRow) == 0);
    CHECK(source.FindKey(FlatCategory) == 0);
}

} // namespace inspector_instanced_tests_file

#endif
