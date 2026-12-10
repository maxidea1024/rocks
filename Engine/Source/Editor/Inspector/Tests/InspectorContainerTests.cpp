#include "InspectorTestFixture.h"

#include <WorldTestFixtures/CommandContainerFixture.generated.h>

// Inspector 배열 행 시험이다(Docs/Design/RocksStrata 29장 ST6b3b 세부 3): 머리·원소 행 모양(번호,
// struct 원소 멤버, 정적 배열 고정), handle 컨테이너 op와 원소 수 바뀜 → 다시 짓기, 원소 수가 다른
// 대상(Multiple — 원소 행 없음), 원소 행 상한 뒤 남은 수 행, 격자 hook(바로 다시 짓기)과 가능 판정.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::inspector_test_fixture;

namespace inspector_container_tests_file {

using editor::CommandStatus;
using editor::ContainerOp;
using editor::FieldHandle;
using editor::InspectorMaxElementRows;
using editor::InspectorSource;
using world_fixture::CommandContainerProbeComponent;

namespace {

constexpr StringView NumbersRow = "CommandContainerProbeComponent/Containers/numbers";
constexpr StringView EntriesRow = "CommandContainerProbeComponent/Containers/entries";
constexpr StringView ModesRow = "CommandContainerProbeComponent/Containers/modes";
constexpr StringView FixedRow = "CommandContainerProbeComponent/Containers/fixed";
constexpr StringView ShownOnlyRow = "CommandContainerProbeComponent/Containers/shownOnly";
// 상한 뒤 남은 원소 수 행을 보려고 채우는 원소 수다(상한 + 2).
constexpr uint32 OverflowElements = InspectorMaxElementRows + 2;

usize NumberCount(Fixture& fixture, ObjectHandle probe) noexcept {
    usize count = 0;
    (void)fixture.world->With<CommandContainerProbeComponent>(
        probe, [&](CommandContainerProbeComponent& value) noexcept {
            count = value.numbers.Size();
            return Result<void>::Success();
        });
    return count;
}

// 원소 수 바뀜을 본 원본을 다시 짓는다(보기·격자 hook이 하는 일).
void RebuildIfChanged(InspectorSource& source) noexcept {
    if (source.StructureChanged()) {
        CHECK(source.Rebuild().IsOk());
    }
}

} // namespace

// 머리 handle Add·원소 handle Insert·Duplicate·Delete·Clear가 명령 하나씩이고 원소 수가 바뀌면
// StructureChanged → Rebuild로 원소 행이 맞는다. 원소 행은 번호 이름·원소 값 형식이고 쓰기 제목은
// 컨테이너 이름이다. 상한(3)이면 Insert·Duplicate를 끈다.
TEST(InspectorContainer_ArrayRowsAndOps) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandContainerProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 numbers = source.FindKey(NumbersRow);
    REQUIRE(numbers != 0);
    ui::PropertyGridItem header = Describe(source, numbers);
    CHECK(header.kind == ui::PropertyGridItemKind::ArrayHeader);
    CHECK(header.containerKind == ui::PropertyGridContainerKind::Array);
    CHECK(header.arrayCount == 0u && !header.fixedCount && !header.undetermined);
    CHECK(source.ChildCount(numbers) == 0u);

    // 원소 행 op는 머리에서 받지 않는다.
    CHECK(source.Handle(numbers).EditContainer(ContainerOp::Delete).Error() ==
          ErrorCode::Unsupported);

    auto added = source.Handle(numbers).EditContainer(ContainerOp::Add);
    REQUIRE(added.IsOk());
    CHECK(added.Value().status == CommandStatus::Success);
    CHECK(fixture.History().NextUndoTitle() == StringView("Add Element"));
    CHECK(source.StructureChanged());
    CHECK(source.Rebuild().IsOk());
    CHECK(!source.StructureChanged());
    CHECK(source.FindKey(NumbersRow) == numbers);
    CHECK(Describe(source, numbers).arrayCount == 1u);
    REQUIRE(source.ChildCount(numbers) == 1u);
    const uint64 first = source.ChildKey(numbers, 0);
    const ui::PropertyGridItem element = Describe(source, first);
    CHECK(element.kind == ui::PropertyGridItemKind::ArrayElement);
    CHECK(element.arrayIndex == 0u && element.displayName == StringView("0"));
    CHECK(element.persistId == StringView("CommandContainerProbeComponent/Containers/numbers/0"));
    const FieldHandle handle = source.Handle(first);
    CHECK(handle.Type().kind == ValueKind::Int32);
    CHECK(handle.Field() != nullptr && handle.Field()->value.kind == ValueKind::Array);
    CHECK(source.Handle(first).EditContainer(ContainerOp::Add).Error() == ErrorCode::Unsupported);

    // 원소 값 쓰기는 컨테이너 이름 제목이다.
    FieldValue seven(fixture.allocator);
    seven.kind = ValueKind::Int32;
    seven.signedInteger = 7;
    REQUIRE(handle.Set(seven).IsOk());
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Numbers"));
    FieldValue read(fixture.allocator);
    CHECK(handle.Read(read).IsOk() && read.signedInteger == 7);
    CHECK(!source.StructureChanged());

    REQUIRE(source.Handle(first).EditContainer(ContainerOp::Duplicate).IsOk());
    RebuildIfChanged(source);
    REQUIRE(source.Handle(source.ChildKey(numbers, 0)).EditContainer(ContainerOp::Insert).IsOk());
    RebuildIfChanged(source);
    REQUIRE(source.ChildCount(numbers) == 3u);
    CHECK(NumberCount(fixture, probe) == 3u);
    CHECK(source.Handle(source.ChildKey(numbers, 1)).Read(read).IsOk() && read.signedInteger == 7);
    // 상한 3: 늘리는 메뉴는 꺼진다(지우기는 켜져 있다).
    CHECK(!source.CanArrayInsert(source.ChildKey(numbers, 0)));
    CHECK(!source.CanArrayDuplicate(source.ChildKey(numbers, 0)));

    REQUIRE(source.Handle(source.ChildKey(numbers, 0)).EditContainer(ContainerOp::Delete).IsOk());
    RebuildIfChanged(source);
    CHECK(source.ChildCount(numbers) == 2u);
    CHECK(source.CanArrayInsert(source.ChildKey(numbers, 0)));
    CHECK(source.CanArrayDuplicate(source.ChildKey(numbers, 0)));

    REQUIRE(source.Handle(numbers).EditContainer(ContainerOp::Clear).IsOk());
    CHECK(fixture.History().NextUndoTitle() == StringView("Clear Elements"));
    RebuildIfChanged(source);
    CHECK(source.ChildCount(numbers) == 0u);

    // undo(다른 쪽 편집)도 다시 읽기에서 원소 수 바뀜으로 보인다.
    REQUIRE(fixture.commands
                .Undo({.requestId = 1,
                       .document = fixture.document->Id(),
                       .expectedRevision = editor::AnyRevision,
                       .transactionId = 0,
                       .origin = editor::CommandOrigin::User})
                .IsSuccess());
    source.ReadValues();
    CHECK(source.StructureChanged());
    RebuildIfChanged(source);
    CHECK(source.ChildCount(numbers) == 2u);
}

// struct 원소는 펼침 행(멤버가 자식 — 원소마다 키가 다르다)이고 Duplicate 메뉴는 꺼진다(ST6b3b4).
// 정적 배열은 고정(단추·메뉴 없음 — 구조 op는 PermissionDenied), DisplayOnly 배열은 읽기 전용이다.
TEST(InspectorContainer_StructAndFixedRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandContainerProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 entries = source.FindKey(EntriesRow);
    REQUIRE(entries != 0);
    REQUIRE(source.Handle(entries).EditContainer(ContainerOp::Add).IsOk());
    REQUIRE(source.Handle(entries).EditContainer(ContainerOp::Add).IsOk());
    RebuildIfChanged(source);
    REQUIRE(source.ChildCount(entries) == 2u);
    const uint64 entry = source.ChildKey(entries, 1);
    CHECK(Describe(source, entry).kind == ui::PropertyGridItemKind::ArrayElement);
    CHECK(source.Handle(entry).Type().kind == ValueKind::Struct);
    REQUIRE(source.ChildCount(entry) == 1u);
    const uint64 weight =
        source.FindKey("CommandContainerProbeComponent/Containers/entries/1/weight");
    CHECK(weight == source.ChildKey(entry, 0));
    CHECK(weight != source.ChildKey(source.ChildKey(entries, 0), 0));
    FieldValue read(fixture.allocator);
    CHECK(source.Handle(weight).Read(read).IsOk() && read.signedInteger == 1);
    CHECK(source.CanArrayInsert(entry));
    CHECK(!source.CanArrayDuplicate(entry));

    const uint64 fixed = source.FindKey(FixedRow);
    REQUIRE(fixed != 0);
    const ui::PropertyGridItem fixedHeader = Describe(source, fixed);
    CHECK(fixedHeader.kind == ui::PropertyGridItemKind::ArrayHeader);
    CHECK(fixedHeader.fixedCount && fixedHeader.arrayCount == 2u);
    REQUIRE(source.ChildCount(fixed) == 2u);
    CHECK(Describe(source, source.ChildKey(fixed, 1)).fixedCount);
    CHECK(source.Handle(fixed).EditContainer(ContainerOp::Add).Error() ==
          ErrorCode::PermissionDenied);
    CHECK(!source.CanArrayInsert(source.ChildKey(fixed, 0)));

    const uint64 shown = source.FindKey(ShownOnlyRow);
    REQUIRE(shown != 0);
    CHECK(Describe(source, shown).readOnly);
    CHECK(source.Handle(shown).EditContainer(ContainerOp::Add).Error() ==
          ErrorCode::PermissionDenied);
}

// 대상마다 원소 수가 다르면 머리는 Multiple이고 원소 행이 없다. 격자 hook은 명령 뒤 바로 다시
// 짓는다(같아지면 원소 행이 생긴다).
TEST(InspectorContainer_CountsDifferAndHooks) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<CommandContainerProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<CommandContainerProbeComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    InspectorSource single(fixture.allocator);
    const ObjectHandle one[] = {first};
    REQUIRE(single.SetTargets(fixture.Targets(one)).IsOk());
    REQUIRE(single.Handle(single.FindKey(NumbersRow)).EditContainer(ContainerOp::Add).IsOk());

    InspectorSource source(fixture.allocator);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    const uint64 numbers = source.FindKey(NumbersRow);
    REQUIRE(numbers != 0);
    CHECK(Describe(source, numbers).undetermined);
    CHECK(source.ChildCount(numbers) == 0u);

    // hook: 두 대상 모두 하나씩 늘어 1·2 — 여전히 다르다.
    source.OnArrayAdd(numbers);
    CHECK(!source.StructureChanged());
    CHECK(NumberCount(fixture, first) == 2u && NumberCount(fixture, second) == 1u);
    CHECK(source.ChildCount(numbers) == 0u);

    // hook Clear: 둘 다 0 — 같아져 다시 지었다(원소 0개, Multiple 아님).
    source.OnArrayClear(numbers);
    CHECK(!source.StructureChanged());
    CHECK(!Describe(source, numbers).undetermined);
    source.OnArrayAdd(numbers);
    CHECK(source.ChildCount(numbers) == 1u);
    CHECK(Describe(source, numbers).arrayCount == 1u);
}

// 원소 행은 InspectorMaxElementRows개까지이고 그 뒤는 "{Count} more elements" 읽기 전용 행이다.
TEST(InspectorContainer_MoreElementsRow) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandContainerProbeComponent>();
    REQUIRE(!probe.IsNull());
    REQUIRE(fixture.world
                ->With<CommandContainerProbeComponent>(
                    probe,
                    [&](CommandContainerProbeComponent& value) noexcept {
                        for (uint32 index = 0; index < OverflowElements; ++index) {
                            if (auto pushed = value.modes.TryPushBack(
                                    world_fixture::CommandContainerMode::First);
                                !pushed) {
                                return pushed;
                            }
                        }

                        return Result<void>::Success();
                    })
                .IsOk());

    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 modes = source.FindKey(ModesRow);
    REQUIRE(modes != 0);
    CHECK(Describe(source, modes).arrayCount == OverflowElements);
    REQUIRE(source.ChildCount(modes) == InspectorMaxElementRows + 1);
    const uint64 more = source.ChildKey(modes, InspectorMaxElementRows);
    const ui::PropertyGridItem row = Describe(source, more);
    CHECK(row.kind == ui::PropertyGridItemKind::Property);
    CHECK(row.readOnly);
    CHECK(row.displayName == StringView("2 more elements"));
    CHECK(row.persistId == StringView("CommandContainerProbeComponent/Containers/modes/more"));
    CHECK(source.Handle(source.ChildKey(modes, 0)).Type().kind == ValueKind::Enum);
}

} // namespace inspector_container_tests_file

#endif
