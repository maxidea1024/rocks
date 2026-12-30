#include <ReflectionTestFixtures/ClassDefaultsFixture.generated.h>
#include <ReflectionTestFixtures/EventFixture.generated.h>
#include <ReflectionTestFixtures/PartialRecordFixture.generated.h>
#include <ReflectionTestFixtures/SubobjectFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/Compiler.h>
#include <Object/ModuleRegistration.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <ObjectSerialization/PartialRecord.h>
#include <ReflectionTestFixtures/StructFixture.generated.h>
#include <TestSupport/NFailAllocator.h>

#include "MapTestSupport.h"

// staged 객체에 부분 Record를 쓰는 일의 시험이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.4절
// PF4a2): 단위 감싸기(MakeUnitRecord — 경로 풀기·wire 확인·Cooked 건너뛰기)와 적용
// (ApplyPartialRecord — 있는 필드·멤버만, 통째 단위, 참조 콜백, 1단계 실패면 대상 무변경, 소유
// 목록·이벤트 거부, Cooked EditorOnly 건너뛰기).
using namespace rocks;
using reflection_fixture::DefaultsCounter;
using reflection_fixture::DefaultsHolder;
using reflection_fixture::DefaultsPoint;
using reflection_fixture::EventPublisher;
using reflection_fixture::PartialHolder;
using reflection_fixture::PartialLink;
using reflection_fixture::StructHolder;
using reflection_fixture::StructLeaf;
using reflection_fixture::StructMiddle;
using reflection_fixture::StructOwner;
using reflection_fixture::SubobjectOwner;

namespace partial_record_tests_file {

using namespace rocks::test::map;

namespace {

// 값을 돌려주는 도우미 안의 확인이다(실패하면 시험 중단).
template <class Value>
void MustAt(const Value& value, int line) noexcept {
    if (!value) {
        char text[] = "partial record test setup failed at line 00000";
        for (int at = 0; at < 5; ++at) {
            text[sizeof(text) - 2 - at] = static_cast<char>('0' + line % 10);
            line /= 10;
        }

        platform::Fatal(text);
    }
}

#define Must(value) MustAt((value), __LINE__)

// 모듈 fixture 전체를 등록한 Registry다.
struct ModuleFixture {
    explicit ModuleFixture(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registry(allocator, types, {0x50415254, 1}) {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            platform::Fatal("fixture registration failed");
        }
    }

    ~ModuleFixture() {
        CHECK(registry.Shutdown(registry.OwnerAccess()));
    }

    TypeLease Lease(TypeId type) noexcept {
        auto lease = types.Acquire(type);
        Must(lease);
        return Move(lease.Value());
    }

    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
};

// 저장 쪽 참조 번호 표다(handle → 번호 i + 1).
struct Numbers {
    explicit Numbers(Allocator& allocator) noexcept : handles(allocator) {
    }

    Array<ObjectHandle> handles;
};

Result<uint32> NumberOf(ObjectHandle target, bool, void* user) noexcept {
    const auto& numbers = *static_cast<Numbers*>(user);
    for (usize index = 0; index < numbers.handles.Size(); ++index) {
        if (numbers.handles[index] == target) {
            return Result<uint32>::Success(static_cast<uint32>(index + 1));
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

// 적용 쪽 번호 → handle 표다(번호 i는 table[i − 1], 밖은 CorruptData). 콜백 호출 수를 센다.
struct Handles {
    explicit Handles(Allocator& allocator) noexcept : table(allocator) {
    }

    Array<ObjectHandle> table;
    usize calls = 0;
    usize weakCalls = 0;
};

Result<ObjectHandle> ResolveIn(uint32 wire, bool weak, void* user) noexcept {
    auto& handles = *static_cast<Handles*>(user);
    ++handles.calls;
    handles.weakCalls += weak ? 1 : 0;
    if (wire == 0 || wire > handles.table.Size()) {
        return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
    }

    return Result<ObjectHandle>::Success(handles.table[wire - 1]);
}

PartialRecordReferences ResolverOf(Handles& handles) noexcept {
    PartialRecordReferences references;
    references.resolve = ResolveIn;
    references.user = &handles;
    return references;
}

// object의 전부 저장 Record다(참조는 numbers 번호).
Array<uint8> RecordOf(Allocator& allocator, ObjectRegistry& registry, ObjectHandle object,
                      Numbers& numbers) noexcept {
    ObjectRecordReferences references;
    references.number = NumberOf;
    references.user = &numbers;
    auto record =
        EncodeObjectRecord(allocator, registry, registry.OwnerAccess(), object, references);
    Must(record);
    return Move(record.Value());
}

// source Record의 단위 path 값을 부분 Record로 감싼다.
Array<uint8> UnitOf(Allocator& allocator, const TypeLease& lease, Span<const uint8> source,
                    Span<const Guid> path) noexcept {
    RecordUnit unit;
    bool found = false;
    Must(FindRecordUnit(allocator, source, path, unit, found));
    Must(found);
    auto made = MakeUnitRecord(allocator, lease, path, unit.wireType, unit.payload, 0);
    Must(made);
    Must(!made.Value().skipped);
    return Move(made.Value().record);
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

Guid HolderField(StringView name) noexcept {
    return SchemaField(TypeOf<DefaultsHolder>(), name).id;
}

Guid PointField(StringView name) noexcept {
    return SchemaField(TypeOf<DefaultsPoint>(), name).id;
}

// 게시된 DefaultsCounter 하나다.
RootRef<DefaultsCounter> NewCounter(ObjectRegistry& registry) noexcept {
    return New<DefaultsCounter>(registry);
}

} // namespace

// 단일 값 필드와 비Atomic struct 멤버 단위: 그 값만 쓰고 같은 struct의 다른 멤버·다른 필드는
// 그대로다. 감싼 Record의 단위는 원본 단위와 같은 byte다.
TEST(PartialRecord_SingleValueAndMember) {
    SystemAllocator allocator;
    {
        ModuleFixture fixture(allocator);
        const TypeLease lease = fixture.Lease(TypeIdOf<DefaultsHolder>());
        auto source = New<DefaultsHolder>(fixture.registry);
        With<DefaultsHolder>(fixture.registry, source.Handle(), [](DefaultsHolder& value) noexcept {
            value.count = 7;
            value.point.y = 9.5f;
            value.point.x = -1;
            value.scale = 4.0f;
        });
        Numbers numbers(allocator);
        const Array<uint8> full = RecordOf(allocator, fixture.registry, source.Handle(), numbers);
        const Guid count[] = {HolderField("count")};
        const Guid pointY[] = {HolderField("point"), PointField("y")};
        const Array<uint8> countUnit = UnitOf(allocator, lease, full.View(), count);
        const Array<uint8> yUnit = UnitOf(allocator, lease, full.View(), pointY);

        // 감싼 Record의 단위 = 원본 단위.
        RecordUnit original;
        RecordUnit wrapped;
        bool found = false;
        REQUIRE(FindRecordUnit(allocator, full.View(), pointY, original, found));
        REQUIRE(FindRecordUnit(allocator, yUnit.View(), pointY, wrapped, found));
        CHECK(found && original.wireType == wrapped.wireType &&
              SameBytes(original.payload, wrapped.payload));

        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        ConstructionContext transaction(fixture.registry, access);
        auto staged = transaction.Create<DefaultsHolder>(TypeIdOf<DefaultsHolder>());
        REQUIRE(staged);
        {
            auto value = transaction.Get<DefaultsHolder>(staged.Value());
            REQUIRE(value);
            value.Value()->point.x = 100;
        }

        Handles handles(allocator);
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(), countUnit.View(),
                                   ResolverOf(handles)));
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(), yUnit.View(),
                                   ResolverOf(handles)));
        CHECK(handles.calls == 0);
        auto committed = transaction.Commit();
        REQUIRE(committed);
        With<DefaultsHolder>(fixture.registry, committed.Value().Handle(),
                             [](DefaultsHolder& value) noexcept {
                                 CHECK(value.count == 7);
                                 CHECK(value.point.y == 9.5f);
                                 CHECK(value.point.x == 100);
                                 CHECK(value.scale == 2.5f);
                             });
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 참조를 담은 Atomic struct는 통째 단위다: 모든 멤버를 쓰고 참조는 콜백 handle이다. 대상 형식이
// 다르면 TypeMismatch이고 대상은 그대로다. Atomic struct 안 멤버 경로는 단위가 아니다.
TEST(PartialRecord_AtomicStructWithReference) {
    SystemAllocator allocator;
    {
        ModuleFixture fixture(allocator);
        const TypeLease lease = fixture.Lease(TypeIdOf<PartialHolder>());
        auto first = NewCounter(fixture.registry);
        auto second = NewCounter(fixture.registry);
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        RootRef<Object> source;
        {
            ConstructionContext transaction(fixture.registry, access);
            auto made = transaction.Create<PartialHolder>(TypeIdOf<PartialHolder>());
            REQUIRE(made);
            auto value = transaction.Get<PartialHolder>(made.Value());
            REQUIRE(value);
            value.Value()->link.weight = 5;
            REQUIRE(
                transaction.SetReference(made.Value(), value.Value()->link.target, first.Handle()));
            auto committed = transaction.Commit();
            REQUIRE(committed);
            source = Move(committed.Value());
        }

        Numbers numbers(allocator);
        REQUIRE(numbers.handles.TryPushBack(first.Handle()));
        const Array<uint8> full = RecordOf(allocator, fixture.registry, source.Handle(), numbers);
        const Guid link[] = {SchemaField(TypeOf<PartialHolder>(), "link").id};
        const Array<uint8> unit = UnitOf(allocator, lease, full.View(), link);
        const Guid inner[] = {link[0], SchemaField(TypeOf<PartialLink>(), "weight").id};
        RecordUnit weight;
        bool found = false;
        REQUIRE(FindRecordUnit(allocator, full.View(), inner, weight, found));
        REQUIRE(found);
        auto split = MakeUnitRecord(allocator, lease, inner, weight.wireType, weight.payload, 0);
        CHECK(!split && split.Error() == ErrorCode::InvalidArgument);

        ConstructionContext transaction(fixture.registry, access);
        auto staged = transaction.Create<PartialHolder>(TypeIdOf<PartialHolder>());
        auto wrong = transaction.Create<PartialHolder>(TypeIdOf<PartialHolder>());
        REQUIRE(staged && wrong);
        {
            auto value = transaction.Get<PartialHolder>(staged.Value());
            REQUIRE(value);
            value.Value()->link.weight = 9;
            value.Value()->plain = 3;
        }

        // 기대 형식(DefaultsCounter)이 아닌 대상.
        Handles mismatched(allocator);
        REQUIRE(mismatched.table.TryPushBack(wrong.Value()));
        auto rejected = ApplyPartialRecord(allocator, transaction, staged.Value(), unit.View(),
                                           ResolverOf(mismatched));
        CHECK(!rejected && rejected.Error() == ErrorCode::TypeMismatch);
        {
            auto value = transaction.Get<PartialHolder>(staged.Value());
            REQUIRE(value);
            CHECK(value.Value()->link.weight == 9);
            CHECK(value.Value()->link.target.Handle() == ObjectHandle{});
        }

        Handles handles(allocator);
        REQUIRE(handles.table.TryPushBack(second.Handle()));
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(), unit.View(),
                                   ResolverOf(handles)));
        CHECK(handles.calls == 1 && handles.weakCalls == 0);
        const ObjectHandle expected = second.Handle();
        const ObjectHandle wrongHandle = wrong.Value();
        const ObjectHandle roots[] = {staged.Value(), wrongHandle};
        RootRef<Object> out[2];
        REQUIRE(transaction.Commit(roots, out));
        With<PartialHolder>(fixture.registry, out[0].Handle(), [&](PartialHolder& value) noexcept {
            CHECK(value.link.weight == 5);
            CHECK(value.link.target.Handle() == expected);
            CHECK(value.plain == 3);
        });
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 배열·Optional·InstancedStruct는 통째 단위다(원소를 합치지 않고 바꾼다 — 비운 Optional도 쓴다).
TEST(PartialRecord_ArrayOptionalInstancedWhole) {
    SystemAllocator allocator;
    {
        ModuleFixture fixture(allocator);
        const TypeLease lease = fixture.Lease(TypeIdOf<DefaultsHolder>());
        auto source = New<DefaultsHolder>(fixture.registry);
        With<DefaultsHolder>(fixture.registry, source.Handle(),
                             [&](DefaultsHolder& value) noexcept {
                                 Must(value.values.TryPushBack(4));
                                 Must(value.values.TryPushBack(5));
                                 value.maybe.Reset();
                                 Must(value.payload.Emplace<DefaultsPoint>(
                                     fixture.types, fixture.registry.ObjectAllocator()));
                                 value.payload.Get<DefaultsPoint>()->x = 6;
                             });
        Numbers numbers(allocator);
        const Array<uint8> full = RecordOf(allocator, fixture.registry, source.Handle(), numbers);
        const Guid values[] = {HolderField("values")};
        const Guid maybe[] = {HolderField("maybe")};
        const Guid payload[] = {HolderField("payload")};
        const Array<uint8> valuesUnit = UnitOf(allocator, lease, full.View(), values);
        const Array<uint8> maybeUnit = UnitOf(allocator, lease, full.View(), maybe);
        const Array<uint8> payloadUnit = UnitOf(allocator, lease, full.View(), payload);

        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        ConstructionContext transaction(fixture.registry, access);
        auto staged = transaction.Create<DefaultsHolder>(TypeIdOf<DefaultsHolder>());
        REQUIRE(staged);
        {
            auto value = transaction.Get<DefaultsHolder>(staged.Value());
            REQUIRE(value);
            REQUIRE(value.Value()->values.TryPushBack(1));
            REQUIRE(value.Value()->values.TryPushBack(2));
            REQUIRE(value.Value()->values.TryPushBack(3));
        }

        Handles handles(allocator);
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(), valuesUnit.View(),
                                   ResolverOf(handles)));
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(), maybeUnit.View(),
                                   ResolverOf(handles)));
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(), payloadUnit.View(),
                                   ResolverOf(handles)));
        auto committed = transaction.Commit();
        REQUIRE(committed);
        With<DefaultsHolder>(
            fixture.registry, committed.Value().Handle(), [](DefaultsHolder& value) noexcept {
                CHECK(value.values.Size() == 2);
                CHECK(value.values.Size() == 2 && value.values[0] == 4 && value.values[1] == 5);
                CHECK(!value.maybe.HasValue());
                const DefaultsPoint* point = value.payload.Get<DefaultsPoint>();
                CHECK(point != nullptr && point->x == 6);
            });
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// Registry 컨테이너(ObjectRefArray)는 통째 단위다: staged 원소를 콜백 handle 목록으로 바꾼다.
TEST(PartialRecord_RegistryContainerWhole) {
    SystemAllocator allocator;
    {
        ModuleFixture fixture(allocator);
        const TypeLease lease = fixture.Lease(TypeIdOf<PartialHolder>());
        auto first = NewCounter(fixture.registry);
        auto second = NewCounter(fixture.registry);
        auto third = NewCounter(fixture.registry);
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        RootRef<Object> source;
        {
            ConstructionContext transaction(fixture.registry, access);
            auto made = transaction.Create<PartialHolder>(TypeIdOf<PartialHolder>());
            REQUIRE(made);
            auto value = transaction.Get<PartialHolder>(made.Value());
            REQUIRE(value);
            const ObjectHandle targets[] = {first.Handle(), second.Handle()};
            REQUIRE(transaction.AssignReferences(made.Value(), value.Value()->items, targets));
            auto committed = transaction.Commit();
            REQUIRE(committed);
            source = Move(committed.Value());
        }

        Numbers numbers(allocator);
        REQUIRE(numbers.handles.TryPushBack(first.Handle()));
        REQUIRE(numbers.handles.TryPushBack(second.Handle()));
        const Array<uint8> full = RecordOf(allocator, fixture.registry, source.Handle(), numbers);
        const Guid items[] = {SchemaField(TypeOf<PartialHolder>(), "items").id};
        const Array<uint8> unit = UnitOf(allocator, lease, full.View(), items);

        ConstructionContext transaction(fixture.registry, access);
        auto staged = transaction.Create<PartialHolder>(TypeIdOf<PartialHolder>());
        REQUIRE(staged);
        {
            auto value = transaction.Get<PartialHolder>(staged.Value());
            REQUIRE(value);
            const ObjectHandle targets[] = {third.Handle()};
            REQUIRE(transaction.AssignReferences(staged.Value(), value.Value()->items, targets));
        }

        // 번호 1 → second, 2 → third(저장의 first·second 자리).
        Handles handles(allocator);
        REQUIRE(handles.table.TryPushBack(second.Handle()));
        REQUIRE(handles.table.TryPushBack(third.Handle()));
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(), unit.View(),
                                   ResolverOf(handles)));
        CHECK(handles.calls == 2);
        const ObjectHandle expected[] = {second.Handle(), third.Handle()};
        auto committed = transaction.Commit();
        REQUIRE(committed);
        With<PartialHolder>(fixture.registry, committed.Value().Handle(),
                            [&](PartialHolder& value) noexcept {
                                REQUIRE(value.items.Size() == 2);
                                CHECK(value.items[0] == expected[0]);
                                CHECK(value.items[1] == expected[1]);
                            });
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 참조 콜백: null wire는 콜백 없이 null, 콜백이 null을 주면 null, 콜백 오류(범위 밖
// CorruptData)는 그 오류로 끝나고 대상은 그대로다. weak 출현은 weak로 묻는다.
TEST(PartialRecord_ReferencesResolved) {
    SystemAllocator allocator;
    {
        ModuleFixture fixture(allocator);
        const TypeLease lease = fixture.Lease(TypeIdOf<DefaultsHolder>());
        auto first = NewCounter(fixture.registry);
        auto second = NewCounter(fixture.registry);
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        RootRef<Object> source;
        RootRef<Object> empty;
        {
            ConstructionContext transaction(fixture.registry, access);
            auto made = transaction.Create<DefaultsHolder>(TypeIdOf<DefaultsHolder>());
            auto blank = transaction.Create<DefaultsHolder>(TypeIdOf<DefaultsHolder>());
            REQUIRE(made && blank);
            auto value = transaction.Get<DefaultsHolder>(made.Value());
            REQUIRE(value);
            value.Value()->count = 7;
            value.Value()->weak = WeakObjectRef<Object>(first.Handle());
            REQUIRE(transaction.SetReference(made.Value(), value.Value()->link, first.Handle()));
            const ObjectHandle roots[] = {made.Value(), blank.Value()};
            RootRef<Object> out[2];
            REQUIRE(transaction.Commit(roots, out));
            source = Move(out[0]);
            empty = Move(out[1]);
        }

        Numbers numbers(allocator);
        REQUIRE(numbers.handles.TryPushBack(first.Handle()));
        const Array<uint8> full = RecordOf(allocator, fixture.registry, source.Handle(), numbers);
        const Array<uint8> blank = RecordOf(allocator, fixture.registry, empty.Handle(), numbers);
        const Guid link[] = {HolderField("link")};
        const Guid weak[] = {HolderField("weak")};
        const Array<uint8> linkUnit = UnitOf(allocator, lease, full.View(), link);
        const Array<uint8> weakUnit = UnitOf(allocator, lease, full.View(), weak);
        const Array<uint8> nullUnit = UnitOf(allocator, lease, blank.View(), link);
        // 파괴 요청한 대상과 다른 Registry의 대상이다.
        auto doomed = NewCounter(fixture.registry);
        REQUIRE(fixture.registry.RequestDestroy(access, doomed.Handle()));
        ObjectRegistry other(allocator, fixture.types, {0x50415254, 2});
        auto foreign = New<DefaultsCounter>(other);

        ConstructionContext transaction(fixture.registry, access);
        auto staged = transaction.Create<DefaultsHolder>(TypeIdOf<DefaultsHolder>());
        auto cleared = transaction.Create<DefaultsHolder>(TypeIdOf<DefaultsHolder>());
        REQUIRE(staged && cleared);
        {
            auto value = transaction.Get<DefaultsHolder>(cleared.Value());
            REQUIRE(value);
            REQUIRE(transaction.SetReference(cleared.Value(), value.Value()->link, first.Handle()));
        }

        // 범위 밖(콜백 CorruptData): 전부 저장 Record 전체가 거부되고 count도 그대로다.
        Handles outside(allocator);
        auto rejected = ApplyPartialRecord(allocator, transaction, staged.Value(), full.View(),
                                           ResolverOf(outside));
        CHECK(!rejected && rejected.Error() == ErrorCode::CorruptData);
        CHECK(outside.calls >= 1);
        {
            auto value = transaction.Get<DefaultsHolder>(staged.Value());
            REQUIRE(value);
            CHECK(value.Value()->count == 42);
            CHECK(value.Value()->link.Handle() == ObjectHandle{});
        }

        Handles handles(allocator);
        REQUIRE(handles.table.TryPushBack(second.Handle()));
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(), linkUnit.View(),
                                   ResolverOf(handles)));
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(), weakUnit.View(),
                                   ResolverOf(handles)));
        CHECK(handles.calls == 2 && handles.weakCalls == 1);

        // null wire는 콜백 없이 null로 덮는다.
        Handles none(allocator);
        REQUIRE(ApplyPartialRecord(allocator, transaction, cleared.Value(), nullUnit.View(),
                                   ResolverOf(none)));
        CHECK(none.calls == 0);

        // 콜백이 null을 주면 null이다.
        Handles nulls(allocator);
        REQUIRE(nulls.table.TryPushBack(ObjectHandle{}));
        auto nullTarget = transaction.Create<DefaultsHolder>(TypeIdOf<DefaultsHolder>());
        REQUIRE(nullTarget);
        REQUIRE(ApplyPartialRecord(allocator, transaction, nullTarget.Value(), linkUnit.View(),
                                   ResolverOf(nulls)));
        CHECK(nulls.calls == 1);

        // 죽은 weak 대상은 null, 죽은 강한 참조 대상은 StaleHandle, 다른 Registry는 weak도
        // WrongContext다.
        auto deadTarget = transaction.Create<DefaultsHolder>(TypeIdOf<DefaultsHolder>());
        REQUIRE(deadTarget);
        {
            auto value = transaction.Get<DefaultsHolder>(deadTarget.Value());
            REQUIRE(value);
            value.Value()->weak = WeakObjectRef<Object>(first.Handle());
        }

        Handles dead(allocator);
        REQUIRE(dead.table.TryPushBack(doomed.Handle()));
        REQUIRE(ApplyPartialRecord(allocator, transaction, deadTarget.Value(), weakUnit.View(),
                                   ResolverOf(dead)));
        auto deadStrong = ApplyPartialRecord(allocator, transaction, deadTarget.Value(),
                                             linkUnit.View(), ResolverOf(dead));
        CHECK(!deadStrong && deadStrong.Error() == ErrorCode::StaleHandle);
        Handles foreignTable(allocator);
        REQUIRE(foreignTable.table.TryPushBack(foreign.Handle()));
        auto foreignWeak = ApplyPartialRecord(allocator, transaction, deadTarget.Value(),
                                              weakUnit.View(), ResolverOf(foreignTable));
        CHECK(!foreignWeak && foreignWeak.Error() == ErrorCode::WrongContext);
        auto foreignStrong = ApplyPartialRecord(allocator, transaction, deadTarget.Value(),
                                                linkUnit.View(), ResolverOf(foreignTable));
        CHECK(!foreignStrong && foreignStrong.Error() == ErrorCode::WrongContext);
        {
            auto value = transaction.Get<DefaultsHolder>(deadTarget.Value());
            REQUIRE(value);
            CHECK(value.Value()->weak.Handle() == ObjectHandle{});
            CHECK(value.Value()->link.Handle() == ObjectHandle{});
        }

        const ObjectHandle expected = second.Handle();
        const ObjectHandle roots[] = {staged.Value(), cleared.Value(), nullTarget.Value(),
                                      deadTarget.Value()};
        RootRef<Object> out[4];
        REQUIRE(transaction.Commit(roots, out));
        With<DefaultsHolder>(fixture.registry, out[0].Handle(),
                             [&](DefaultsHolder& value) noexcept {
                                 CHECK(value.link.Handle() == expected);
                                 CHECK(value.weak.Handle() == expected);
                                 CHECK(value.count == 42);
                             });
        With<DefaultsHolder>(fixture.registry, out[1].Handle(), [](DefaultsHolder& value) noexcept {
            CHECK(value.link.Handle() == ObjectHandle{});
        });
        With<DefaultsHolder>(fixture.registry, out[2].Handle(), [](DefaultsHolder& value) noexcept {
            CHECK(value.link.Handle() == ObjectHandle{});
        });
        foreign = RootRef<DefaultsCounter>();
        CHECK(other.Shutdown(other.OwnerAccess()));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 1단계 실패(값 손상·schema·버전 다름·staged 아님)는 대상을 바꾸지 않고 트랜잭션도 열린 채다.
TEST(PartialRecord_ValidationFailureLeavesTarget) {
    SystemAllocator allocator;
    {
        ModuleFixture fixture(allocator);
        auto source = New<DefaultsHolder>(fixture.registry);
        With<DefaultsHolder>(fixture.registry, source.Handle(),
                             [](DefaultsHolder& value) noexcept { value.count = 7; });
        Numbers numbers(allocator);
        const Array<uint8> full = RecordOf(allocator, fixture.registry, source.Handle(), numbers);
        const Guid count[] = {HolderField("count")};
        RecordUnit countValue;
        bool found = false;
        REQUIRE(FindRecordUnit(allocator, full.View(), count, countValue, found));
        REQUIRE(found);

        const TypeSchema& schema = TypeOf<DefaultsHolder>();
        // count는 맞고 scale payload가 잘린 Record다(count가 먼저).
        RecordBuilder broken(allocator, schema.id, schema.version);
        REQUIRE(broken.AddField(count[0], countValue.wireType, countValue.payload));
        const uint8 half[] = {0, 0};
        REQUIRE(broken.AddField(HolderField("scale"), WireType::F32, half));
        auto brokenRecord = broken.Build();
        REQUIRE(brokenRecord);
        // 버전이 다른 Record다.
        RecordBuilder newer(allocator, schema.id, schema.version + 1);
        REQUIRE(newer.AddField(count[0], countValue.wireType, countValue.payload));
        auto newerRecord = newer.Build();
        REQUIRE(newerRecord);
        // 다른 타입의 Record다.
        auto other = New<PartialHolder>(fixture.registry);
        const Array<uint8> otherRecord =
            RecordOf(allocator, fixture.registry, other.Handle(), numbers);

        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        ConstructionContext transaction(fixture.registry, access);
        auto staged = transaction.Create<DefaultsHolder>(TypeIdOf<DefaultsHolder>());
        REQUIRE(staged);
        Handles handles(allocator);
        auto corrupt = ApplyPartialRecord(allocator, transaction, staged.Value(),
                                          brokenRecord.Value().View(), ResolverOf(handles));
        CHECK(!corrupt && corrupt.Error() == ErrorCode::CorruptData);
        auto version = ApplyPartialRecord(allocator, transaction, staged.Value(),
                                          newerRecord.Value().View(), ResolverOf(handles));
        CHECK(!version && version.Error() == ErrorCode::InvalidArgument);
        auto typed = ApplyPartialRecord(allocator, transaction, staged.Value(), otherRecord.View(),
                                        ResolverOf(handles));
        CHECK(!typed && typed.Error() == ErrorCode::InvalidArgument);
        // 게시된 객체는 staged 쓰기 대상이 아니다.
        auto published = ApplyPartialRecord(allocator, transaction, source.Handle(), full.View(),
                                            ResolverOf(handles));
        CHECK(!published && published.Error() == ErrorCode::StaleHandle);
        // Record 전체 byte 한도.
        PartialRecordOptions small;
        small.limits.maxBytes = 8;
        auto capacity = ApplyPartialRecord(allocator, transaction, staged.Value(), full.View(),
                                           ResolverOf(handles), small);
        CHECK(!capacity && capacity.Error() == ErrorCode::CapacityExceeded);
        PartialRecordReferences missing;
        auto noResolver =
            ApplyPartialRecord(allocator, transaction, staged.Value(), full.View(), missing);
        CHECK(!noResolver && noResolver.Error() == ErrorCode::InvalidArgument);
        CHECK(transaction.CheckOpen());
        {
            auto value = transaction.Get<DefaultsHolder>(staged.Value());
            REQUIRE(value);
            CHECK(value.Value()->count == 42);
            CHECK(value.Value()->scale == 2.5f);
        }

        auto committed = transaction.Commit();
        REQUIRE(committed);
        With<DefaultsHolder>(fixture.registry, source.Handle(),
                             [](DefaultsHolder& value) noexcept { CHECK(value.count == 7); });
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 소유 목록 필드(subobjectListField)·이벤트 필드는 적용·감싸기 모두 InvalidArgument, Transient
// 필드는 적용 Unsupported·감싸기 InvalidArgument다.
TEST(PartialRecord_RejectsOwnedListAndEvent) {
    SystemAllocator allocator;
    {
        ModuleFixture fixture(allocator);
        const TypeSchema& owner = TypeOf<SubobjectOwner>();
        const TypeSchema& publisher = TypeOf<EventPublisher>();
        const TypeSchema& holder = TypeOf<DefaultsHolder>();
        const TypeLease ownerLease = fixture.Lease(owner.id);
        const TypeLease publisherLease = fixture.Lease(publisher.id);
        const TypeLease holderLease = fixture.Lease(holder.id);
        const Guid parts[] = {SchemaField(owner, "parts").id};
        REQUIRE(parts[0] == owner.subobjectListField);
        const Guid changed[] = {SchemaField(publisher, "changed").id};
        const Guid scratch[] = {HolderField("scratch")};

        // 빈 참조 배열·빈 바인딩 목록·int32 payload다.
        ArchiveWriter emptyArray(allocator);
        REQUIRE(emptyArray.WriteU32(static_cast<uint32>(WireType::U32)));
        REQUIRE(emptyArray.WriteU32(0));
        ArchiveWriter emptyList(allocator);
        REQUIRE(emptyList.WriteU32(0));
        ArchiveWriter number(allocator);
        REQUIRE(number.WriteI64(1));

        auto listUnit =
            MakeUnitRecord(allocator, ownerLease, parts, static_cast<uint32>(WireType::ValueArray),
                           emptyArray.View(), 0);
        CHECK(!listUnit && listUnit.Error() == ErrorCode::InvalidArgument);
        auto eventUnit =
            MakeUnitRecord(allocator, publisherLease, changed,
                           static_cast<uint32>(WireType::RecordList), emptyList.View(), 0);
        CHECK(!eventUnit && eventUnit.Error() == ErrorCode::InvalidArgument);
        auto transientUnit = MakeUnitRecord(allocator, holderLease, scratch,
                                            static_cast<uint32>(WireType::I64), number.View(), 0);
        CHECK(!transientUnit && transientUnit.Error() == ErrorCode::InvalidArgument);

        RecordBuilder listRecord(allocator, owner.id, owner.version);
        REQUIRE(listRecord.AddField(parts[0], WireType::ValueArray, emptyArray.View()));
        auto listBytes = listRecord.Build();
        RecordBuilder eventRecord(allocator, publisher.id, publisher.version);
        REQUIRE(eventRecord.AddField(changed[0], WireType::RecordList, emptyList.View()));
        auto eventBytes = eventRecord.Build();
        RecordBuilder transientRecord(allocator, holder.id, holder.version);
        REQUIRE(transientRecord.AddField(scratch[0], WireType::I64, number.View()));
        auto transientBytes = transientRecord.Build();
        REQUIRE(listBytes && eventBytes && transientBytes);

        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        ConstructionContext transaction(fixture.registry, access);
        auto ownerObject = transaction.Create<SubobjectOwner>(owner.id);
        auto publisherObject = transaction.Create<EventPublisher>(publisher.id);
        auto holderObject = transaction.Create<DefaultsHolder>(holder.id);
        REQUIRE(ownerObject && publisherObject && holderObject);
        Handles handles(allocator);
        auto list = ApplyPartialRecord(allocator, transaction, ownerObject.Value(),
                                       listBytes.Value().View(), ResolverOf(handles));
        CHECK(!list && list.Error() == ErrorCode::InvalidArgument);
        auto event = ApplyPartialRecord(allocator, transaction, publisherObject.Value(),
                                        eventBytes.Value().View(), ResolverOf(handles));
        CHECK(!event && event.Error() == ErrorCode::InvalidArgument);
        auto transient = ApplyPartialRecord(allocator, transaction, holderObject.Value(),
                                            transientBytes.Value().View(), ResolverOf(handles));
        CHECK(!transient && transient.Error() == ErrorCode::Unsupported);
        transaction.Rollback();
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 단위 경로 풀기: 없는 필드·멤버 NotFound, 빈 경로·비Atomic struct 끝·struct 아닌 중간 단계
// InvalidArgument, 스키마 wire와 다른 wire TypeMismatch.
TEST(PartialRecord_UnitPathMissingMemberNotFound) {
    SystemAllocator allocator;
    {
        ModuleFixture fixture(allocator);
        const TypeLease lease = fixture.Lease(TypeIdOf<DefaultsHolder>());
        constexpr Guid Gone{0x474f4e4500000001ull, 1};
        ArchiveWriter number(allocator);
        REQUIRE(number.WriteI64(1));
        const uint32 i64 = static_cast<uint32>(WireType::I64);
        const auto make = [&](Span<const Guid> path, uint32 wire) noexcept {
            return MakeUnitRecord(allocator, lease, path, wire, number.View(), 0);
        };

        const Guid missingField[] = {Gone};
        const Guid missingMember[] = {HolderField("point"), Gone};
        const Guid wholeStruct[] = {HolderField("point")};
        const Guid throughValue[] = {HolderField("count"), PointField("x")};
        const Guid count[] = {HolderField("count")};
        auto missing = make(missingField, i64);
        CHECK(!missing && missing.Error() == ErrorCode::NotFound);
        auto member = make(missingMember, i64);
        CHECK(!member && member.Error() == ErrorCode::NotFound);
        auto empty = make({}, i64);
        CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
        auto whole = make(wholeStruct, static_cast<uint32>(WireType::Record));
        CHECK(!whole && whole.Error() == ErrorCode::InvalidArgument);
        auto through = make(throughValue, i64);
        CHECK(!through && through.Error() == ErrorCode::InvalidArgument);
        auto wire = make(count, static_cast<uint32>(WireType::String));
        CHECK(!wire && wire.Error() == ErrorCode::TypeMismatch);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 2단계 할당 실패는 트랜잭션을 OutOfMemory로 고정한다. 1단계 실패는 대상·트랜잭션을 바꾸지
// 않는다. 모든 할당 시도 위치에서 본다.
TEST(PartialRecord_ApplyAllocationFailureFailsTransaction) {
    SystemAllocator allocator;
    {
        test::NFailAllocator failure(allocator);
        ModuleFixture fixture(failure);
        auto source = New<DefaultsHolder>(fixture.registry);
        With<DefaultsHolder>(fixture.registry, source.Handle(),
                             [&](DefaultsHolder& value) noexcept {
                                 value.count = 7;
                                 Must(value.values.TryPushBack(4));
                                 Must(value.values.TryPushBack(5));
                                 Must(value.label.TryAssign("a label long enough to allocate"));
                             });
        Numbers numbers(allocator);
        const Array<uint8> full = RecordOf(allocator, fixture.registry, source.Handle(), numbers);
        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        constexpr uint64 MaxAttempts = 4096;
        bool succeeded = false;
        bool applyFailed = false;
        for (uint64 attempt = 1; attempt < MaxAttempts && !succeeded; ++attempt) {
            ConstructionContext transaction(fixture.registry, access);
            auto staged = transaction.Create<DefaultsHolder>(TypeIdOf<DefaultsHolder>());
            REQUIRE(staged);
            Handles handles(allocator);
            failure.FailOnAttempt(attempt);
            auto applied = ApplyPartialRecord(failure, transaction, staged.Value(), full.View(),
                                              ResolverOf(handles));
            failure.DisableFailure();
            if (applied) {
                succeeded = true;
                transaction.Rollback();
                break;
            }

            CHECK(applied.Error() == ErrorCode::OutOfMemory);
            auto open = transaction.CheckOpen();
            if (!open) {
                applyFailed = true;
                CHECK(open.Error() == ErrorCode::OutOfMemory);
            } else {
                auto value = transaction.Get<DefaultsHolder>(staged.Value());
                REQUIRE(value);
                CHECK(value.Value()->count == 42);
                CHECK(value.Value()->values.IsEmpty());
            }

            transaction.Rollback();
        }

        CHECK(succeeded);
        CHECK(applyFailed);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 부분 Record 안 옛 버전 struct Record는 타입이 등록한 마이그레이션으로 올린다(1단계가 한 번 하고
// 2단계는 기록을 쓴다). 같은 struct의 다른 멤버는 그대로다.
TEST(PartialRecord_MigratesNestedStruct) {
    SystemAllocator allocator;
    {
        ModuleFixture fixture(allocator);
        const TypeSchema& owner = TypeOf<StructOwner>();
        const TypeSchema& holder = TypeOf<StructHolder>();
        const TypeSchema& middle = TypeOf<StructMiddle>();
        const TypeSchema& leaf = TypeOf<StructLeaf>();
        REQUIRE(leaf.version == 2);
        ArchiveWriter count(allocator);
        REQUIRE(count.WriteU32(5));
        RecordBuilder leafRecord(allocator, leaf.id, 1);
        REQUIRE(leafRecord.AddField(SchemaField(leaf, "count").id, WireType::U32, count.View()));
        auto leafBytes = leafRecord.Build();
        REQUIRE(leafBytes);
        RecordBuilder middleRecord(allocator, middle.id, middle.version);
        REQUIRE(middleRecord.AddField(SchemaField(middle, "leaf").id, WireType::Record,
                                      leafBytes.Value().View()));
        auto middleBytes = middleRecord.Build();
        REQUIRE(middleBytes);
        RecordBuilder holderRecord(allocator, holder.id, holder.version);
        REQUIRE(holderRecord.AddField(SchemaField(holder, "middle").id, WireType::Record,
                                      middleBytes.Value().View()));
        auto holderBytes = holderRecord.Build();
        REQUIRE(holderBytes);
        RecordBuilder ownerRecord(allocator, owner.id, owner.version);
        REQUIRE(ownerRecord.AddField(SchemaField(owner, "holder").id, WireType::Record,
                                     holderBytes.Value().View()));
        auto ownerBytes = ownerRecord.Build();
        REQUIRE(ownerBytes);

        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        ConstructionContext transaction(fixture.registry, access);
        auto staged = transaction.Create<StructOwner>(owner.id);
        REQUIRE(staged);
        {
            auto value = transaction.Get<StructOwner>(staged.Value());
            REQUIRE(value);
            value.Value()->holder.middle.offset = 9;
            value.Value()->plain = 4;
        }

        const uint32 before = StructLeaf::migrations;
        Handles handles(allocator);
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(),
                                   ownerBytes.Value().View(), ResolverOf(handles)));
        CHECK(StructLeaf::migrations == before + 1);
        {
            auto value = transaction.Get<StructOwner>(staged.Value());
            REQUIRE(value);
            CHECK(value.Value()->holder.middle.leaf.count == 5);
            CHECK(value.Value()->holder.middle.offset == 9);
            CHECK(value.Value()->plain == 4);
        }

        transaction.Rollback();
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

#if ROCKS_WITH_EDITOR_DATA
// Cooked(skippedFlags에 EditorOnly): EditorOnly 단계의 단위는 skipped, 편집기에서 모은 Record 안
// EditorOnly 필드·struct 멤버는 거부하지 않고 건너뛴다(대상 값 그대로). 전부 저장 Record
// 전체(모든 값 종류)도 적용된다.
TEST(PartialRecord_CookedSkipsEditorOnlyMembers) {
    SystemAllocator allocator;
    {
        ModuleFixture fixture(allocator);
        const TypeLease lease = fixture.Lease(TypeIdOf<DefaultsHolder>());
        auto source = New<DefaultsHolder>(fixture.registry);
        With<DefaultsHolder>(fixture.registry, source.Handle(), [](DefaultsHolder& value) noexcept {
            value.count = 8;
            value.editorValue = 77;
            value.point.note = 55;
            value.point.x = 6;
            value.editorPoint.x = 66;
        });
        Numbers numbers(allocator);
        const Array<uint8> full = RecordOf(allocator, fixture.registry, source.Handle(), numbers);
        const uint32 editorOnly = static_cast<uint32>(FieldFlags::EditorOnly);
        const Guid note[] = {HolderField("point"), PointField("note")};
        const Guid editorValue[] = {HolderField("editorValue")};
        const Guid editorX[] = {HolderField("editorPoint"), PointField("x")};
        const Span<const Guid> paths[] = {Span<const Guid>(note), Span<const Guid>(editorValue),
                                          Span<const Guid>(editorX)};
        for (const Span<const Guid> path : paths) {
            RecordUnit unit;
            bool found = false;
            REQUIRE(FindRecordUnit(allocator, full.View(), path, unit, found));
            REQUIRE(found);
            auto cooked =
                MakeUnitRecord(allocator, lease, path, unit.wireType, unit.payload, editorOnly);
            REQUIRE(cooked);
            CHECK(cooked.Value().skipped && cooked.Value().record.IsEmpty());
            // flags는 건너뛰게 한 플래그를 담는다(호출자가 EditorOnly와 다른 건너뛰기를 가른다).
            CHECK((cooked.Value().flags & editorOnly) != 0);
            auto editor = MakeUnitRecord(allocator, lease, path, unit.wireType, unit.payload, 0);
            REQUIRE(editor);
            CHECK(!editor.Value().skipped);
            CHECK((editor.Value().flags & editorOnly) != 0);
        }

        const ObjectAccessContext access = fixture.registry.OwnerAccess();
        ConstructionContext transaction(fixture.registry, access);
        auto staged = transaction.Create<DefaultsHolder>(TypeIdOf<DefaultsHolder>());
        REQUIRE(staged);
        PartialRecordOptions options;
        options.policy.skippedFlags = editorOnly;
        Handles handles(allocator);
        REQUIRE(ApplyPartialRecord(allocator, transaction, staged.Value(), full.View(),
                                   ResolverOf(handles), options));
        // 제외(excludedFlags)는 거부다.
        PartialRecordOptions excluded;
        excluded.policy.excludedFlags = editorOnly;
        auto rejected = ApplyPartialRecord(allocator, transaction, staged.Value(), full.View(),
                                           ResolverOf(handles), excluded);
        CHECK(!rejected && rejected.Error() == ErrorCode::CorruptData);
        const Guid editorField[] = {HolderField("editorValue")};
        RecordUnit editorUnit;
        bool editorFound = false;
        REQUIRE(FindRecordUnit(allocator, full.View(), editorField, editorUnit, editorFound));
        auto wrappedEditor = MakeUnitRecord(allocator, lease, editorField, editorUnit.wireType,
                                            editorUnit.payload, 0);
        REQUIRE(wrappedEditor);
        auto topExcluded =
            ApplyPartialRecord(allocator, transaction, staged.Value(),
                               wrappedEditor.Value().record.View(), ResolverOf(handles), excluded);
        CHECK(!topExcluded && topExcluded.Error() == ErrorCode::CorruptData);
        auto committed = transaction.Commit();
        REQUIRE(committed);
        With<DefaultsHolder>(fixture.registry, committed.Value().Handle(),
                             [](DefaultsHolder& value) noexcept {
                                 CHECK(value.count == 8);
                                 CHECK(value.point.x == 6);
                                 CHECK(value.editorValue == 11);
                                 CHECK(value.point.note == 4);
                                 CHECK(value.editorPoint.x == 3);
                             });

        // 건너뛴 EditorOnly 참조는 콜백을 부르지 않는다(풀리는 것은 link.target 하나).
        auto counter = NewCounter(fixture.registry);
        RootRef<Object> linked;
        {
            ConstructionContext make(fixture.registry, access);
            auto made = make.Create<PartialHolder>(TypeIdOf<PartialHolder>());
            REQUIRE(made);
            auto value = make.Get<PartialHolder>(made.Value());
            REQUIRE(value);
            REQUIRE(make.SetReference(made.Value(), value.Value()->link.target, counter.Handle()));
            REQUIRE(make.SetReference(made.Value(), value.Value()->editorLink, counter.Handle()));
            auto made2 = make.Commit();
            REQUIRE(made2);
            linked = Move(made2.Value());
        }

        Numbers linkNumbers(allocator);
        REQUIRE(linkNumbers.handles.TryPushBack(counter.Handle()));
        const Array<uint8> linkedRecord =
            RecordOf(allocator, fixture.registry, linked.Handle(), linkNumbers);
        ConstructionContext apply(fixture.registry, access);
        auto target = apply.Create<PartialHolder>(TypeIdOf<PartialHolder>());
        REQUIRE(target);
        Handles counted(allocator);
        REQUIRE(counted.table.TryPushBack(counter.Handle()));
        REQUIRE(ApplyPartialRecord(allocator, apply, target.Value(), linkedRecord.View(),
                                   ResolverOf(counted), options));
        CHECK(counted.calls == 1);
        {
            auto value = apply.Get<PartialHolder>(target.Value());
            REQUIRE(value);
            CHECK(value.Value()->editorLink.Handle() == ObjectHandle{});
            CHECK(value.Value()->link.target.Handle() == counter.Handle());
        }

        apply.Rollback();
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}
#endif

} // namespace partial_record_tests_file

#undef Must
