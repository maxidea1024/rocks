#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/BytesFixture.generated.h>
#include <ReflectionTestFixtures/EventFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/WeakObjectRefFixture.generated.h>
#include <Object/ModuleRegistration.h>
#include <ObjectSerialization/ObjectRecord.h>

#include "MapTestSupport.h"

// 참조 번호 다시 쓰기 시험이다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.6절 PF7a1a —
// RewriteRecordReferences·RewriteUnitReferences). 같은 객체를 두 번호 매기기로 encode한 뒤 첫
// Record를 번호 표로 다시 쓰면 둘째 Record와 같은 byte여야 한다(모든 참조 자리를 한 번에 대조한다).
using namespace rocks;
using reflection_fixture::AssignBundle;
using reflection_fixture::AssignHolder;
using reflection_fixture::AssignMixed;
using reflection_fixture::AssignTarget;
using reflection_fixture::BytesHolder;
using reflection_fixture::CallTarget;
using reflection_fixture::EventPublisher;
using reflection_fixture::WeakLink;
using reflection_fixture::WeakNestHolder;
using reflection_fixture::WeakTarget;

namespace object_record_reference_tests_file {

using namespace rocks::test::map;

namespace {

constexpr uint32 Wire(WireType type) noexcept {
    return static_cast<uint32>(type);
}

// 대상 수다(번호 1..TargetCount).
constexpr usize TargetCount = 3;
// 두 번호 매기기의 대상 순서다(첫째 t0 → 1, t1 → 2, t2 → 3, 둘째 t0 → 2, t1 → 3, t2 → 1).
constexpr usize FirstOrder[TargetCount] = {0, 1, 2};
constexpr usize SecondOrder[TargetCount] = {2, 0, 1};

// 모듈 타입 등록과 객체 Registry다(소멸: 객체 → Registry → 등록).
struct Fixture {
    explicit Fixture(Allocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registration(types, allocator_),
          registry(allocator_, types, {0x52455752, 1}), access(registry.OwnerAccess()) {
    }

    ~Fixture() {
        holder = RootRef<AssignHolder>();
        publisher = RootRef<EventPublisher>();
        for (RootRef<AssignTarget>& target : targets) {
            target = RootRef<AssignTarget>();
        }

        listener = RootRef<CallTarget>();
        CHECK(registry.Shutdown(access));
    }

    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        auto made = registry.NewObject<AssignHolder>(access, TypeIdOf<AssignHolder>(), {}, {});
        if (!made) {
            return false;
        }

        holder = Move(made.Value());
        for (RootRef<AssignTarget>& target : targets) {
            auto created =
                registry.NewObject<AssignTarget>(access, TypeIdOf<AssignTarget>(), {}, {});
            if (!created) {
                return false;
            }

            target = Move(created.Value());
        }

        return true;
    }

    ObjectHandle Target(usize index) const noexcept {
        return targets[index].Handle();
    }

    // holder의 모든 참조 자리를 채운다: 단일·ReadOnly·weak 참조, struct 멤버, 정적 배열,
    // StructRefArray 원소 멤버, ObjectRefArray, ObjectRefMap, 중첩 struct 안 참조·컨테이너.
    bool FillHolder() noexcept {
        auto borrowed = registry.Resolve<AssignHolder>(access, holder.Handle());
        if (!borrowed) {
            return false;
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved) {
            return false;
        }

        AssignHolder& value = *resolved.Value();
        const ObjectHandle owner = holder.Handle();
        value.count = 77;
        value.peer = WeakObjectRef<AssignTarget>(Target(1));
        if (!registry.AddElement(access, owner, value.items) ||
            !registry.AddElement(access, owner, value.items) ||
            !registry.AddElement(access, owner, value.bundle.parts)) {
            return false;
        }

        const Result<void> steps[] = {
            registry.SetReference(access, owner, value.next, Target(0)),
            registry.SetReference(access, owner, value.anchorLink, Target(1)),
            registry.SetReference(access, owner, value.mixed.link, Target(2)),
            registry.SetReference(access, owner, value.slots[0], Target(1)),
            registry.SetReference(access, owner, value.slots[1], Target(0)),
            registry.SetElementReference(access, owner, value.items, 0, value.items[0].link,
                                         Target(0)),
            registry.SetElementReference(access, owner, value.items, 1, value.items[1].link,
                                         Target(2)),
            registry.AddReference(access, owner, value.group, Target(0)),
            registry.AddReference(access, owner, value.group, Target(1)),
            registry.AddReference(access, owner, value.group, Target(2)),
            registry.SetMapReference(access, owner, value.named, StringView("a"), Target(2)),
            registry.SetMapReference(access, owner, value.named, StringView("b"), Target(0)),
            registry.SetReference(access, owner, value.bundle.lead, Target(1)),
            registry.AddReference(access, owner, value.bundle.crew, Target(2)),
            registry.SetElementReference(access, owner, value.bundle.parts, 0,
                                         value.bundle.parts[0].link, Target(0))};
        for (const Result<void>& step : steps) {
            if (!step) {
                return false;
            }
        }

        return true;
    }

    Allocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    ObjectAccessContext access;
    RootRef<AssignHolder> holder;
    RootRef<AssignTarget> targets[TargetCount];
    RootRef<EventPublisher> publisher;
    RootRef<CallTarget> listener;
};

// 번호 매기기다(order[i]번째 대상 → 번호 i + 1).
struct Numbering {
    ObjectHandle targets[TargetCount]{};
    const usize* order = nullptr;
};

template <class T>
Numbering NumberingOf(const RootRef<T> (&targets)[TargetCount],
                      const usize (&order)[TargetCount]) noexcept {
    Numbering numbering;
    for (usize index = 0; index < TargetCount; ++index) {
        numbering.targets[index] = targets[index].Handle();
    }

    numbering.order = order;
    return numbering;
}

Result<uint32> NumberOf(ObjectHandle target, bool, void* user) noexcept {
    const Numbering& numbering = *static_cast<const Numbering*>(user);
    for (usize index = 0; index < TargetCount; ++index) {
        if (numbering.targets[numbering.order[index]] == target) {
            return Result<uint32>::Success(static_cast<uint32>(index + 1));
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

Result<Array<uint8>> Encode(Fixture& fixture, ObjectHandle object, const Numbering& numbering,
                            bool events = false) noexcept {
    ObjectRecordReferences references;
    references.number = &NumberOf;
    references.user = const_cast<Numbering*>(&numbering);
    ObjectRecordOptions options;
    options.events = events;
    return EncodeObjectRecord(fixture.allocator, fixture.registry, fixture.access, object,
                              references, options);
}

// 첫 번호(1..3) → 둘째 번호다(SecondOrder의 역). 표 밖 번호는 NotFound다. 부른 수를 센다.
struct Renumber {
    usize calls = 0;
    ErrorCode fail = ErrorCode::None;
};

Result<uint32> RenumberFirstToSecond(uint32 wire, void* user) noexcept {
    Renumber& renumber = *static_cast<Renumber*>(user);
    ++renumber.calls;
    if (renumber.fail != ErrorCode::None) {
        return Result<uint32>::Failure(renumber.fail);
    }

    for (usize index = 0; index < TargetCount; ++index) {
        if (SecondOrder[index] + 1 == wire) {
            return Result<uint32>::Success(static_cast<uint32>(index + 1));
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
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

Guid FieldIdOf(const TypeSchema& schema, const char* name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView(name)) {
            return field.id;
        }
    }

    return Guid{};
}

uint32 U32At(Span<const uint8> payload) noexcept {
    return payload.Size() == sizeof(uint32)
               ? uint32{payload[0]} | (uint32{payload[1]} << 8) | (uint32{payload[2]} << 16) |
                     (uint32{payload[3]} << 24)
               : 0;
}

// Record 머리의 schema Guid·schemaVersion 위치다(Serialization Record.cpp ReadRecordHeader — magic
// 8 byte, 형식 버전 u32 뒤).
constexpr usize HeaderSchemaOffset = 12;
constexpr usize HeaderVersionOffset = 28;

// Record 머리의 schema를 바꾼다(little-endian high·low).
void PutHeaderSchema(Array<uint8>& record, Guid schema) noexcept {
    for (usize index = 0; index < sizeof(uint64); ++index) {
        record[HeaderSchemaOffset + index] = static_cast<uint8>(schema.high >> (8 * index));
        record[HeaderSchemaOffset + sizeof(uint64) + index] =
            static_cast<uint8>(schema.low >> (8 * index));
    }
}

// record에서 path 단위의 사본을 만든다(다시 쓰기는 쓰기 가능한 byte를 받는다).
bool CopyUnit(Allocator& allocator, Span<const uint8> record, Span<const Guid> path, uint32& wire,
              Array<uint8>& out) noexcept {
    RecordUnit unit;
    bool found = false;
    if (!FindRecordUnit(allocator, record, path, unit, found) || !found) {
        return false;
    }

    wire = unit.wireType;
    out.Clear();
    return out.TryAppend(unit.payload).IsOk();
}

} // namespace

// Record 입구: 첫 번호 매기기 Record를 표로 다시 쓰면 둘째 번호 매기기 Record와 같은 byte다(단일·
// ReadOnly·weak 참조, struct 멤버, 정적 배열, StructRefArray 원소, ObjectRefArray, ObjectRefMap 값,
// 중첩 struct 안 참조·컨테이너). 바꾼 수는 null이 아닌 참조 수이고 정수 값은 그대로다. 항등 표는
// 아무것도 바꾸지 않는다.
TEST(ObjectRecord_RewriteReferencesAllPositions) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE(fixture.FillHolder());
        const Numbering first = NumberingOf(fixture.targets, FirstOrder);
        const Numbering second = NumberingOf(fixture.targets, SecondOrder);
        auto before = Encode(fixture, fixture.holder.Handle(), first);
        auto after = Encode(fixture, fixture.holder.Handle(), second);
        REQUIRE(before && after);
        CHECK(!SameBytes(before.Value().View(), after.Value().View()));

        Array<uint8> record(allocator);
        REQUIRE(record.TryAppend(before.Value().View()));
        Renumber renumber;
        auto rewritten = RewriteRecordReferences(allocator, fixture.types,
                                                 Span<uint8>(record.Data(), record.Size()),
                                                 &RenumberFirstToSecond, &renumber);
        REQUIRE(rewritten);
        CHECK(SameBytes(record.View(), after.Value().View()));
        // 참조 16개(peer·next·anchorLink·mixed.link·slots 둘·items 둘·group 셋·named 둘·bundle
        // lead·crew 하나·parts 하나), 모두 번호가 바뀐다(항등인 번호가 없다).
        constexpr usize References = 16;
        CHECK(renumber.calls == References);
        CHECK(rewritten.Value().changed == References);
        CHECK(rewritten.Value().unknownMembers == 0);

        // 둘째 → 둘째 항등 표: map은 불리지만 byte는 그대로다.
        Array<uint8> same(allocator);
        REQUIRE(same.TryAppend(after.Value().View()));
        auto identity = RewriteRecordReferences(
            allocator, fixture.types, Span<uint8>(same.Data(), same.Size()),
            [](uint32 wire, void*) noexcept { return Result<uint32>::Success(wire); }, nullptr);
        REQUIRE(identity);
        CHECK(identity.Value().changed == 0);
        CHECK(SameBytes(same.View(), after.Value().View()));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 이벤트 필드 바인딩 기록의 대상 번호도 바뀐다(events 참 encode — 프리팹 추가 노드 Record).
TEST(ObjectRecord_RewriteReferencesEventBindings) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto publisher =
            fixture.registry.NewObject<EventPublisher>(fixture.access, TypeIdOf<EventPublisher>());
        REQUIRE(publisher);
        fixture.publisher = Move(publisher.Value());
        auto listener = fixture.registry.NewObject<CallTarget>(
            fixture.access, TypeIdOf<CallTarget>(), fixture.publisher.Handle(), "listener");
        REQUIRE(listener);
        fixture.listener = Move(listener.Value());
        auto add = fixture.types.FindFunctionByName(TypeIdOf<CallTarget>(), "Add");
        REQUIRE(add);
        const Guid function = add.Value().Schema().id;
        {
            auto view = fixture.registry.ResolveForWrite<EventPublisher>(
                fixture.access, fixture.publisher.Handle());
            REQUIRE(view);
            REQUIRE(view.Value().Get().Value()->changed.TryBind(
                fixture.registry, fixture.access, fixture.listener.Handle(), function));
        }

        // 대상은 listener 하나다: 첫 매기기 번호 1, 둘째 번호 3(앞에 두 칸).
        struct ListenerNumber {
            ObjectHandle listener;
            uint32 number = 0;
        };

        const auto number = [](ObjectHandle target, bool, void* user) noexcept {
            const ListenerNumber& entry = *static_cast<const ListenerNumber*>(user);
            return target == entry.listener ? Result<uint32>::Success(entry.number)
                                            : Result<uint32>::Failure(ErrorCode::NotFound);
        };
        ListenerNumber one{fixture.listener.Handle(), 1};
        ListenerNumber three{fixture.listener.Handle(), 3};
        ObjectRecordOptions options;
        options.events = true;
        auto before = EncodeObjectRecord(allocator, fixture.registry, fixture.access,
                                         fixture.publisher.Handle(), {number, &one}, options);
        auto after = EncodeObjectRecord(allocator, fixture.registry, fixture.access,
                                        fixture.publisher.Handle(), {number, &three}, options);
        REQUIRE(before && after);
        Array<uint8> record(allocator);
        REQUIRE(record.TryAppend(before.Value().View()));
        auto rewritten = RewriteRecordReferences(
            allocator, fixture.types, Span<uint8>(record.Data(), record.Size()),
            [](uint32 wire, void*) noexcept {
                return Result<uint32>::Success(wire == 1 ? 3u : wire);
            },
            nullptr);
        REQUIRE(rewritten);
        CHECK(rewritten.Value().changed == 1);
        CHECK(SameBytes(record.View(), after.Value().View()));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 강한 참조를 담을 수 없는 자리의 weak 참조(Optional 내부·Map 값 struct·InstancedStruct 내용·그
// 배열·struct 정적 배열)도 번호가 바뀐다. 정수 멤버(slot)는 그대로다.
TEST(ObjectRecord_RewriteReferencesNestedWeak) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        ObjectRegistry& registry = fixture.registry;
        RootRef<WeakTarget> targets[TargetCount];
        for (RootRef<WeakTarget>& target : targets) {
            auto made = registry.NewObject<WeakTarget>(fixture.access, TypeIdOf<WeakTarget>());
            REQUIRE(made);
            target = Move(made.Value());
        }

        auto made = registry.NewObject<WeakNestHolder>(fixture.access, TypeIdOf<WeakNestHolder>());
        REQUIRE(made);
        RootRef<WeakNestHolder> nest = Move(made.Value());
        {
            auto view = registry.ResolveForWrite<WeakNestHolder>(fixture.access, nest.Handle());
            REQUIRE(view);
            WeakNestHolder& value = *view.Value().Get().Value();
            Allocator& objects = registry.ObjectAllocator();
            const auto link = [&targets](usize index) noexcept {
                WeakLink built;
                built.target = WeakObjectRef<WeakTarget>(targets[index].Handle());
                built.slot = static_cast<uint32>(index + 10);
                return built;
            };

            value.maybe.Emplace(link(0));
            Put(value.byKey, MakeString(objects, "a"), link(1));
            Put(value.byKey, MakeString(objects, "b"), link(2));
            REQUIRE(value.boxed.Emplace<WeakLink>(fixture.types, objects));
            *value.boxed.Get<WeakLink>() = link(2);
            REQUIRE(value.boxes.TryEmplaceBack());
            REQUIRE(value.boxes[0].Emplace<WeakLink>(fixture.types, objects));
            *value.boxes[0].Get<WeakLink>() = link(0);
            value.pair[0] = link(1);
            value.pair[1] = link(0);
        }

        const Numbering first = NumberingOf(targets, FirstOrder);
        const Numbering second = NumberingOf(targets, SecondOrder);
        auto before = Encode(fixture, nest.Handle(), first);
        auto after = Encode(fixture, nest.Handle(), second);
        REQUIRE(before && after);
        CHECK(!SameBytes(before.Value().View(), after.Value().View()));
        Array<uint8> record(allocator);
        REQUIRE(record.TryAppend(before.Value().View()));
        Renumber renumber;
        auto rewritten = RewriteRecordReferences(allocator, fixture.types,
                                                 Span<uint8>(record.Data(), record.Size()),
                                                 &RenumberFirstToSecond, &renumber);
        REQUIRE(rewritten);
        // maybe 하나·byKey 둘·boxed 하나·boxes 하나·pair 둘이다.
        constexpr usize References = 7;
        CHECK(rewritten.Value().changed == References);
        CHECK(rewritten.Value().unknownMembers == 0);
        CHECK(SameBytes(record.View(), after.Value().View()));

        // 단위 입구도 같다(InstancedStruct 필드 하나·그 배열).
        auto lease = fixture.types.Acquire(TypeIdOf<WeakNestHolder>());
        REQUIRE(lease);
        const TypeSchema& schema = GeneratedType<WeakNestHolder>::Schema();
        const Guid fields[] = {FieldIdOf(schema, "maybe"), FieldIdOf(schema, "byKey"),
                               FieldIdOf(schema, "boxed"), FieldIdOf(schema, "boxes"),
                               FieldIdOf(schema, "pair")};
        const usize counts[] = {1, 2, 1, 1, 2};
        for (usize index = 0; index < sizeof(fields) / sizeof(fields[0]); ++index) {
            const Span<const Guid> path(&fields[index], 1);
            uint32 wire = 0;
            Array<uint8> unit(allocator);
            REQUIRE(CopyUnit(allocator, before.Value().View(), path, wire, unit));
            uint32 expectedWire = 0;
            Array<uint8> expected(allocator);
            REQUIRE(CopyUnit(allocator, after.Value().View(), path, expectedWire, expected));
            auto single = RewriteUnitReferences(
                allocator, fixture.types, lease.Value(), path, ReferenceUnitSlot::Whole, wire,
                Span<uint8>(unit.Data(), unit.Size()), &RenumberFirstToSecond, &renumber);
            REQUIRE(single);
            CHECK(single.Value().changed == counts[index]);
            CHECK(SameBytes(unit.View(), expected.View()));
        }

        // Map 값 칸 struct 값(길이 없는 WeakLink Record — maybe의 Optional 안 Record를 빌린다).
        constexpr usize OptionalPrefix = 1 + sizeof(uint32);
        uint32 maybeWire = 0;
        Array<uint8> maybeBefore(allocator);
        Array<uint8> maybeAfter(allocator);
        REQUIRE(CopyUnit(allocator, before.Value().View(), Span<const Guid>(&fields[0], 1),
                         maybeWire, maybeBefore));
        REQUIRE(CopyUnit(allocator, after.Value().View(), Span<const Guid>(&fields[0], 1),
                         maybeWire, maybeAfter));
        Array<uint8> mapValue(allocator);
        REQUIRE(mapValue.TryAppend(Span<const uint8>(maybeBefore.Data() + OptionalPrefix,
                                                     maybeBefore.Size() - OptionalPrefix)));
        auto mapped = RewriteUnitReferences(
            allocator, fixture.types, lease.Value(), Span<const Guid>(&fields[1], 1),
            ReferenceUnitSlot::MapValue, Wire(WireType::Record),
            Span<uint8>(mapValue.Data(), mapValue.Size()), &RenumberFirstToSecond, &renumber);
        REQUIRE(mapped);
        CHECK(mapped.Value().changed == 1);
        CHECK(SameBytes(mapValue.View(), Span<const uint8>(maybeAfter.Data() + OptionalPrefix,
                                                           maybeAfter.Size() - OptionalPrefix)));

        // InstancedStruct 내용 헤더의 타입: 등록되지 않았으면 풀 수 없는 자리, 클래스면 손상이다.
        uint32 boxedWire = 0;
        Array<uint8> boxed(allocator);
        REQUIRE(CopyUnit(allocator, before.Value().View(), Span<const Guid>(&fields[2], 1),
                         boxedWire, boxed));
        PutHeaderSchema(boxed, Guid{0x554e5245, 0x47495354});
        auto unregistered = RewriteUnitReferences(
            allocator, fixture.types, lease.Value(), Span<const Guid>(&fields[2], 1),
            ReferenceUnitSlot::Whole, boxedWire, Span<uint8>(boxed.Data(), boxed.Size()),
            &RenumberFirstToSecond, &renumber);
        REQUIRE(unregistered);
        CHECK(unregistered.Value().unknownMembers == 1);
        CHECK(unregistered.Value().changed == 0);
        PutHeaderSchema(boxed, TypeIdOf<WeakTarget>());
        auto classContent = RewriteUnitReferences(
            allocator, fixture.types, lease.Value(), Span<const Guid>(&fields[2], 1),
            ReferenceUnitSlot::Whole, boxedWire, Span<uint8>(boxed.Data(), boxed.Size()),
            &RenumberFirstToSecond, &renumber);
        REQUIRE(!classContent);
        CHECK(classContent.Error() == ErrorCode::CorruptData);

        // 옛 버전 Record: 바깥 헤더 버전만 다르다 — 걷기는 지금 스키마로 하고 그 수를 센다.
        Array<uint8> older(allocator);
        REQUIRE(older.TryAppend(before.Value().View()));
        older[HeaderVersionOffset] = static_cast<uint8>(older[HeaderVersionOffset] + 1);
        auto aged = RewriteRecordReferences(allocator, fixture.types,
                                            Span<uint8>(older.Data(), older.Size()),
                                            &RenumberFirstToSecond, &renumber);
        REQUIRE(aged);
        CHECK(aged.Value().versionMismatches == 1);
        CHECK(aged.Value().changed == References);
        // 바깥 Record 안 참조는 모두 그 버전 아래에서 바뀌었다(안쪽 WeakLink Record도 바깥에
        // 싸였다).
        CHECK(aged.Value().changedInMismatched == References);
        CHECK(rewritten.Value().versionMismatches == 0);
        CHECK(rewritten.Value().changedInMismatched == 0);
        // 버전이 다르지만 항등 표면 바꾼 자리가 없어 위험도 없다.
        Array<uint8> agedSame(allocator);
        REQUIRE(agedSame.TryAppend(older.View()));
        auto agedIdentity = RewriteRecordReferences(
            allocator, fixture.types, Span<uint8>(agedSame.Data(), agedSame.Size()),
            [](uint32 wire, void*) noexcept { return Result<uint32>::Success(wire); }, nullptr);
        REQUIRE(agedIdentity);
        CHECK(agedIdentity.Value().versionMismatches == 1);
        CHECK(agedIdentity.Value().changedInMismatched == 0);

        // map이 0을 돌려주면 null이 된다(다시 걸으면 map을 부르지 않는다).
        Array<uint8> cleared(allocator);
        REQUIRE(cleared.TryAppend(before.Value().View()));
        const auto toNull = [](uint32, void*) noexcept { return Result<uint32>::Success(0u); };
        auto nulled = RewriteRecordReferences(
            allocator, fixture.types, Span<uint8>(cleared.Data(), cleared.Size()), toNull, nullptr);
        REQUIRE(nulled);
        CHECK(nulled.Value().changed == References);
        Renumber counter;
        auto again = RewriteRecordReferences(allocator, fixture.types,
                                             Span<uint8>(cleared.Data(), cleared.Size()),
                                             &RenumberFirstToSecond, &counter);
        REQUIRE(again);
        CHECK(counter.calls == 0 && again.Value().changed == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 참조가 없는 자리: 비어 있는 Optional·InstancedStruct·Map·배열은 아무것도 바꾸지 않고, 바이트
// 배열(Array<uint8>) 안의 U32처럼 보이는 byte는 참조가 아니다(map을 부르지 않는다).
TEST(ObjectRecord_RewriteReferencesSkipsNonReferences) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        ObjectRegistry& registry = fixture.registry;
        auto nest = registry.NewObject<WeakNestHolder>(fixture.access, TypeIdOf<WeakNestHolder>());
        auto bytes = registry.NewObject<BytesHolder>(fixture.access, TypeIdOf<BytesHolder>());
        REQUIRE(nest && bytes);
        {
            auto view =
                registry.ResolveForWrite<BytesHolder>(fixture.access, bytes.Value().Handle());
            REQUIRE(view);
            const uint8 lookalike[] = {1, 0, 0, 0, 2, 0, 0, 0};
            REQUIRE(view.Value().Get().Value()->payload.TryAppend(Span<const uint8>(lookalike)));
        }

        const Numbering first = NumberingOf(fixture.targets, FirstOrder);
        const ObjectHandle objects[] = {nest.Value().Handle(), bytes.Value().Handle()};
        for (const ObjectHandle object : objects) {
            auto encoded = Encode(fixture, object, first);
            REQUIRE(encoded);
            Array<uint8> record(allocator);
            REQUIRE(record.TryAppend(encoded.Value().View()));
            Renumber renumber;
            auto rewritten = RewriteRecordReferences(allocator, fixture.types,
                                                     Span<uint8>(record.Data(), record.Size()),
                                                     &RenumberFirstToSecond, &renumber);
            REQUIRE(rewritten);
            CHECK(renumber.calls == 0);
            CHECK(rewritten.Value().changed == 0);
            CHECK(rewritten.Value().unknownMembers == 0);
            CHECK(SameBytes(record.View(), encoded.Value().View()));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 단위 입구: 최상위 참조·ObjectRefArray·ObjectRefMap·struct 멤버 끝(bundle.lead)·StructRefArray
// 단위가 Record 입구와 같은 결과이고, Map 값 칸(MapValue)은 값 하나를 바꾼다. 정수 단위는 바뀌지
// 않는다.
TEST(ObjectRecord_RewriteReferencesUnitPath) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE(fixture.FillHolder());
        auto lease = fixture.types.Acquire(TypeIdOf<AssignHolder>());
        REQUIRE(lease);
        const Numbering first = NumberingOf(fixture.targets, FirstOrder);
        const Numbering second = NumberingOf(fixture.targets, SecondOrder);
        auto before = Encode(fixture, fixture.holder.Handle(), first);
        auto after = Encode(fixture, fixture.holder.Handle(), second);
        REQUIRE(before && after);

        const TypeSchema& holder = GeneratedType<AssignHolder>::Schema();
        const TypeSchema& bundle = GeneratedType<AssignBundle>::Schema();
        const Guid next = FieldIdOf(holder, "next");
        const Guid group = FieldIdOf(holder, "group");
        const Guid named = FieldIdOf(holder, "named");
        const Guid items = FieldIdOf(holder, "items");
        const Guid slots = FieldIdOf(holder, "slots");
        const Guid count = FieldIdOf(holder, "count");
        const Guid bundleLead[] = {FieldIdOf(holder, "bundle"), FieldIdOf(bundle, "lead")};
        const Guid bundleParts[] = {FieldIdOf(holder, "bundle"), FieldIdOf(bundle, "parts")};
        struct Case {
            Span<const Guid> path;
            usize changed;
        };

        const Case cases[] = {
            {Span<const Guid>(&next, 1), 1},   {Span<const Guid>(&group, 1), 3},
            {Span<const Guid>(&named, 1), 2},  {Span<const Guid>(&items, 1), 2},
            {Span<const Guid>(&slots, 1), 2},  {Span<const Guid>(&count, 1), 0},
            {Span<const Guid>(bundleLead), 1}, {Span<const Guid>(bundleParts), 1}};
        for (const Case& entry : cases) {
            uint32 wire = 0;
            Array<uint8> unit(allocator);
            REQUIRE(CopyUnit(allocator, before.Value().View(), entry.path, wire, unit));
            uint32 expectedWire = 0;
            Array<uint8> expected(allocator);
            REQUIRE(CopyUnit(allocator, after.Value().View(), entry.path, expectedWire, expected));
            Renumber renumber;
            auto rewritten = RewriteUnitReferences(
                allocator, fixture.types, lease.Value(), entry.path, ReferenceUnitSlot::Whole, wire,
                Span<uint8>(unit.Data(), unit.Size()), &RenumberFirstToSecond, &renumber);
            REQUIRE(rewritten);
            CHECK(rewritten.Value().changed == entry.changed);
            CHECK(rewritten.Value().unknownMembers == 0);
            CHECK(wire == expectedWire);
            CHECK(SameBytes(unit.View(), expected.View()));
        }

        // Map 값 칸 하나(U32): 첫 번호 1(t0) → 둘째 번호 2.
        uint8 value[] = {1, 0, 0, 0};
        Renumber renumber;
        auto mapped = RewriteUnitReferences(allocator, fixture.types, lease.Value(),
                                            Span<const Guid>(&named, 1),
                                            ReferenceUnitSlot::MapValue, Wire(WireType::U32),
                                            Span<uint8>(value), &RenumberFirstToSecond, &renumber);
        REQUIRE(mapped);
        CHECK(mapped.Value().changed == 1);
        CHECK(U32At(Span<const uint8>(value)) == 2);
        // null(0)은 map을 부르지 않는다.
        uint8 null[] = {0, 0, 0, 0};
        renumber.calls = 0;
        auto skipped = RewriteUnitReferences(allocator, fixture.types, lease.Value(),
                                             Span<const Guid>(&named, 1),
                                             ReferenceUnitSlot::MapValue, Wire(WireType::U32),
                                             Span<uint8>(null), &RenumberFirstToSecond, &renumber);
        REQUIRE(skipped);
        CHECK(skipped.Value().changed == 0 && renumber.calls == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 오류·풀 수 없는 자리: 지금 스키마에 없는 멤버는 건드리지 않고 unknownMembers로 센다, 스키마와
// 다른 wire TypeMismatch, 잘린 Record CorruptData, map 오류 전파, 등록되지 않은 헤더 타입 NotFound,
// 인자 오류 InvalidArgument, 없는 경로 단계 NotFound, MapValue인데 끝이 Map이 아님 InvalidArgument.
TEST(ObjectRecord_RewriteReferencesUnknownAndMismatch) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE(fixture.FillHolder());
        auto lease = fixture.types.Acquire(TypeIdOf<AssignHolder>());
        REQUIRE(lease);
        const Numbering first = NumberingOf(fixture.targets, FirstOrder);
        auto encoded = Encode(fixture, fixture.holder.Handle(), first);
        REQUIRE(encoded);
        const TypeSchema& holder = GeneratedType<AssignHolder>::Schema();
        const Guid next = FieldIdOf(holder, "next");
        const Guid count = FieldIdOf(holder, "count");
        const Guid named = FieldIdOf(holder, "named");
        const auto identity = [](uint32 wire, void*) noexcept {
            return Result<uint32>::Success(wire);
        };

        // 모르는 멤버: next 필드 ID를 스키마에 없는 ID로 바꾼 Record — 그 참조는 건드리지 않는다.
        Array<uint8> renamed(allocator);
        REQUIRE(renamed.TryAppend(encoded.Value().View()));
        const Guid unknown{0x554e4b4e4f574e00ull, 0x0000000000000001ull};
        uint8 from[sizeof(Guid)];
        uint8 to[sizeof(Guid)];
        for (usize index = 0; index < 8; ++index) {
            from[index] = static_cast<uint8>(next.high >> (8 * index));
            from[8 + index] = static_cast<uint8>(next.low >> (8 * index));
            to[index] = static_cast<uint8>(unknown.high >> (8 * index));
            to[8 + index] = static_cast<uint8>(unknown.low >> (8 * index));
        }

        usize patched = 0;
        for (usize at = 0; at + sizeof(Guid) <= renamed.Size(); ++at) {
            bool match = true;
            for (usize index = 0; index < sizeof(Guid) && match; ++index) {
                match = renamed[at + index] == from[index];
            }

            if (match) {
                for (usize index = 0; index < sizeof(Guid); ++index) {
                    renamed[at + index] = to[index];
                }

                ++patched;
            }
        }

        REQUIRE(patched == 1);
        Renumber renumber;
        auto counted = RewriteRecordReferences(allocator, fixture.types,
                                               Span<uint8>(renamed.Data(), renamed.Size()),
                                               &RenumberFirstToSecond, &renumber);
        REQUIRE(counted);
        CHECK(counted.Value().unknownMembers == 1);
        CHECK(counted.Value().changed == 15);

        // 스키마와 다른 wire: count(I64) 단위를 U32로 넘긴다.
        uint8 four[] = {1, 0, 0, 0};
        auto mismatch = RewriteUnitReferences(
            allocator, fixture.types, lease.Value(), Span<const Guid>(&count, 1),
            ReferenceUnitSlot::Whole, Wire(WireType::U32), Span<uint8>(four), identity, nullptr);
        REQUIRE(!mismatch);
        CHECK(mismatch.Error() == ErrorCode::TypeMismatch);
        auto mapMismatch = RewriteUnitReferences(
            allocator, fixture.types, lease.Value(), Span<const Guid>(&named, 1),
            ReferenceUnitSlot::MapValue, Wire(WireType::U64), Span<uint8>(four), identity, nullptr);
        REQUIRE(!mapMismatch);
        CHECK(mapMismatch.Error() == ErrorCode::TypeMismatch);
        // Map 키 wire도 스키마와 대조한다(키 String → U32로 바꾼 payload).
        uint32 namedWire = 0;
        Array<uint8> namedUnit(allocator);
        REQUIRE(CopyUnit(allocator, encoded.Value().View(), Span<const Guid>(&named, 1), namedWire,
                         namedUnit));
        const uint32 wrongKey = Wire(WireType::U32);
        for (usize index = 0; index < sizeof(uint32); ++index) {
            namedUnit[index] = static_cast<uint8>(wrongKey >> (8 * index));
        }

        auto keyMismatch = RewriteUnitReferences(
            allocator, fixture.types, lease.Value(), Span<const Guid>(&named, 1),
            ReferenceUnitSlot::Whole, namedWire, Span<uint8>(namedUnit.Data(), namedUnit.Size()),
            identity, nullptr);
        REQUIRE(!keyMismatch);
        CHECK(keyMismatch.Error() == ErrorCode::TypeMismatch);

        // 잘린 Record·잘린 단위 값은 CorruptData다.
        Array<uint8> cut(allocator);
        constexpr usize CutBytes = 3;
        REQUIRE(cut.TryAppend(
            Span<const uint8>(encoded.Value().Data(), encoded.Value().Size() - CutBytes)));
        auto truncated = RewriteRecordReferences(
            allocator, fixture.types, Span<uint8>(cut.Data(), cut.Size()), identity, nullptr);
        REQUIRE(!truncated);
        CHECK(truncated.Error() == ErrorCode::CorruptData);
        uint8 three[] = {1, 0, 0};
        auto shortValue = RewriteUnitReferences(
            allocator, fixture.types, lease.Value(), Span<const Guid>(&next, 1),
            ReferenceUnitSlot::Whole, Wire(WireType::U32), Span<uint8>(three), identity, nullptr);
        REQUIRE(!shortValue);
        CHECK(shortValue.Error() == ErrorCode::CorruptData);

        // map 오류는 그대로 돌아온다.
        Array<uint8> again(allocator);
        REQUIRE(again.TryAppend(encoded.Value().View()));
        Renumber failing;
        failing.fail = ErrorCode::Overflow;
        auto propagated = RewriteRecordReferences(allocator, fixture.types,
                                                  Span<uint8>(again.Data(), again.Size()),
                                                  &RenumberFirstToSecond, &failing);
        REQUIRE(!propagated);
        CHECK(propagated.Error() == ErrorCode::Overflow);
        // 실패하면 버퍼는 그대로다(바꿀 자리는 걷기가 끝난 뒤 한 번에 쓴다).
        CHECK(SameBytes(again.View(), encoded.Value().View()));
        Renumber late;
        const auto failSecond = [](uint32 wire, void* user) noexcept {
            Renumber& counter = *static_cast<Renumber*>(user);
            return ++counter.calls >= 2 ? Result<uint32>::Failure(ErrorCode::Overflow)
                                        : Result<uint32>::Success(wire + 1);
        };
        auto partial = RewriteRecordReferences(
            allocator, fixture.types, Span<uint8>(again.Data(), again.Size()), failSecond, &late);
        REQUIRE(!partial);
        CHECK(late.calls == 2);
        CHECK(SameBytes(again.View(), encoded.Value().View()));

        // 등록되지 않은 헤더 타입은 NotFound다(헤더 schema를 모르는 ID로 바꾼다 — 헤더 앞 Guid).
        Array<uint8> stranger(allocator);
        REQUIRE(stranger.TryAppend(encoded.Value().View()));
        const Guid holderType = TypeIdOf<AssignHolder>();
        usize headerPatched = 0;
        for (usize at = 0; at + sizeof(Guid) <= stranger.Size() && headerPatched == 0; ++at) {
            bool match = true;
            for (usize index = 0; index < 8 && match; ++index) {
                match =
                    stranger[at + index] == static_cast<uint8>(holderType.high >> (8 * index)) &&
                    stranger[at + 8 + index] == static_cast<uint8>(holderType.low >> (8 * index));
            }

            if (match) {
                stranger[at] = static_cast<uint8>(stranger[at] ^ 0x5a);
                ++headerPatched;
            }
        }

        REQUIRE(headerPatched == 1);
        auto missingType = RewriteRecordReferences(allocator, fixture.types,
                                                   Span<uint8>(stranger.Data(), stranger.Size()),
                                                   identity, nullptr);
        REQUIRE(!missingType);
        CHECK(missingType.Error() == ErrorCode::NotFound);

        // 인자 오류와 경로 오류다.
        Array<uint8> plain(allocator);
        REQUIRE(plain.TryAppend(encoded.Value().View()));
        CHECK(RewriteRecordReferences(allocator, fixture.types,
                                      Span<uint8>(plain.Data(), plain.Size()), nullptr, nullptr)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(RewriteUnitReferences(allocator, fixture.types, lease.Value(), Span<const Guid>(),
                                    ReferenceUnitSlot::Whole, Wire(WireType::U32),
                                    Span<uint8>(four), identity, nullptr)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(RewriteUnitReferences(allocator, fixture.types, lease.Value(),
                                    Span<const Guid>(&unknown, 1), ReferenceUnitSlot::Whole,
                                    Wire(WireType::U32), Span<uint8>(four), identity, nullptr)
                  .Error() == ErrorCode::NotFound);
        CHECK(RewriteUnitReferences(allocator, fixture.types, lease.Value(),
                                    Span<const Guid>(&next, 1), ReferenceUnitSlot::MapValue,
                                    Wire(WireType::U32), Span<uint8>(four), identity, nullptr)
                  .Error() == ErrorCode::InvalidArgument);
        // 중간 단계가 struct가 아니다(count 아래로 내려간다).
        const Guid throughCount[] = {count, next};
        CHECK(RewriteUnitReferences(allocator, fixture.types, lease.Value(),
                                    Span<const Guid>(throughCount), ReferenceUnitSlot::Whole,
                                    Wire(WireType::U32), Span<uint8>(four), identity, nullptr)
                  .Error() == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

namespace {

// ScanWireNumbers가 넘긴 값의 집계다(1..TargetCount는 값마다, 그 밖은 합쳐 센다).
struct Tally {
    usize byNumber[TargetCount + 1]{};
    usize other = 0;
    ErrorCode fail = ErrorCode::None;
};

Result<void> CountNumber(uint32 value, void* user) noexcept {
    Tally& tally = *static_cast<Tally*>(user);
    if (tally.fail != ErrorCode::None) {
        return Result<void>::Failure(tally.fail);
    }

    if (value <= TargetCount) {
        ++tally.byNumber[value];
    } else {
        ++tally.other;
    }

    return Result<void>::Success();
}

} // namespace

// 스키마 없는 번호 걷기(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.17절): Record 전체의 0이 아닌
// U32 자리(참조 16개 — 번호별 수까지)를 찾고 정수(I64)·문자열·Set·ClassRef는 넘긴다. 단위
// 값(ValueArray· Map 값·정적 배열)과 Optional·Map 값 struct·InstancedStruct 안의 U32(정수 slot
// 포함)도 찾는다.
TEST(ObjectRecord_ScanWireNumbersAllPositions) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE(fixture.FillHolder());
        const Numbering first = NumberingOf(fixture.targets, FirstOrder);
        auto encoded = Encode(fixture, fixture.holder.Handle(), first);
        REQUIRE(encoded);
        Tally tally;
        auto scanned = ScanWireNumbers(allocator, Wire(WireType::Record), encoded.Value().View(),
                                       &CountNumber, &tally);
        REQUIRE(scanned);
        // t0(번호 1): next·slots[1]·items[0]·group·named b·parts[0], t1(2): peer·anchorLink·
        // slots[0]·group·lead, t2(3): mixed.link·items[1]·group·named a·crew.
        constexpr usize References = 16;
        CHECK(scanned.Value().numbers == References);
        CHECK(scanned.Value().opaque == 0);
        CHECK(tally.byNumber[1] == 6);
        CHECK(tally.byNumber[2] == 5);
        CHECK(tally.byNumber[3] == 5);
        CHECK(tally.other == 0);

        // 단위 값: ObjectRefArray(ValueArray U32) 셋, ObjectRefMap(Map 값 U32) 둘, 정적 배열 둘,
        // 정수 단위는 없다.
        const TypeSchema& holder = GeneratedType<AssignHolder>::Schema();
        const Guid group = FieldIdOf(holder, "group");
        const Guid named = FieldIdOf(holder, "named");
        const Guid slots = FieldIdOf(holder, "slots");
        const Guid count = FieldIdOf(holder, "count");
        const Guid units[] = {group, named, slots, count};
        const usize expected[] = {3, 2, 2, 0};
        for (usize index = 0; index < sizeof(units) / sizeof(units[0]); ++index) {
            uint32 wire = 0;
            Array<uint8> unit(allocator);
            REQUIRE(CopyUnit(allocator, encoded.Value().View(), Span<const Guid>(&units[index], 1),
                             wire, unit));
            Tally single;
            auto unitScan = ScanWireNumbers(allocator, wire, unit.View(), &CountNumber, &single);
            REQUIRE(unitScan);
            CHECK(unitScan.Value().numbers == expected[index]);
            CHECK(unitScan.Value().opaque == 0);
        }

        // Optional·Map 값 struct·InstancedStruct·그 배열·struct 정적 배열 안의 weak 참조 7개와 정수
        // slot(U32 — 참조와 가를 수 없다) 7개다.
        ObjectRegistry& registry = fixture.registry;
        RootRef<WeakTarget> targets[TargetCount];
        for (RootRef<WeakTarget>& target : targets) {
            auto made = registry.NewObject<WeakTarget>(fixture.access, TypeIdOf<WeakTarget>());
            REQUIRE(made);
            target = Move(made.Value());
        }

        auto made = registry.NewObject<WeakNestHolder>(fixture.access, TypeIdOf<WeakNestHolder>());
        REQUIRE(made);
        RootRef<WeakNestHolder> nest = Move(made.Value());
        constexpr uint32 SlotBase = 10;
        {
            auto view = registry.ResolveForWrite<WeakNestHolder>(fixture.access, nest.Handle());
            REQUIRE(view);
            WeakNestHolder& value = *view.Value().Get().Value();
            Allocator& objects = registry.ObjectAllocator();
            const auto link = [&targets](usize index) noexcept {
                WeakLink built;
                built.target = WeakObjectRef<WeakTarget>(targets[index].Handle());
                built.slot = static_cast<uint32>(index + SlotBase);
                return built;
            };

            value.maybe.Emplace(link(0));
            Put(value.byKey, MakeString(objects, "a"), link(1));
            Put(value.byKey, MakeString(objects, "b"), link(2));
            REQUIRE(value.boxed.Emplace<WeakLink>(fixture.types, objects));
            *value.boxed.Get<WeakLink>() = link(2);
            REQUIRE(value.boxes.TryEmplaceBack());
            REQUIRE(value.boxes[0].Emplace<WeakLink>(fixture.types, objects));
            *value.boxes[0].Get<WeakLink>() = link(0);
            value.pair[0] = link(1);
            value.pair[1] = link(0);
        }

        auto nested = Encode(fixture, nest.Handle(), NumberingOf(targets, FirstOrder));
        REQUIRE(nested);
        Tally deep;
        auto deepScan = ScanWireNumbers(allocator, Wire(WireType::Record), nested.Value().View(),
                                        &CountNumber, &deep);
        REQUIRE(deepScan);
        constexpr usize Links = 7;
        CHECK(deepScan.Value().numbers == 2 * Links);
        CHECK(deep.byNumber[1] + deep.byNumber[2] + deep.byNumber[3] == Links);
        CHECK(deep.other == Links);
        CHECK(deepScan.Value().opaque == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 걸을 수 없는 자리와 오류: Bytes 블록·모르는 wire tag는 opaque로 세고(안의 U32처럼 보이는 byte는
// 넘기지 않는다), 빈 InstancedStruct·null 참조(0)는 아무것도 넘기지 않는다. visit null
// InvalidArgument, 잘린 Record·짧은 U32 CorruptData, visit 오류는 그대로다.
TEST(ObjectRecord_ScanWireNumbersOpaqueAndErrors) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        auto bytes =
            fixture.registry.NewObject<BytesHolder>(fixture.access, TypeIdOf<BytesHolder>());
        REQUIRE(bytes);
        {
            auto view = fixture.registry.ResolveForWrite<BytesHolder>(fixture.access,
                                                                      bytes.Value().Handle());
            REQUIRE(view);
            const uint8 lookalike[] = {1, 0, 0, 0, 2, 0, 0, 0};
            REQUIRE(view.Value().Get().Value()->payload.TryAppend(Span<const uint8>(lookalike)));
        }

        const Numbering first = NumberingOf(fixture.targets, FirstOrder);
        auto encoded = Encode(fixture, bytes.Value().Handle(), first);
        REQUIRE(encoded);
        Tally tally;
        auto scanned = ScanWireNumbers(allocator, Wire(WireType::Record), encoded.Value().View(),
                                       &CountNumber, &tally);
        REQUIRE(scanned);
        CHECK(scanned.Value().numbers == 0);
        CHECK(scanned.Value().opaque >= 1);

        constexpr uint32 UnknownWire = 0x7f;
        const uint8 four[] = {1, 0, 0, 0};
        auto unknown =
            ScanWireNumbers(allocator, UnknownWire, Span<const uint8>(four), &CountNumber, &tally);
        REQUIRE(unknown);
        CHECK(unknown.Value().opaque == 1 && unknown.Value().numbers == 0);
        auto empty = ScanWireNumbers(allocator, Wire(WireType::InstancedStruct),
                                     Span<const uint8>(), &CountNumber, &tally);
        REQUIRE(empty);
        CHECK(empty.Value().numbers == 0 && empty.Value().opaque == 0);
        const uint8 null[] = {0, 0, 0, 0};
        auto nulled = ScanWireNumbers(allocator, Wire(WireType::U32), Span<const uint8>(null),
                                      &CountNumber, &tally);
        REQUIRE(nulled);
        CHECK(nulled.Value().numbers == 0);

        CHECK(ScanWireNumbers(allocator, Wire(WireType::U32), Span<const uint8>(four), nullptr,
                              nullptr)
                  .Error() == ErrorCode::InvalidArgument);
        const uint8 three[] = {1, 0, 0};
        CHECK(ScanWireNumbers(allocator, Wire(WireType::U32), Span<const uint8>(three),
                              &CountNumber, &tally)
                  .Error() == ErrorCode::CorruptData);
        REQUIRE(fixture.FillHolder());
        auto holder = Encode(fixture, fixture.holder.Handle(), first);
        REQUIRE(holder);
        constexpr usize CutBytes = 3;
        CHECK(ScanWireNumbers(
                  allocator, Wire(WireType::Record),
                  Span<const uint8>(holder.Value().Data(), holder.Value().Size() - CutBytes),
                  &CountNumber, &tally)
                  .Error() == ErrorCode::CorruptData);
        Tally failing;
        failing.fail = ErrorCode::Overflow;
        CHECK(ScanWireNumbers(allocator, Wire(WireType::Record), holder.Value().View(),
                              &CountNumber, &failing)
                  .Error() == ErrorCode::Overflow);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

namespace {

// 자리 걷기가 본 자리 하나의 사본이다.
struct SeenSlot {
    uint32 number = 0;
    PathStep steps[MaxPropertyPathSteps]{};
    usize count = 0;
    bool weak = false;
    bool addressable = false;
};

// 자리 걷기 기록이다(fail이면 첫 자리에서 그 오류를 돌려준다).
struct SlotLog {
    static constexpr usize Capacity = 32;
    SeenSlot slots[Capacity]{};
    usize size = 0;
    ErrorCode fail = ErrorCode::None;
};

Result<void> RecordSlot(const ReferenceSlotInfo& slot, void* user) noexcept {
    SlotLog& log = *static_cast<SlotLog*>(user);
    if (log.fail != ErrorCode::None) {
        return Result<void>::Failure(log.fail);
    }

    if (log.size == SlotLog::Capacity || slot.path.Size() > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    SeenSlot& seen = log.slots[log.size++];
    seen.number = slot.number;
    seen.count = slot.path.Size();
    for (usize index = 0; index < slot.path.Size(); ++index) {
        seen.steps[index] = slot.path[index];
    }

    seen.weak = slot.weak;
    seen.addressable = slot.addressable;
    return Result<void>::Success();
}

// 기대 단계다(index < 0이면 Index selector 없음).
struct WantStep {
    Guid field;
    int32 index = -1;
};

bool SameSteps(const SeenSlot& seen, Span<const WantStep> want) noexcept {
    if (seen.count != want.Size()) {
        return false;
    }

    for (usize index = 0; index < want.Size(); ++index) {
        const PathStep& step = seen.steps[index];
        const bool indexed = want[index].index >= 0;
        if (!(step.fieldId == want[index].field) ||
            (step.selector == PathSelector::Index) != indexed ||
            (indexed && step.index != static_cast<uint32>(want[index].index))) {
            return false;
        }
    }

    return true;
}

// want 경로의 자리를 찾는다(없으면 null).
const SeenSlot* FindSeen(const SlotLog& log, Span<const WantStep> want) noexcept {
    for (usize index = 0; index < log.size; ++index) {
        if (SameSteps(log.slots[index], want)) {
            return &log.slots[index];
        }
    }

    return nullptr;
}

// 자리 하나가 번호·weak·addressable과 함께 있는지다.
bool HasSlot(const SlotLog& log, Span<const WantStep> want, uint32 number, bool weak,
             bool addressable) noexcept {
    const SeenSlot* seen = FindSeen(log, want);
    return seen != nullptr && seen->number == number && seen->weak == weak &&
           seen->addressable == addressable;
}

} // namespace

// Record 입구 자리 걷기: 참조 자리마다 번호·필드 경로(struct 멤버, 배열 원소 Index)·weak을 내고
// byte는 그대로다. Map 값 자리는 addressable이 거짓이다(첫 매기기 — t0 1, t1 2, t2 3).
TEST(ObjectRecord_VisitRecordReferenceSlotsWalksRecord) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE(fixture.FillHolder());
        const Numbering first = NumberingOf(fixture.targets, FirstOrder);
        auto record = Encode(fixture, fixture.holder.Handle(), first);
        REQUIRE(record);
        Array<uint8> copy(allocator);
        REQUIRE(copy.TryAppend(record.Value().View()));
        SlotLog log;
        auto visited =
            VisitRecordReferenceSlots(allocator, fixture.types, copy.View(), &RecordSlot, &log);
        REQUIRE(visited);
        CHECK(visited.Value().changed == 0);
        CHECK(visited.Value().unknownMembers == 0);
        CHECK(SameBytes(copy.View(), record.Value().View()));
        // RewriteReferencesAllPositions와 같은 16자리다.
        constexpr usize References = 16;
        CHECK(log.size == References);

        const TypeSchema& holder = GeneratedType<AssignHolder>::Schema();
        const TypeSchema& bundle = GeneratedType<AssignBundle>::Schema();
        const TypeSchema& mixed = GeneratedType<AssignMixed>::Schema();
        const Guid link = FieldIdOf(mixed, "link");
        const WantStep next[] = {{FieldIdOf(holder, "next")}};
        const WantStep peer[] = {{FieldIdOf(holder, "peer")}};
        const WantStep mixedLink[] = {{FieldIdOf(holder, "mixed")}, {link}};
        const WantStep slot1[] = {{FieldIdOf(holder, "slots"), 1}};
        const WantStep item1[] = {{FieldIdOf(holder, "items"), 1}, {link}};
        const WantStep group2[] = {{FieldIdOf(holder, "group"), 2}};
        const WantStep lead[] = {{FieldIdOf(holder, "bundle")}, {FieldIdOf(bundle, "lead")}};
        const WantStep crew0[] = {{FieldIdOf(holder, "bundle")}, {FieldIdOf(bundle, "crew"), 0}};
        const WantStep part0[] = {
            {FieldIdOf(holder, "bundle")}, {FieldIdOf(bundle, "parts"), 0}, {link}};
        CHECK(HasSlot(log, Span<const WantStep>(next), 1, false, true));
        CHECK(HasSlot(log, Span<const WantStep>(peer), 2, true, true));
        CHECK(HasSlot(log, Span<const WantStep>(mixedLink), 3, false, true));
        CHECK(HasSlot(log, Span<const WantStep>(slot1), 1, false, true));
        CHECK(HasSlot(log, Span<const WantStep>(item1), 3, false, true));
        CHECK(HasSlot(log, Span<const WantStep>(group2), 3, false, true));
        CHECK(HasSlot(log, Span<const WantStep>(lead), 2, false, true));
        CHECK(HasSlot(log, Span<const WantStep>(crew0), 3, false, true));
        CHECK(HasSlot(log, Span<const WantStep>(part0), 1, false, true));

        // named(Map 값 둘 — a t2, b t0)는 단계가 named 하나이고 addressable이 거짓이다.
        const WantStep named[] = {{FieldIdOf(holder, "named")}};
        usize mapSlots = 0;
        for (usize index = 0; index < log.size; ++index) {
            if (SameSteps(log.slots[index], Span<const WantStep>(named))) {
                ++mapSlots;
                CHECK(!log.slots[index].addressable);
            } else {
                CHECK(log.slots[index].addressable);
            }
        }

        CHECK(mapSlots == 2);

        // visit null은 InvalidArgument, visit 오류는 그대로다.
        CHECK(VisitRecordReferenceSlots(allocator, fixture.types, copy.View(), nullptr, nullptr)
                  .Error() == ErrorCode::InvalidArgument);
        SlotLog failing;
        failing.fail = ErrorCode::Overflow;
        CHECK(
            VisitRecordReferenceSlots(allocator, fixture.types, copy.View(), &RecordSlot, &failing)
                .Error() == ErrorCode::Overflow);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 단위 입구 자리 걷기: 경로는 단위 경로부터 시작한다(struct 멤버 단위·struct 통째 단위). MapValue
// 단위의 자리는 addressable이 거짓이다.
TEST(ObjectRecord_VisitUnitReferenceSlotsReportsPaths) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        REQUIRE(fixture.FillHolder());
        auto lease = fixture.types.Acquire(TypeIdOf<AssignHolder>());
        REQUIRE(lease);
        const Numbering first = NumberingOf(fixture.targets, FirstOrder);
        auto record = Encode(fixture, fixture.holder.Handle(), first);
        REQUIRE(record);

        const TypeSchema& holder = GeneratedType<AssignHolder>::Schema();
        const TypeSchema& bundle = GeneratedType<AssignBundle>::Schema();
        const Guid link = FieldIdOf(GeneratedType<AssignMixed>::Schema(), "link");
        const Guid bundleField = FieldIdOf(holder, "bundle");
        const Guid leadField = FieldIdOf(bundle, "lead");

        // bundle 통째: lead·crew[0]·parts[0].link 셋이다.
        {
            uint32 wire = 0;
            Array<uint8> unit(allocator);
            REQUIRE(CopyUnit(allocator, record.Value().View(), Span<const Guid>(&bundleField, 1),
                             wire, unit));
            SlotLog log;
            auto visited = VisitUnitReferenceSlots(
                allocator, fixture.types, lease.Value(), Span<const Guid>(&bundleField, 1),
                ReferenceUnitSlot::Whole, wire, unit.View(), &RecordSlot, &log);
            REQUIRE(visited);
            CHECK(log.size == 3);
            const WantStep lead[] = {{bundleField}, {leadField}};
            const WantStep crew0[] = {{bundleField}, {FieldIdOf(bundle, "crew"), 0}};
            const WantStep part0[] = {{bundleField}, {FieldIdOf(bundle, "parts"), 0}, {link}};
            CHECK(HasSlot(log, Span<const WantStep>(lead), 2, false, true));
            CHECK(HasSlot(log, Span<const WantStep>(crew0), 3, false, true));
            CHECK(HasSlot(log, Span<const WantStep>(part0), 1, false, true));
        }

        // struct 멤버 단위(bundle.lead): 경로는 단위 경로 그대로다.
        {
            const Guid path[] = {bundleField, leadField};
            uint32 wire = 0;
            Array<uint8> unit(allocator);
            REQUIRE(CopyUnit(allocator, record.Value().View(), Span<const Guid>(path), wire, unit));
            SlotLog log;
            auto visited = VisitUnitReferenceSlots(allocator, fixture.types, lease.Value(),
                                                   Span<const Guid>(path), ReferenceUnitSlot::Whole,
                                                   wire, unit.View(), &RecordSlot, &log);
            REQUIRE(visited);
            const WantStep lead[] = {{bundleField}, {leadField}};
            CHECK(log.size == 1);
            CHECK(HasSlot(log, Span<const WantStep>(lead), 2, false, true));
        }

        // Map 값 칸 하나(named의 값 — U32 번호 2).
        {
            const Guid named = FieldIdOf(holder, "named");
            const uint8 value[] = {2, 0, 0, 0};
            SlotLog log;
            auto visited = VisitUnitReferenceSlots(allocator, fixture.types, lease.Value(),
                                                   Span<const Guid>(&named, 1),
                                                   ReferenceUnitSlot::MapValue, Wire(WireType::U32),
                                                   Span<const uint8>(value), &RecordSlot, &log);
            REQUIRE(visited);
            const WantStep step[] = {{named}};
            CHECK(log.size == 1);
            CHECK(HasSlot(log, Span<const WantStep>(step), 2, false, false));
        }

        // 인자 오류: visit null·빈 경로 InvalidArgument, 없는 단계 NotFound.
        const Guid missing{0x1234, 0x5678};
        const uint8 empty[] = {0, 0, 0, 0};
        CHECK(VisitUnitReferenceSlots(allocator, fixture.types, lease.Value(),
                                      Span<const Guid>(&bundleField, 1), ReferenceUnitSlot::Whole,
                                      Wire(WireType::U32), Span<const uint8>(empty), nullptr,
                                      nullptr)
                  .Error() == ErrorCode::InvalidArgument);
        SlotLog log;
        CHECK(VisitUnitReferenceSlots(allocator, fixture.types, lease.Value(), Span<const Guid>(),
                                      ReferenceUnitSlot::Whole, Wire(WireType::U32),
                                      Span<const uint8>(empty), &RecordSlot, &log)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(VisitUnitReferenceSlots(allocator, fixture.types, lease.Value(),
                                      Span<const Guid>(&missing, 1), ReferenceUnitSlot::Whole,
                                      Wire(WireType::U32), Span<const uint8>(empty), &RecordSlot,
                                      &log)
                  .Error() == ErrorCode::NotFound);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 다시 찾을 수 없는 자리: Optional 안·Map 값 struct·InstancedStruct 안(필드·배열 원소)·이벤트
// 바인딩 대상은 addressable이 거짓이다. struct 정적 배열 원소 멤버는 참이다.
TEST(ObjectRecord_VisitReferenceSlotsMapAndInstancedNotAddressable) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        ObjectRegistry& registry = fixture.registry;
        RootRef<WeakTarget> targets[TargetCount];
        for (RootRef<WeakTarget>& target : targets) {
            auto made = registry.NewObject<WeakTarget>(fixture.access, TypeIdOf<WeakTarget>());
            REQUIRE(made);
            target = Move(made.Value());
        }

        auto made = registry.NewObject<WeakNestHolder>(fixture.access, TypeIdOf<WeakNestHolder>());
        REQUIRE(made);
        RootRef<WeakNestHolder> nest = Move(made.Value());
        {
            auto view = registry.ResolveForWrite<WeakNestHolder>(fixture.access, nest.Handle());
            REQUIRE(view);
            WeakNestHolder& value = *view.Value().Get().Value();
            Allocator& objects = registry.ObjectAllocator();
            const auto link = [&targets](usize index) noexcept {
                WeakLink built;
                built.target = WeakObjectRef<WeakTarget>(targets[index].Handle());
                return built;
            };

            value.maybe.Emplace(link(0));
            Put(value.byKey, MakeString(objects, "a"), link(1));
            REQUIRE(value.boxed.Emplace<WeakLink>(fixture.types, objects));
            *value.boxed.Get<WeakLink>() = link(2);
            REQUIRE(value.boxes.TryEmplaceBack());
            REQUIRE(value.boxes[0].Emplace<WeakLink>(fixture.types, objects));
            *value.boxes[0].Get<WeakLink>() = link(0);
            value.pair[1] = link(1);
        }

        const Numbering first = NumberingOf(targets, FirstOrder);
        auto record = Encode(fixture, nest.Handle(), first);
        REQUIRE(record);
        SlotLog log;
        auto visited = VisitRecordReferenceSlots(allocator, fixture.types, record.Value().View(),
                                                 &RecordSlot, &log);
        REQUIRE(visited);
        // maybe·byKey·boxed·boxes 하나씩, pair[1] 하나다.
        CHECK(log.size == 5);
        const TypeSchema& schema = GeneratedType<WeakNestHolder>::Schema();
        const Guid target = FieldIdOf(GeneratedType<WeakLink>::Schema(), "target");
        const WantStep pair1[] = {{FieldIdOf(schema, "pair"), 1}, {target}};
        CHECK(HasSlot(log, Span<const WantStep>(pair1), 2, true, true));
        usize hidden = 0;
        for (usize index = 0; index < log.size; ++index) {
            CHECK(log.slots[index].weak);
            if (!log.slots[index].addressable) {
                ++hidden;
            }
        }

        CHECK(hidden == 4);
        nest = RootRef<WeakNestHolder>();
        for (RootRef<WeakTarget>& entry : targets) {
            entry = RootRef<WeakTarget>();
        }

        // 이벤트 바인딩 대상(events 참 Record): weak 아님·addressable 거짓.
        auto publisher =
            registry.NewObject<EventPublisher>(fixture.access, TypeIdOf<EventPublisher>());
        REQUIRE(publisher);
        fixture.publisher = Move(publisher.Value());
        auto listener = registry.NewObject<CallTarget>(fixture.access, TypeIdOf<CallTarget>(),
                                                       fixture.publisher.Handle(), "listener");
        REQUIRE(listener);
        fixture.listener = Move(listener.Value());
        auto add = fixture.types.FindFunctionByName(TypeIdOf<CallTarget>(), "Add");
        REQUIRE(add);
        {
            auto view = registry.ResolveForWrite<EventPublisher>(fixture.access,
                                                                 fixture.publisher.Handle());
            REQUIRE(view);
            REQUIRE(view.Value().Get().Value()->changed.TryBind(
                registry, fixture.access, fixture.listener.Handle(), add.Value().Schema().id));
        }

        const auto number = [](ObjectHandle, bool, void*) noexcept {
            return Result<uint32>::Success(1u);
        };
        ObjectRecordOptions options;
        options.events = true;
        auto events = EncodeObjectRecord(allocator, registry, fixture.access,
                                         fixture.publisher.Handle(), {number, nullptr}, options);
        REQUIRE(events);
        SlotLog bindings;
        auto walked = VisitRecordReferenceSlots(allocator, fixture.types, events.Value().View(),
                                                &RecordSlot, &bindings);
        REQUIRE(walked);
        REQUIRE(bindings.size == 1);
        CHECK(bindings.slots[0].number == 1);
        CHECK(!bindings.slots[0].weak);
        CHECK(!bindings.slots[0].addressable);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace object_record_reference_tests_file
