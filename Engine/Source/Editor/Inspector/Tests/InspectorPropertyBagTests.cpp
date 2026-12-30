#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorValueEditors.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagTypes.h>
#include <WorldTestFixtures/CommandBagFixture.generated.h>

// Inspector PropertyBag 행 시험이다(Docs/Design/ReflectionExtensions.ko.md 28.6절 B9n4b): 필드·
// 배열 원소·Map 값 행은 늘 읽기 전용 값 행이고(자식 없음 — 묶음 편집기는 StateTree 편집 단계), 값
// 칸은 "PropertyBag (n)" 요약(대상마다 배치가 다르면 "Multiple Values"), 검색 글자는 그 원문이다.
// 배열·Map 머리 행은 컨테이너 편집이 된다(넣기·더하기는 빈 묶음, 복제는 복사).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::inspector_test_fixture;

namespace inspector_property_bag_tests_file {

using editor::CommandStatus;
using editor::ContainerOp;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using world_fixture::CommandBagProbeComponent;

namespace {

constexpr StringView BagRow = "CommandBagProbeComponent/Bags/bag";
constexpr StringView BagsRow = "CommandBagProbeComponent/Bags/bags";
constexpr StringView BagRowsRow = "CommandBagProbeComponent/Bags/bagRows";
constexpr StringView ShownBagRow = "CommandBagProbeComponent/Bags/shownBag";
// 시험 서술 id의 위 64비트다(아래는 서술 번호 + 1).
constexpr uint64 BagDescIdHigh = 0x7b1a6e2d4c9f3058ull;
// 복제가 옮기는지 보는 원소 값이다.
constexpr int64 DuplicatedValue = 41;

// bag에 Int32 서술 count개("P0"…)를 더한다(같은 count면 같은 배치다).
Result<void> FillBag(Fixture& fixture, PropertyBag& bag, uint32 count) noexcept {
    Array<PropertyBagPropertyDesc> descs(fixture.allocator);
    for (uint32 index = 0; index < count; ++index) {
        PropertyBagPropertyDesc desc(fixture.allocator);
        desc.id = Guid{BagDescIdHigh, index + 1};
        desc.valueType = PropertyBagPropertyType::Int32;
        char name[] = {'P', static_cast<char>('0' + index), '\0'};
        if (auto named = desc.name.TryAssign(StringView(name)); !named) {
            return named;
        }

        if (auto pushed = descs.TryPushBack(Move(desc)); !pushed) {
            return pushed;
        }
    }

    return bag.AddProperties(fixture.types, fixture.allocator, descs.View());
}

// 대상의 bag 필드를 count개 서술로 채운다.
void SetBag(Fixture& fixture, ObjectHandle target, uint32 count) noexcept {
    auto changed = fixture.world->With<CommandBagProbeComponent>(
        target, [&](CommandBagProbeComponent& value) noexcept -> Result<void> {
            value.bag.Reset();
            return FillBag(fixture, value.bag, count);
        });
    CHECK(changed.IsOk());
}

// 대상의 bags 원소 수와 index 원소의 서술 수다(없으면 −1).
int32 ElementDescCount(Fixture& fixture, ObjectHandle target, usize index,
                       usize* size = nullptr) noexcept {
    int32 count = -1;
    (void)fixture.world->With<CommandBagProbeComponent>(
        target, [&](CommandBagProbeComponent& value) noexcept {
            if (size != nullptr) {
                *size = value.bags.Size();
            }

            if (index < value.bags.Size()) {
                count = static_cast<int32>(value.bags[index].Descs().Size());
            }

            return Result<void>::Success();
        });
    return count;
}

// 대상의 bags index 원소의 "P1" 값이다(없으면 −1).
int64 ElementValue(Fixture& fixture, ObjectHandle target, usize index) noexcept {
    int64 read = -1;
    (void)fixture.world->With<CommandBagProbeComponent>(
        target, [&](CommandBagProbeComponent& value) noexcept {
            if (index < value.bags.Size()) {
                auto got = value.bags[index].GetInt64("P1");
                read = got ? got.Value() : -1;
            }

            return Result<void>::Success();
        });
    return read;
}

void RebuildIfChanged(InspectorSource& source) noexcept {
    if (source.StructureChanged()) {
        CHECK(source.Rebuild().IsOk());
    }
}

// 행 값 칸의 글자다(TextLabel이 아니면 빈 글자).
String CellText(Fixture& fixture, InspectorSource& source, uint64 key) noexcept {
    String text(fixture.allocator);
    auto cell = source.MakeValueElement(Describe(source, key), fixture.allocator);
    CHECK(cell.IsOk());
    auto* label = cell ? ui::ElementCast<ui::TextLabel>(cell.Value().Get()) : nullptr;
    CHECK(label != nullptr);
    if (label != nullptr) {
        CHECK(text.TryAssign(label->GetText()).IsOk());
    }

    return text;
}

} // namespace

// PropertyBag 필드는 값 행이고 자식이 없으며 늘 읽기 전용이다(쓰기·값 읽기 없음). 서술 수와 검색
// 글자는 다시 읽기마다 맞고, DisplayOnly 필드도 같은 행이다.
TEST(InspectorPropertyBag_FieldRow) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandBagProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 bag = source.FindKey(BagRow);
    REQUIRE(bag != 0);
    ui::PropertyGridItem item = Describe(source, bag);
    CHECK(item.kind == ui::PropertyGridItemKind::Property);
    CHECK(item.readOnly && !item.undetermined);
    CHECK(source.Handle(bag).Type().kind == ValueKind::PropertyBag);
    CHECK(source.ChildCount(bag) == 0u);
    CHECK(!source.CanWrite(bag));
    auto empty = source.Handle(bag).PropertyBagCount();
    CHECK(empty.IsOk() && empty.Value() == 0u);
    CHECK(item.valueText == StringView("PropertyBag (0)"));
    FieldValue read(fixture.allocator);
    CHECK(!source.Handle(bag).Read(read).IsOk());

    SetBag(fixture, probe, 2);
    source.ReadValues();
    CHECK(!source.StructureChanged());
    auto filled = source.Handle(bag).PropertyBagCount();
    CHECK(filled.IsOk() && filled.Value() == 2u);
    item = Describe(source, bag);
    CHECK(item.valueText == StringView("PropertyBag (2)"));

    // 읽기 전용이라 복사·붙여넣기·기본값 되돌리기가 모두 막힌다(기본값과 다름은 보인다 — 화살표는
    // 읽기 전용 행에서 숨는다).
    CHECK(item.differsFromDefault && item.readOnly);
    CHECK(!source.CanCopy(bag));
    CHECK(!source.CanPaste(bag));
    const usize undoBefore = fixture.History().UndoCount();
    source.OnResetToDefault(bag);
    source.ReadValues();
    filled = source.Handle(bag).PropertyBagCount();
    CHECK(filled.IsOk() && filled.Value() == 2u);
    CHECK(fixture.History().UndoCount() == undoBefore);

    const uint64 shown = source.FindKey(ShownBagRow);
    REQUIRE(shown != 0);
    CHECK(Describe(source, shown).readOnly);
    CHECK(source.Handle(shown).PropertyBagCount().IsOk());

    // 묶음 행이 아닌 행은 서술 수가 없다.
    CHECK(source.Handle(source.FindKey(BagsRow)).PropertyBagCount().Error() ==
          ErrorCode::Unsupported);
    CHECK(source.Handle(0).PropertyBagCount().Error() == ErrorCode::NotFound);
}

// 값 칸은 읽기 전용 요약 글자다: 서술 수, 대상마다 배치가 다르면 "Multiple Values"(검색 글자
// 없음), 같은 배치면 다시 하나의 요약이다.
TEST(InspectorPropertyBag_ValueCell) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<CommandBagProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<CommandBagProbeComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    InspectorSource source(fixture.allocator);
    InspectorValueEditors editors(fixture.allocator);
    REQUIRE(editor::RegisterDefaultValueEditors(editors).IsOk());
    auto shaper = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(shaper.IsOk());
    source.SetValueEditors(&editors, InspectorUiContext{.shaper = shaper.Value()});

    SetBag(fixture, first, 3);
    const ObjectHandle one[] = {first};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CHECK(CellText(fixture, source, source.FindKey(BagRow)).View() ==
          StringView("PropertyBag (3)"));
    // 값 칸 폭은 글자 칸 폭이다.
    const ui::PropertyGridItem bagItem = Describe(source, source.FindKey(BagRow));
    REQUIRE(bagItem.valueWidth.HasValue());
    CHECK(*bagItem.valueWidth == ui::PropertyGridTextValueWidth);

    // 둘째 대상은 빈 묶음이라 배치가 다르다.
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    uint64 bag = source.FindKey(BagRow);
    ui::PropertyGridItem item = Describe(source, bag);
    CHECK(item.undetermined && item.readOnly);
    CHECK(item.valueText.IsEmpty());
    CHECK(CellText(fixture, source, bag).View() == StringView("Multiple Values"));

    // 서술 수가 다르면 배치도 다르다. 같은 서술이면 같은 배치라 하나의 요약이다.
    SetBag(fixture, second, 1);
    source.ReadValues();
    CHECK(Describe(source, bag).undetermined);
    SetBag(fixture, second, 3);
    source.ReadValues();
    item = Describe(source, bag);
    CHECK(!item.undetermined);
    CHECK(item.valueText == StringView("PropertyBag (3)"));
    CHECK(CellText(fixture, source, bag).View() == StringView("PropertyBag (3)"));
}

// 배열 원소·Map 값 행은 읽기 전용 묶음 값 행이고 머리 행은 컨테이너 편집이 된다: Add·Insert는 빈
// 묶음(기본 값을 만들지 않는다), Duplicate는 원소 복사(서술 그대로), Map Add는 빈 묶음 값이다.
TEST(InspectorPropertyBag_ContainerRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandBagProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 bags = source.FindKey(BagsRow);
    REQUIRE(bags != 0);
    CHECK(!Describe(source, bags).readOnly);
    auto added = source.Handle(bags).EditContainer(ContainerOp::Add);
    REQUIRE(added.IsOk());
    CHECK(added.Value().status == CommandStatus::Success);
    RebuildIfChanged(source);
    REQUIRE(source.ChildCount(bags) == 1u);
    const uint64 element = source.ChildKey(bags, 0);
    const ui::PropertyGridItem elementItem = Describe(source, element);
    CHECK(elementItem.kind == ui::PropertyGridItemKind::ArrayElement);
    CHECK(elementItem.readOnly);
    CHECK(source.ChildCount(element) == 0u);
    CHECK(!source.CanWrite(element));
    CHECK(!source.CanCopy(element));
    CHECK(!source.CanPaste(element));
    CHECK(source.Handle(element).Type().kind == ValueKind::PropertyBag);
    CHECK(ElementDescCount(fixture, probe, 0) == 0);

    // 원소를 채운 뒤 복제는 서술을 그대로 옮긴다(원소 행이 읽기 전용이어도 원소 op는 된다).
    auto filled = fixture.world->With<CommandBagProbeComponent>(
        probe, [&](CommandBagProbeComponent& value) noexcept -> Result<void> {
            if (auto made = FillBag(fixture, value.bags[0], 2); !made) {
                return made;
            }

            return value.bags[0].SetInt64("P1", DuplicatedValue);
        });
    REQUIRE(filled.IsOk());
    source.ReadValues();
    auto count = source.Handle(source.ChildKey(bags, 0)).PropertyBagCount();
    CHECK(count.IsOk() && count.Value() == 2u);
    CHECK(source.CanArrayDuplicate(source.ChildKey(bags, 0)));
    auto duplicated = source.Handle(source.ChildKey(bags, 0)).EditContainer(ContainerOp::Duplicate);
    REQUIRE(duplicated.IsOk());
    CHECK(duplicated.Value().status == CommandStatus::Success);
    RebuildIfChanged(source);
    usize size = 0;
    CHECK(ElementDescCount(fixture, probe, 1, &size) == 2);
    CHECK(size == 2u);
    CHECK(ElementValue(fixture, probe, 1) == DuplicatedValue);
    REQUIRE(source.ChildCount(bags) == 2u);
    count = source.Handle(source.ChildKey(bags, 1)).PropertyBagCount();
    CHECK(count.IsOk() && count.Value() == 2u);

    // Insert는 앞에 빈 묶음을 넣는다.
    auto inserted = source.Handle(source.ChildKey(bags, 0)).EditContainer(ContainerOp::Insert);
    REQUIRE(inserted.IsOk());
    CHECK(inserted.Value().status == CommandStatus::Success);
    RebuildIfChanged(source);
    CHECK(ElementDescCount(fixture, probe, 0, &size) == 0);
    CHECK(size == 3u);
    CHECK(ElementDescCount(fixture, probe, 1) == 2);
    CHECK(ElementValue(fixture, probe, 2) == DuplicatedValue);

    // 지우기는 그 원소를 빼고, undo는 지우기 전으로 돌린다(서술·값 그대로).
    auto deleted = source.Handle(source.ChildKey(bags, 2)).EditContainer(ContainerOp::Delete);
    REQUIRE(deleted.IsOk());
    CHECK(deleted.Value().status == CommandStatus::Success);
    RebuildIfChanged(source);
    CHECK(source.ChildCount(bags) == 2u);
    CHECK(ElementDescCount(fixture, probe, 2) == -1);
    editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    source.ReadValues();
    RebuildIfChanged(source);
    CHECK(source.ChildCount(bags) == 3u);
    CHECK(ElementDescCount(fixture, probe, 2) == 2);
    CHECK(ElementValue(fixture, probe, 2) == DuplicatedValue);

    // Map Add는 기본 키에 빈 묶음 값이다(값 행은 읽기 전용).
    const uint64 rows = source.FindKey(BagRowsRow);
    REQUIRE(rows != 0);
    CHECK(!Describe(source, rows).readOnly);
    auto mapped = source.Handle(rows).EditContainer(ContainerOp::Add);
    REQUIRE(mapped.IsOk());
    CHECK(mapped.Value().status == CommandStatus::Success);
    RebuildIfChanged(source);
    REQUIRE(source.ChildCount(rows) == 1u);
    const uint64 value = source.ChildKey(rows, 0);
    CHECK(Describe(source, value).readOnly);
    CHECK(source.Handle(value).Type().kind == ValueKind::PropertyBag);
    auto mapCount = source.Handle(value).PropertyBagCount();
    CHECK(mapCount.IsOk() && mapCount.Value() == 0u);
    CHECK(Describe(source, value).valueText == StringView("PropertyBag (0)"));
}

} // namespace inspector_property_bag_tests_file

#endif
