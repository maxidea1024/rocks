#include <ReflectionTestFixtures/ClassDefaultsFixture.generated.h>
#include <ReflectionTestFixtures/PropertyBagFixture.generated.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagTypes.h>
#include <Serialization/Record.h>
#include "WholeValueTestSupport.h"

// 값 통째 되돌리기의 결과 시험이다(Docs/Design/WholeValueRevert.ko.md 4절): 배열·정적 배열·Set·
// Map·InstancedStruct·PropertyBag을 다른 객체 Record나 클래스 기본값으로 되돌린다. 되돌린 객체의
// 저장 Record가 기준과 byte가 같은지 본다. 거부와 원자성은 WholeValueRevertRuleTests.cpp다.
using namespace rocks;
namespace whole_value_revert_tests_file {

using namespace test::whole_value;
using reflection_fixture::PropertyBagHolder;
using reflection_fixture::ReplicatedHit;
using reflection_fixture::ReplicatedInventory;

namespace {

constexpr Guid BagNumberId{0x57564247, 1};
constexpr Guid BagPointId{0x57564247, 2};

// 수 하나와 WholePoint 하나를 담은 묶음으로 바꾼다.
void FillBag(WholeWorld& world, PropertyBag& bag, int32 seed) noexcept {
    Allocator& storage = world.objects.ObjectAllocator();
    bag.Reset();
    Array<PropertyBagPropertyDesc> descs(storage);
    PropertyBagPropertyDesc number(storage);
    number.id = BagNumberId;
    number.valueType = PropertyBagPropertyType::Int32;
    REQUIRE(number.name.TryAssign("Number"));
    PropertyBagPropertyDesc point(storage);
    point.id = BagPointId;
    point.valueType = PropertyBagPropertyType::Struct;
    point.valueTypeId = TypeIdOf<WholePoint>();
    REQUIRE(point.name.TryAssign("Point"));
    REQUIRE(descs.TryPushBack(Move(number)));
    REQUIRE(descs.TryPushBack(Move(point)));
    REQUIRE(bag.AddProperties(world.types.types, storage, descs.View()));
    REQUIRE(bag.SetInt64("Number", seed));
    const WholePoint value = MakePoint(seed);
    REQUIRE(bag.SetStruct("Point", TypeIdOf<WholePoint>(), &value));
}

} // namespace

// struct 원소 배열(안쪽 struct·배열·Map·문자열·Name·enum·Optional·weak 참조 포함)을 다른 객체
// Record로 되돌린다: 원소가 늘 때, 줄 때, 기준이 빈 배열일 때. 저장 Record가 기준과 같고, 저장하지
// 않는 멤버는 옛 값이 아니라 기본값이다.
TEST(ClassDefaultsRevert_WholeValueStructArray) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 1);
    {
        const Guid items[] = {world.types.Path(TypeIdOf<WholeHolder>(), "items").steps[0].fieldId};
        struct Counts {
            int32 baseline;
            int32 current;
        };

        for (const Counts counts : {Counts{3, 1}, Counts{1, 3}, Counts{0, 2}}) {
            auto source = world.New<WholeHolder>();
            auto target = world.New<WholeHolder>();
            ObjectHandle handle = target.Handle();
            const auto fill = [&](ObjectHandle owner, int32 count, int32 seed) noexcept {
                EditNative<WholeHolder>(world.objects, owner, [&](WholeHolder& value) noexcept {
                    for (int32 index = 0; index < count; ++index) {
                        REQUIRE(value.items.TryPushBack(MakeItem(world, seed + index, owner)));
                    }
                });
            };
            fill(source.Handle(), counts.baseline, 10);
            fill(handle, counts.current, 70);
            const Array<uint8> graph = SaveAll(allocator, world.objects, source.Handle());
            const Span<const uint8> record = NodeRecord(graph.View());
            const auto reverted =
                RevertTo(allocator, world.objects, handle, record, items, &ResolveFirst, &handle);
            CHECK(reverted);
            const Array<uint8> after = SaveAll(allocator, world.objects, handle);
            CHECK(test::graph::SameBytes(NodeRecord(after.View()), record));
            EditNative<WholeHolder>(world.objects, handle, [&](WholeHolder& value) noexcept {
                CHECK(value.items.Size() == static_cast<usize>(counts.baseline));
                for (const WholeItem& item : value.items) {
                    CHECK(item.points.Size() == 2 && item.points[0].sealed == WholeSealed);
                    CHECK(item.points.Size() == 2 &&
                          item.points[0].scratch == WholePoint{}.scratch);
                    CHECK(item.target.Handle() == handle);
                }
            });
        }

        CHECK(world.objects.Shutdown(world.objects.OwnerAccess()));
    }
}

// 컨테이너를 담는 모든 자리를 되돌린다: struct 값 Map, 정적 배열(수·struct), InstancedStruct와 그
// 배열, weak 참조 배열, Atomic struct·검증 hook struct와 그 안의 배열, 배열을 담은
// Optional<struct>, 원소 수 상한이 있는 배열. 기준과 지금 값이 저마다 비었거나, 적거나, 많다. 자리
// 하나를 되돌릴 때마다 그 값의 저장 byte가 기준과 같고, 모두 되돌리면 Record 전체가 같다.
TEST(ClassDefaultsRevert_WholeValueEveryKind) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 2);
    {
        struct Counts {
            int32 baseline;
            int32 current;
        };

        // 음수면 클래스 기본값 그대로다(Optional은 unset).
        for (const Counts counts :
             {Counts{2, 1}, Counts{1, 2}, Counts{2, 2}, Counts{2, -1}, Counts{-1, 2}}) {
            auto source = world.New<WholeHolder>();
            auto target = world.New<WholeHolder>();
            const ObjectHandle handle = target.Handle();
            if (counts.baseline >= 0) {
                FillHolder(world, source.Handle(), counts.baseline, 10);
            }

            if (counts.current >= 0) {
                FillHolder(world, handle, counts.current, 70);
            }

            const SavedObject baseline(allocator, world.objects, source.Handle());
            for (const StringView text : WholePaths) {
                const PropertyPathBuffer path = world.types.Path(TypeIdOf<WholeHolder>(), text);
                CHECK(RevertPath(allocator, world.objects, handle, baseline, path));
                const SavedObject after(allocator, world.objects, handle);
                const RecordUnit expected = baseline.Unit(path);
                const RecordUnit actual = after.Unit(path);
                CHECK(actual.wireType == expected.wireType);
                CHECK(test::graph::SameBytes(actual.payload, expected.payload));
            }

            const SavedObject after(allocator, world.objects, handle);
            CHECK(test::graph::SameBytes(after.Record(), baseline.Record()));
        }

        CHECK(world.objects.Shutdown(world.objects.OwnerAccess()));
    }
}

// PropertyBag을 담는 자리(필드, 배열 원소, 정적 배열 원소, Map 값, struct 멤버)를 되돌린다.
TEST(ClassDefaultsRevert_WholeValuePropertyBags) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 3);
    {
        const auto fill = [&](ObjectHandle owner, int32 count, int32 seed) noexcept {
            EditNative<PropertyBagHolder>(
                world.objects, owner, [&](PropertyBagHolder& value) noexcept {
                    FillBag(world, value.value, seed);
                    FillBag(world, value.fixed[1], seed + 1);
                    FillBag(world, value.host.bag, seed + 2);
                    for (int32 index = 0; index < count; ++index) {
                        PropertyBag bag;
                        FillBag(world, bag, seed + index);
                        REQUIRE(value.list.TryPushBack(Move(bag)));
                        PropertyBag entry;
                        FillBag(world, entry, seed - index);
                        REQUIRE(value.table.Insert(static_cast<uint32>(seed - index), Move(entry)));
                    }
                });
        };
        auto source = world.New<PropertyBagHolder>();
        auto target = world.New<PropertyBagHolder>();
        fill(source.Handle(), 2, 10);
        fill(target.Handle(), 3, 70);
        const SavedObject baseline(allocator, world.objects, source.Handle());
        for (const StringView text : {StringView("value"), StringView("list"), StringView("fixed"),
                                      StringView("table"), StringView("host")}) {
            const PropertyPathBuffer path = world.types.Path(TypeIdOf<PropertyBagHolder>(), text);
            CHECK(RevertPath(allocator, world.objects, target.Handle(), baseline, path));
        }

        const SavedObject after(allocator, world.objects, target.Handle());
        CHECK(test::graph::SameBytes(after.Record(), baseline.Record()));
        source.Reset();
        target.Reset();
        CHECK(world.objects.Shutdown(world.objects.OwnerAccess()));
    }
}

// 기준에 없는 멤버는 옛 값이 아니라 기본값이다. 저장하지 않는 멤버(scratch)와 기준을 저장한 뒤
// 더해진 멤버(여기서는 기준에서 뺀 y)를 정적 배열·InstancedStruct·PropertyBag에서 본다.
TEST(ClassDefaultsRevert_WholeValueStartsFromDefault) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 4);
    {
        const auto fill = [&](ObjectHandle owner, int32 seed) noexcept {
            EditNative<WholeHolder>(world.objects, owner, [&](WholeHolder& value) noexcept {
                REQUIRE(value.payload.Emplace<WholePoint>(world.types.types,
                                                          world.objects.ObjectAllocator()));
                *value.payload.Get<WholePoint>() = MakePoint(seed);
                value.corners[0] = MakePoint(seed);
                value.corners[1] = MakePoint(seed);
            });
        };
        auto source = world.New<WholeHolder>();
        auto target = world.New<WholeHolder>();
        const ObjectHandle handle = target.Handle();
        fill(source.Handle(), 10);
        fill(handle, 70);
        const SavedObject baseline(allocator, world.objects, source.Handle());
        const PropertyPathBuffer corners = world.types.Path(TypeIdOf<WholeHolder>(), "corners");
        REQUIRE(RevertPath(allocator, world.objects, handle, baseline, corners));

        // InstancedStruct의 저장 값은 담긴 struct의 Record다. y를 뺀 Record를 만든다.
        const PropertyPathBuffer payload = world.types.Path(TypeIdOf<WholeHolder>(), "payload");
        const RecordUnit unit = baseline.Unit(payload);
        const Guid dropped = StructFieldId<WholePoint>("y");
        auto reader = RecordReader::Open(allocator, unit.payload, TypeIdOf<WholePoint>(), 1, 1);
        REQUIRE(reader);
        RecordBuilder builder(allocator, TypeIdOf<WholePoint>(), 1);
        for (usize index = 0; index < reader.Value().FieldCount(); ++index) {
            auto field = reader.Value().Next();
            REQUIRE(field);
            if (!(field.Value().id == dropped)) {
                REQUIRE(builder.AddField(field.Value().id, field.Value().wireType,
                                         field.Value().payload));
            }
        }

        auto shortened = builder.Build();
        REQUIRE(shortened);
        RevertPlan plan(allocator);
        REQUIRE(PlanRevertTo(world.objects, world.objects.OwnerAccess(), handle, payload.View(),
                             RevertBaseline{unit.wireType, shortened.Value().View()}, allocator,
                             plan));
        REQUIRE(ApplyRevert(world.objects, world.objects.OwnerAccess(), plan));
        EditNative<WholeHolder>(world.objects, handle, [](WholeHolder& value) noexcept {
            const WholePoint defaults;
            for (const WholePoint& corner : value.corners) {
                CHECK(corner.x == 10 && corner.y == 11 && corner.sealed == WholeSealed);
                CHECK(corner.scratch == defaults.scratch);
            }

            const WholePoint* held = value.payload.Get<WholePoint>();
            REQUIRE(held != nullptr);
            CHECK(held->x == 10 && held->y == defaults.y && held->scratch == defaults.scratch);
        });

        // 배치가 같은 묶음이다.
        auto bagSource = world.New<PropertyBagHolder>();
        auto bagTarget = world.New<PropertyBagHolder>();
        EditNative<PropertyBagHolder>(
            world.objects, bagSource.Handle(),
            [&](PropertyBagHolder& value) noexcept { FillBag(world, value.value, 10); });
        EditNative<PropertyBagHolder>(
            world.objects, bagTarget.Handle(),
            [&](PropertyBagHolder& value) noexcept { FillBag(world, value.value, 70); });
        const SavedObject bagBaseline(allocator, world.objects, bagSource.Handle());
        REQUIRE(RevertPath(allocator, world.objects, bagTarget.Handle(), bagBaseline,
                           world.types.Path(TypeIdOf<PropertyBagHolder>(), "value")));
        EditNative<PropertyBagHolder>(
            world.objects, bagTarget.Handle(), [](PropertyBagHolder& value) noexcept {
                auto point = value.value.GetStruct("Point", TypeIdOf<WholePoint>());
                REQUIRE(point);
                const auto* held = static_cast<const WholePoint*>(point.Value());
                CHECK(held->x == 10 && held->scratch == WholePoint{}.scratch);
            });
        source.Reset();
        target.Reset();
        bagSource.Reset();
        bagTarget.Reset();
        CHECK(world.objects.Shutdown(world.objects.OwnerAccess()));
    }
}

// 복제 배열(NetArray)을 되돌려도 새 원소가 전에 쓴 네트워크 ID를 받지 않는다(클라이언트는 같은 ID를
// 같은 원소로 본다). 자리가 남는 원소는 ID를 지킨다.
TEST(ClassDefaultsRevert_WholeValueKeepsNetIds) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 5);
    {
        auto source = world.New<ReplicatedInventory>();
        auto target = world.New<ReplicatedInventory>();
        const auto push = [&](ObjectHandle owner, int32 count, int32 damage) noexcept {
            EditNative<ReplicatedInventory>(
                world.objects, owner, [&](ReplicatedInventory& value) noexcept {
                    for (int32 index = 0; index < count; ++index) {
                        ReplicatedHit hit(world.objects.ObjectAllocator());
                        hit.damage = damage + index;
                        REQUIRE(value.hits.TryPushBack(Move(hit)));
                    }
                });
        };
        push(source.Handle(), 3, 10);
        push(target.Handle(), 4, 70);
        uint32 kept = 0;
        uint32 last = 0;
        EditNative<ReplicatedInventory>(
            world.objects, target.Handle(), [&](ReplicatedInventory& value) noexcept {
                last = value.hits.IdAt(3);
                while (value.hits.Size() > 1) {
                    REQUIRE(value.hits.TryRemoveAt(value.hits.Size() - 1));
                }

                kept = value.hits.IdAt(0);
            });
        const SavedObject baseline(allocator, world.objects, source.Handle());
        const PropertyPathBuffer path = world.types.Path(TypeIdOf<ReplicatedInventory>(), "hits");
        REQUIRE(RevertPath(allocator, world.objects, target.Handle(), baseline, path));
        push(target.Handle(), 1, 90);
        EditNative<ReplicatedInventory>(
            world.objects, target.Handle(), [&](ReplicatedInventory& value) noexcept {
                REQUIRE(value.hits.Size() == 4);
                CHECK(value.hits[0].damage == 10 && value.hits[2].damage == 12);
                CHECK(value.hits.IdAt(0) == kept);
                for (usize index = 1; index < value.hits.Size(); ++index) {
                    CHECK(value.hits.IdAt(index) > last);
                    CHECK(value.hits.IdAt(index) > value.hits.IdAt(index - 1));
                }
            });
        source.Reset();
        target.Reset();
        CHECK(world.objects.Shutdown(world.objects.OwnerAccess()));
    }
}

// 클래스 기본값으로 되돌린다(PlanRevert): 배열·Map·정적 배열·InstancedStruct·Optional<struct>, 비어
// 있지 않은 기본값(seeded). 되돌리기 전에는 바뀐다고, 뒤에는 바뀌지 않는다고 답하고 저장 Record가
// 기본값 레코드와 같다.
TEST(ClassDefaultsRevert_WholeValueClassDefault) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 6);
    {
        const TypeId type = TypeIdOf<WholeHolder>();
        auto made = world.New<WholeHolder>();
        const ObjectHandle handle = made.Handle();
        FillHolder(world, handle, 2, 70);
        const ObjectAccessContext access = world.objects.OwnerAccess();
        for (const StringView text : WholePaths) {
            const PropertyPathBuffer path = world.types.Path(type, text);
            RevertPlan plan(allocator);
            if (text == StringView("pack.points")) {
                // Atomic struct의 기본값은 통째 단위라 멤버 경로를 받지 않는다.
                auto inside = PlanRevert(world.objects, access, handle, path, allocator, plan);
                CHECK(!inside && inside.Error() == ErrorCode::InvalidArgument);
                continue;
            }

            REQUIRE(PlanRevert(world.objects, access, handle, path, allocator, plan));
#if ROCKS_WITH_EDITOR_DATA
            // checked를 먼저 되돌렸으므로 그 안의 배열은 이미 기본값이다.
            const bool nested = text == StringView("checked.points");
            CHECK(detail::RevertWouldChange(world.objects, access, handle, plan) != nested);
#endif
            CHECK(ApplyRevert(world.objects, access, plan));
#if ROCKS_WITH_EDITOR_DATA
            CHECK(!detail::RevertWouldChange(world.objects, access, handle, plan));
#endif
        }

        CHECK(MatchesDefaults(allocator, world.types, world.objects, handle, type));
        EditNative<WholeHolder>(world.objects, handle, [](WholeHolder& value) noexcept {
            REQUIRE(value.seeded.Size() == 2);
            CHECK(value.seeded[0].x == 10 && value.seeded[1].x == 11);
            CHECK(!value.maybe.HasValue() && value.payload.IsEmpty());
        });

#if ROCKS_WITH_EDITOR_DATA
        // getter 필드는 메모리 값만으로 판정할 수 없어 늘 쓴다.
        auto widget = world.New<WholeWidget>();
        RevertPlan spots(allocator);
        REQUIRE(PlanRevert(world.objects, access, widget.Handle(),
                           world.types.Path(TypeIdOf<WholeWidget>(), "spots"), allocator, spots));
        CHECK(detail::RevertWouldChange(world.objects, access, widget.Handle(), spots));
        widget.Reset();
#endif
        made.Reset();
        CHECK(world.objects.Shutdown(access));
    }
}

} // namespace whole_value_revert_tests_file
