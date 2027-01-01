#pragma once

#include <ReflectionTestFixtures/WholeValueFixture.generated.h>
#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include "GraphTestSupport.h"
#include "RevertTestSupport.h"

// 값 통째 되돌리기 시험(WholeValueRevertTests·WholeValueRevertRuleTests)이 함께 쓰는 장면과 값이다
// (Docs/Design/WholeValueRevert.ko.md 4절, fixture ReflectionTestFixtures/WholeValueFixture.h).
namespace rocks::test::whole_value {

using namespace test::revert;
using reflection_fixture::WholeChecked;
using reflection_fixture::WholeHolder;
using reflection_fixture::WholeItem;
using reflection_fixture::WholeLeaf;
using reflection_fixture::WholeLimited;
using reflection_fixture::WholeMode;
using reflection_fixture::WholePack;
using reflection_fixture::WholePoint;
using reflection_fixture::WholeWidget;

// 원소 안 ReadOnly·Transient 멤버에 넣는 값이다(기본값은 5와 6).
inline constexpr int32 WholeSealed = 50;
inline constexpr int32 WholeScratch = 60;

// Name 풀이 있는 Registry 하나와 형식들이다.
struct WholeWorld {
    WholeWorld(Allocator& allocator, uint64 id) noexcept : WholeWorld(allocator, allocator, id) {
    }

    // 객체의 값은 storage에 둔다(할당 실패 시험).
    WholeWorld(Allocator& allocator, Allocator& storage, uint64 id) noexcept
        : types(allocator), names(allocator),
          objects(storage, types.types, {0x57484F4C45, id}, Options(names)) {
    }

    static RegistryOptions Options(NamePool& names) noexcept {
        if (!names.Initialize()) {
            platform::Fatal("test name pool failed");
        }

        RegistryOptions options;
        options.names = &names;
        return options;
    }

    template <class T>
    RootRef<T> New() noexcept {
        auto made = objects.NewObject<T>(objects.OwnerAccess(), TypeIdOf<T>());
        if (!made) {
            platform::Fatal("test object creation failed");
        }

        return Move(made.Value());
    }

    Name Tag(StringView text) noexcept {
        auto name = names.TryIntern(text);
        if (!name) {
            platform::Fatal("test name intern failed");
        }

        return name.Value();
    }

    RevertFixture types;
    NamePool names;
    ObjectRegistry objects;
};

inline WholePoint MakePoint(int32 seed) noexcept {
    WholePoint point;
    point.x = seed;
    point.y = seed + 1;
    point.sealed = WholeSealed;
    point.scratch = WholeScratch;
    return point;
}

// 멤버를 모두 기본값이 아닌 값으로 채운 원소다(weak 참조는 target).
inline WholeItem MakeItem(WholeWorld& world, int32 seed, ObjectHandle target) noexcept {
    Allocator& storage = world.objects.ObjectAllocator();
    WholeItem item(storage);
    item.count = seed;
    CHECK(item.label.TryAssign("an item label long enough to live on the heap"));
    item.tag = world.Tag(seed % 2 == 0 ? StringView("Even") : StringView("Odd"));
    item.mode = WholeMode::Loud;
    item.leaf.value = seed * 2;
    for (int32 index = 0; index < 2; ++index) {
        CHECK(item.leaf.numbers.TryPushBack(seed + index));
        CHECK(item.points.TryPushBack(MakePoint(seed + index)));
        CHECK(item.spots.Insert(seed - index, MakePoint(seed - index)));
    }

    item.maybe.Emplace(MakePoint(seed));
    item.target = WeakObjectRef<Object>(target);
    return item;
}

// ReadOnly가 아닌 WholeHolder 필드 전부와 struct 멤버 자리의 배열이다.
inline constexpr StringView WholePaths[] = {
    "plain", "items", "table",       "numbers", "corners",        "payload", "payloads", "targets",
    "pack",  "maybe", "pack.points", "checked", "checked.points", "few",     "limited",  "seeded"};

// owner의 값을 모두 비우고 count개씩 seed로 정한 값을 넣는다(weak 참조는 owner 자신, ReadOnly인
// locked는 그대로 둔다).
inline void FillHolder(WholeWorld& world, ObjectHandle owner, int32 count, int32 seed) noexcept {
    Allocator& storage = world.objects.ObjectAllocator();
    EditNative<WholeHolder>(world.objects, owner, [&](WholeHolder& value) noexcept {
        value.plain = seed;
        value.items.Clear();
        value.table.Clear();
        value.payloads.Clear();
        value.targets.Clear();
        value.pack.points.Clear();
        value.checked.points.Clear();
        value.few.Clear();
        value.limited.Clear();
        value.seeded.Clear();
        value.pack.size = seed;
        WholePack& maybe = value.maybe.Emplace(storage);
        maybe.size = seed + 1;
        REQUIRE(value.payload.Emplace<WholeLeaf>(world.types.types, storage));
        value.payload.Get<WholeLeaf>()->value = seed;
        for (int32 index = 0; index < 2; ++index) {
            value.numbers[index] = seed + index;
            value.corners[index] = MakePoint(seed + index);
            REQUIRE(value.payload.Get<WholeLeaf>()->numbers.TryPushBack(seed + index));
        }

        for (int32 index = 0; index < count; ++index) {
            const int32 next = seed + index;
            REQUIRE(value.items.TryPushBack(MakeItem(world, next, owner)));
            // 넣는 순서가 key 순서와 다르다.
            REQUIRE(value.table.Insert(seed - index, MakeItem(world, next, owner)));
            InstancedStruct<> held;
            REQUIRE(held.Emplace<WholePoint>(world.types.types, storage));
            *held.Get<WholePoint>() = MakePoint(next);
            REQUIRE(value.payloads.TryPushBack(Move(held)));
            REQUIRE(value.payloads.TryPushBack(InstancedStruct<>()));
            REQUIRE(value.targets.TryPushBack(WeakObjectRef<Object>(owner)));
            REQUIRE(value.pack.points.TryPushBack(MakePoint(next)));
            REQUIRE(maybe.points.TryPushBack(MakePoint(next)));
            REQUIRE(value.checked.points.TryPushBack(MakePoint(next)));
            REQUIRE(value.few.TryPushBack(MakePoint(next)));
            WholeLimited limited(storage);
            REQUIRE(limited.few.TryPushBack(MakePoint(next)));
            REQUIRE(value.limited.TryPushBack(Move(limited)));
            REQUIRE(value.seeded.TryPushBack(MakePoint(next)));
        }
    });
}

// 객체 하나의 저장 그래프와 그 안의 값을 찾는 도구다.
struct SavedObject {
    SavedObject(Allocator& scratch, ObjectRegistry& objects, ObjectHandle handle) noexcept
        : allocator(scratch), graph(SaveAll(scratch, objects, handle)) {
    }

    Span<const uint8> Record() const noexcept {
        return NodeRecord(graph.View());
    }

    // path의 저장 값이다(없으면 시험 실패와 빈 값).
    RecordUnit Unit(const PropertyPathBuffer& path) const noexcept {
        Guid fields[MaxPropertyPathSteps];
        for (usize step = 0; step < path.count; ++step) {
            fields[step] = path.steps[step].fieldId;
        }

        RecordUnit unit;
        bool found = false;
        CHECK(
            FindRecordUnit(allocator, Record(), Span<const Guid>(fields, path.count), unit, found));
        CHECK(found);
        return unit;
    }

    Allocator& allocator;
    Array<uint8> graph;
};

// saved의 path 값으로 되돌리는 계획을 만든다(저장된 참조 번호 1은 target이다).
inline Result<void> PlanTo(Allocator& allocator, ObjectRegistry& objects, ObjectHandle& target,
                           const SavedObject& saved, const PropertyPathBuffer& path,
                           RevertPlan& plan) noexcept {
    const RecordUnit unit = saved.Unit(path);
    return PlanRevertTo(objects, objects.OwnerAccess(), target, path.View(),
                        RevertBaseline{unit.wireType, unit.payload, &ResolveFirst, &target},
                        allocator, plan);
}

inline Result<void> RevertPath(Allocator& allocator, ObjectRegistry& objects, ObjectHandle target,
                               const SavedObject& saved, const PropertyPathBuffer& path,
                               PropertyPathFailure* failure = nullptr) noexcept {
    RevertPlan plan(allocator);
    if (auto planned = PlanTo(allocator, objects, target, saved, path, plan); !planned) {
        return planned;
    }

    return ApplyRevert(objects, objects.OwnerAccess(), plan, failure);
}

} // namespace rocks::test::whole_value
