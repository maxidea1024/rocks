#include "NetDirtyTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Object/ContainerValueOps.h>
#include <Object/EditObjects.h>
#include <Object/ValueCopy.h>
#include <TestSupport/NFailAllocator.h>

// 원소 단위로 복제하는 컨테이너의 시험이다(Docs/Design/GameNetworking 6.12·6.16절): 연산의 결과,
// 원소 ID, 연산마다의 표시, 리플렉션·경로 쓰기, 묶음이 객체를 따라가는지.
using namespace rocks;
using namespace rocks::net_dirty_test;

namespace net_containers_tests_file {
namespace {

template <class List>
bool HasIds(const List& list, Span<const uint32> ids) noexcept {
    bool same = list.Size() == ids.Size();
    for (usize index = 0; same && index < ids.Size(); ++index) {
        same = list.IdAt(index) == ids[index];
    }

    return same;
}

template <class List, usize Count>
bool HasValues(const List& list, const int32 (&values)[Count]) noexcept {
    bool same = list.Size() == Count;
    for (usize index = 0; same && index < Count; ++index) {
        same = list[index] == values[index];
    }

    return same;
}

template <usize Count>
Span<const uint32> Ids(const uint32 (&values)[Count]) noexcept {
    return Span<const uint32>(values, Count);
}

// 받은 상태를 쓰듯 ID와 값을 통째로 넣는다.
template <class List, usize Count>
Result<void> ReplaceWith(List& list, const uint32 (&ids)[Count]) noexcept {
    return rocks::detail::ContainerOpsOf<List>()->replace(
        &list, Count, list.GetAllocator(), const_cast<uint32*>(&ids[0]),
        [](void* user, usize index, void* key, void* value) noexcept {
            *static_cast<uint32*>(key) = static_cast<const uint32*>(user)[index];
            *static_cast<int32*>(value) = static_cast<int32>(index);
            return Result<void>::Success();
        });
}

struct Watched : Scene {
    explicit Watched(Allocator& allocator_) noexcept
        : Scene(allocator_), root(Make<ReplicatedInventory>()), object(root.Handle()) {
        REQUIRE(registry.SetNetDirtySink(access, &sink));
        REQUIRE(registry.WatchNetDirty(access, object));
    }

    ReplicatedInventory& Inventory() noexcept {
        return Get(root);
    }

    bool Took(StringView field) noexcept {
        return TookOnly(object, TypeIdOf<ReplicatedInventory>(), field);
    }

    RootRef<ReplicatedInventory> root;
    ObjectHandle object;
};

} // namespace

TEST(NetArray_KeepsElementIds) {
    SystemAllocator allocator;
    NetArray<int32> list(allocator);
    for (int32 value : {10, 11, 12, 13}) {
        REQUIRE(list.TryPushBack(value));
    }

    CHECK(HasIds(list, Ids({1, 2, 3, 4})));
    REQUIRE(list.TryRemoveAt(1)); // 마지막이 그 자리로 온다
    CHECK(HasValues(list, {10, 13, 12}) && HasIds(list, Ids({1, 4, 3})));
    REQUIRE(list.TryPushBack(14)); // 지운 ID는 다시 쓰지 않는다
    REQUIRE(list.TrySet(0, 20));
    REQUIRE(list.TryModify(2, [](int32& value) noexcept { value += 100; }));
    CHECK(HasValues(list, {20, 13, 112, 14}) && HasIds(list, Ids({1, 4, 3, 5})));
    CHECK(ErrorOf(list.TryRemoveAt(4)) == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(list.TrySet(4, 0)) == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(list.TryModify(4, [](int32&) noexcept {})) == ErrorCode::InvalidArgument);

    // codec과 경로 쓰기는 기반 배열을 바꾼다. 남은 자리의 ID는 그대로이고 는 자리는 새 ID다.
    auto& plain = static_cast<Array<int32>&>(list);
    REQUIRE(plain.TryResize(2));
    CHECK(HasIds(list, Ids({1, 4})));
    REQUIRE(plain.TryResize(3));
    CHECK(list.IdAt(0) == 1 && list.IdAt(1) == 4);
    REQUIRE(list.TryPushBack(9));
    REQUIRE(plain.TryResize(6));
    const uint32 fifth = list.IdAt(4);
    const uint32 sixth = list.IdAt(5);
    CHECK(fifth > list.IdAt(3) && sixth == fifth + 1);
    REQUIRE(list.TryPushBack(1));
    CHECK(list.IdAt(4) == fifth && list.IdAt(5) == sixth && list.IdAt(6) == sixth + 1);

    // 옮기면 ID도 함께 간다.
    NetArray<int32> moved(Move(list));
    CHECK(moved.Size() == 7 && moved.IdAt(4) == fifth && list.IsEmpty());
    list = Move(moved);
    CHECK(list.Size() == 7 && list.IdAt(6) == sixth + 1);
    list.Clear();
    REQUIRE(list.TryPushBack(3));
    CHECK(list.IdAt(0) == sixth + 2);
}

TEST(NetList_IdsFollowTheOrder) {
    SystemAllocator allocator;
    NetList<int32> list(allocator);
    for (int32 value : {1, 2, 3, 4}) {
        REQUIRE(list.TryPushBack(value));
    }

    REQUIRE(list.TryRemoveAt(1));
    CHECK(HasValues(list, {1, 3, 4}) && HasIds(list, Ids({1, 3, 4})));
    REQUIRE(list.TryInsert(9, 1)); // 뒤의 원소는 새 ID를 받는다
    CHECK(HasValues(list, {1, 9, 3, 4}) && HasIds(list, Ids({1, 5, 6, 7})));
    REQUIRE(list.TryInsert(5, 4));
    CHECK(list.IdAt(4) == 8);
    CHECK(ErrorOf(list.TryInsert(5, 6)) == ErrorCode::InvalidArgument);
    auto popped = list.TryPopBack();
    REQUIRE(popped);
    CHECK(popped.Value() == 5);
    REQUIRE(list.TryPushBack(6));
    CHECK(list.IdAt(4) == 9);
    list.Reset();
    CHECK(ErrorOf(list.TryPopBack()) == ErrorCode::NotFound);
}

TEST(NetArray_UsedUpIdsAreRenumbered) {
    SystemAllocator system;
    {
        rocks::test::NFailAllocator failing(system);
        constexpr uint32 Last = uint32{1} << 31;
        NetList<int32> list(failing);
        REQUIRE(ReplaceWith(list, {5, Last}));
        CHECK(HasIds(list, Ids({5, Last})));
        // 번호는 연산이 성공한 뒤에만 다시 매긴다. 첫 할당은 ID, 둘째는 원소의 자리다.
        for (uint32 attempt = 1; attempt <= 2; ++attempt) {
            failing.FailOnAttempt(attempt);
            const auto pushed = list.TryPushBack(9);
            failing.DisableFailure();
            CHECK(ErrorOf(pushed) == ErrorCode::OutOfMemory && HasIds(list, Ids({5, Last})));
        }

        REQUIRE(list.TryPushBack(9));
        CHECK(HasValues(list, {0, 1, 9}) && HasIds(list, Ids({1, 2, 3})));
        REQUIRE(ReplaceWith(list, {7, Last, Last - 1}));
        REQUIRE(list.TryRemoveAt(1));
        CHECK(HasIds(list, Ids({1, 2})));

        // 다시 매기기 전에 codec으로 늘어도 겹치지 않는다.
        NetArray<int32> array(failing);
        REQUIRE(ReplaceWith(array, {Last + 3, 1}));
        REQUIRE(static_cast<Array<int32>&>(array).TryResize(4));
        CHECK(HasIds(array, Ids({Last + 3, 1, Last + 4, Last + 5})));

        // 정상 서버가 보낼 수 없는 ID는 받지 않는다.
        CHECK(ErrorOf(ReplaceWith(array, {1, 0})) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(ReplaceWith(array, {0xffffffffu})) == ErrorCode::InvalidArgument);
        CHECK(array.Size() == 4 && array.IdAt(0) == Last + 3);
    }

    CHECK(system.Stats().liveAllocations == 0);
}

TEST(NetArray_FailedChangesKeepTheContent) {
    SystemAllocator system;
    {
        rocks::test::NFailAllocator failing(system);
        NetList<int32> list(failing);
        REQUIRE(list.TryPushBack(1));
        const usize capacity = static_cast<const Array<int32>&>(list).Capacity();
        while (list.Size() < capacity) {
            REQUIRE(list.TryPushBack(static_cast<int32>(list.Size()) + 1));
        }

        const auto count = static_cast<uint32>(list.Size());
        for (uint32 attempt = 1; attempt <= 2; ++attempt) {
            failing.FailOnAttempt(attempt);
            const auto pushed = attempt == 1 ? list.TryPushBack(50) : list.TryInsert(50, 0);
            failing.DisableFailure();
            CHECK(ErrorOf(pushed) == ErrorCode::OutOfMemory && list.Size() == count);
            CHECK(list[0] == 1 && list.IdAt(0) == 1 && list.IdAt(count - 1) == count);
        }
    }

    CHECK(system.Stats().liveAllocations == 0);
}

// 이전 값의 사본에서 원소를 ID로 찾으므로 사본의 ID가 원본과 같아야 한다.
template <class List>
void CheckCopyKeepsIds() noexcept {
    SystemAllocator system;
    {
        rocks::test::NFailAllocator failing(system);
        const RuntimeValueOps& ops = rocks::detail::ValueOpsOf<List>();
        REQUIRE(ops.copy != nullptr);
        List source(system);
        for (int32 value : {10, 20, 30, 40}) {
            REQUIRE(source.TryPushBack(value));
        }

        REQUIRE(source.TryRemoveAt(1));
        // 경로 쓰기처럼 기반으로 늘린 뒤의 원소는 ID를 아직 적지 않았다.
        REQUIRE(static_cast<Array<int32>&>(source).TryPushBack(50));
        const auto same = [&](const List& copy) noexcept {
            bool equal = copy.Size() == source.Size();
            for (usize index = 0; equal && index < source.Size(); ++index) {
                equal = copy[index] == source[index] && copy.IdAt(index) == source.IdAt(index);
            }

            return equal;
        };

        List copy(failing);
        REQUIRE(copy.TryPushBack(7));
        uint32 failures = 0;
        for (uint32 attempt = 1; attempt < 16; ++attempt) {
            failing.FailOnAttempt(attempt);
            const auto copied = ops.copy(&copy, &source, failing);
            failing.DisableFailure();
            if (copied) {
                break;
            }

            ++failures;
            CHECK(copied.Error() == ErrorCode::OutOfMemory);
            CHECK(copy.Size() == 1 && copy[0] == 7 && copy.IdAt(0) == 1);
        }

        CHECK(failures == 2 && same(copy));
        // 다음에 더하는 원소의 ID도 같다. 사본을 고쳐도 원본은 그대로다.
        REQUIRE(copy.TryPushBack(60));
        CHECK(source.Size() == 4);
        REQUIRE(source.TryPushBack(60));
        CHECK(same(copy));

        // 자기 자신과 빈 것도 복사한다.
        REQUIRE(ops.copy(&source, &source, system));
        CHECK(same(copy));
        const List empty(system);
        REQUIRE(ops.copy(&copy, &empty, failing));
        CHECK(copy.IsEmpty());
    }

    CHECK(system.Stats().liveAllocations == 0);
}

TEST(NetContainers_CopyKeepsElementIds) {
    CheckCopyKeepsIds<NetArray<int32>>();
    CheckCopyKeepsIds<NetList<int32>>();
}

// 형식을 모르는 쪽도 사본을 만들 수 있다. 원소 ID가 없는 컨테이너는 이 표를 두지 않는다.
TEST(NetContainers_OpsCopyTheWholeContainer) {
    SystemAllocator allocator;
    const auto copies = [&](auto& source, auto&& check) noexcept {
        using Container = RemoveReferenceT<decltype(source)>;
        const RuntimeContainerOps& container = *detail::ContainerOpsOf<Container>();
        REQUIRE(container.values != nullptr);
        const RuntimeValueOps& values = container.values();
        REQUIRE((values.copy != nullptr && values.size == sizeof(Container)));
        alignas(Container) uint8 storage[sizeof(Container)];
        REQUIRE(detail::ConstructValue(values, storage, allocator));
        CHECK(values.copy(storage, &source, allocator));
        check(*reinterpret_cast<const Container*>(storage));
        values.destroy(storage);
    };
    NetList<int32> list(allocator);
    REQUIRE((list.TryPushBack(4) && list.TryPushBack(5)));
    REQUIRE(list.TryRemoveAt(0));
    copies(list, [&](const NetList<int32>& copy) noexcept {
        CHECK((copy.Size() == 1 && copy[0] == 5 && copy.IdAt(0) == list.IdAt(0)));
    });
    NetMap<int32, String> map(allocator);
    String text(allocator);
    REQUIRE(text.TryAssign("seven"));
    REQUIRE(map.InsertOrAssign(7, Move(text)));
    copies(map, [&](const NetMap<int32, String>& copy) noexcept {
        const String* found = copy.Find(7);
        CHECK((copy.Count() == 1 && found != nullptr && found->View() == StringView("seven")));
    });
    CHECK(detail::ContainerOpsOf<Array<int32>>()->values == nullptr);
}

// 복제 중인 필드에 복사해 넣으면 표시한다.
TEST(NetContainers_CopyingIntoAFieldMarks) {
    SystemAllocator allocator;
    Watched scene(allocator);
    NetList<int32> source(allocator);
    REQUIRE(source.TryPushBack(4));
    ReplicatedInventory& inventory = scene.Inventory();
    REQUIRE(rocks::detail::ValueOpsOf<NetList<int32>>().copy(&inventory.order, &source, allocator));
    CHECK(inventory.order.Size() == 1 && inventory.order[0] == 4 && scene.Took("order"));
}

TEST(NetContainers_CopyingTablesIntoAFieldMarks) {
    SystemAllocator allocator;
    Watched scene(allocator);
    NetSet<int32> tags(allocator);
    REQUIRE(tags.Add(4));
    NetMap<int32, String> labels(allocator);
    String text(allocator);
    REQUIRE(text.TryAssign("four"));
    REQUIRE(labels.InsertOrAssign(4, Move(text)));
    ReplicatedInventory& inventory = scene.Inventory();
    REQUIRE(rocks::detail::ValueOpsOf<NetSet<int32>>().copy(&inventory.tags, &tags, allocator));
    CHECK((inventory.tags.Count() == 1 && inventory.tags.Contains(4) && scene.Took("tags")));
    using Labels = NetMap<int32, String>;
    REQUIRE(rocks::detail::ValueOpsOf<Labels>().copy(&inventory.labels, &labels, allocator));
    CHECK((inventory.labels.Count() == 1 && scene.Took("labels")));
    CHECK((tags.Count() == 1 && labels.Count() == 1));
}

// 복사하다 멈추면 받는 쪽은 그대로이고 표시도 없다.
TEST(NetContainers_FailedCopiesLeaveTheFieldAlone) {
    SystemAllocator system;
    {
        rocks::test::NFailAllocator failing(system);
        Watched scene(system);
        ReplicatedInventory& inventory = scene.Inventory();
        REQUIRE(inventory.tags.Add(1));
        CHECK(scene.Took("tags"));
        REQUIRE(inventory.labels.InsertOrAssign(1, String(system)));
        CHECK(scene.Took("labels"));
        NetSet<int32> tags(system);
        NetMap<int32, String> labels(system);
        for (int32 key = 10; key < 16; ++key) {
            String text(system);
            REQUIRE(text.TryAssign("long enough to need its own allocation"));
            REQUIRE((tags.Add(key) && labels.InsertOrAssign(key, Move(text))));
        }

        const auto exhaust = [&](auto& field, const auto& source, StringView name) noexcept {
            using Container = RemoveReferenceT<decltype(field)>;
            const RuntimeValueOps& ops = rocks::detail::ValueOpsOf<Container>();
            uint32 failures = 0;
            for (uint32 attempt = 1; attempt < 64; ++attempt) {
                failing.FailOnAttempt(attempt);
                const auto copied = ops.copy(&field, &source, failing);
                failing.DisableFailure();
                if (copied) {
                    break;
                }

                ++failures;
                CHECK(copied.Error() == ErrorCode::OutOfMemory);
                CHECK((field.Count() == 1 && scene.TookNothing()));
            }

            CHECK((failures > 0 && field.Count() == source.Count() && scene.Took(name)));
        };
        exhaust(inventory.tags, tags, "tags");
        exhaust(inventory.labels, labels, "labels");
        // 원소의 메모리도 failing의 것이므로 먼저 비운다.
        inventory.tags = NetSet<int32>(system);
        inventory.labels = NetMap<int32, String>(system);
    }

    CHECK(system.Stats().liveAllocations == 0);
}

// 기반 Array가 줄어 ID가 원소보다 많아도 사본의 원소와 ID가 같다.
TEST(NetContainers_CopiesOfShrunkenArraysMatch) {
    SystemAllocator allocator;
    NetList<int32> source(allocator);
    for (const int32 value : {1, 2, 3}) {
        REQUIRE(source.TryPushBack(value));
    }

    REQUIRE(static_cast<Array<int32>&>(source).TryPopBack());
    NetList<int32> copy(allocator);
    REQUIRE(rocks::detail::ValueOpsOf<NetList<int32>>().copy(&copy, &source, allocator));
    REQUIRE(copy.Size() == 2);
    CHECK((copy[1] == 2 && copy.IdAt(0) == source.IdAt(0) && copy.IdAt(1) == source.IdAt(1)));
    REQUIRE((copy.TryPushBack(9) && source.TryPushBack(9)));
    CHECK(copy.IdAt(2) == source.IdAt(2));
}

TEST(NetContainers_KeyedElementsAreReadableByPosition) {
    SystemAllocator allocator;
    NetMap<int32, int32> map(allocator);
    NetSet<int32> set(allocator);
    for (int32 key : {5, 6, 7, 8}) {
        REQUIRE(map.Insert(key, key * 2));
        REQUIRE(set.Add(key));
    }

    CHECK(map.Erase(6) && set.Erase(6));
    REQUIRE(map.KeyAt(2) != nullptr && map.ValueAt(2) != nullptr && set.KeyAt(2) != nullptr);
    CHECK(*map.KeyAt(2) == 7 && *map.ValueAt(2) == 14 && *set.KeyAt(2) == 7);
    CHECK(map.KeyAt(1) == nullptr && map.ValueAt(1) == nullptr && set.KeyAt(1) == nullptr);
}

TEST(NetContainers_FailedChangesDoNotMark) {
    SystemAllocator system;
    {
        rocks::test::NFailAllocator failing(system);
        Watched scene(failing);
        ReplicatedInventory& inventory = scene.Inventory();
        // change가 될 때까지 할당을 하나씩 실패시킨다. 실패한 동안은 개수도 표시도 그대로다.
        const auto exhaust = [&](auto&& change, auto&& count) noexcept {
            const usize before = count();
            uint32 failures = 0;
            for (uint32 attempt = 1; attempt < 32; ++attempt) {
                failing.FailOnAttempt(attempt);
                const bool done = change();
                failing.DisableFailure();
                if (done) {
                    break;
                }

                ++failures;
                CHECK(count() == before && scene.TookNothing());
            }

            CHECK(failures > 0 && count() == before + 1);
            scene.sink.marks = 0;
        };
        exhaust([&]() noexcept { return static_cast<bool>(inventory.bytes.TryPushBack(1)); },
                [&]() noexcept { return inventory.bytes.Size(); });
        exhaust([&]() noexcept { return static_cast<bool>(inventory.order.TryInsert(1, 0)); },
                [&]() noexcept { return inventory.order.Size(); });
        exhaust([&]() noexcept { return static_cast<bool>(inventory.tags.Add(1)); },
                [&]() noexcept { return inventory.tags.Count(); });
        exhaust(
            [&]() noexcept {
                return static_cast<bool>(inventory.wounds.Insert(1, ReplicatedHit(failing)));
            },
            [&]() noexcept { return inventory.wounds.Count(); });
    }

    CHECK(system.Stats().liveAllocations == 0);
}

TEST(NetContainers_ResetReturnsTheStorage) {
    SystemAllocator system;
    NetArray<int32> array(system);
    NetList<int32> list(system);
    NetMap<int32, int32> map(system);
    NetSet<int32> set(system);
    REQUIRE(array.TryPushBack(1) && list.TryPushBack(1) && map.Insert(1, 1) && set.Add(1));
    CHECK(system.Stats().liveAllocations != 0);
    array.Reset();
    list.Reset();
    map.Reset();
    set.Reset();
    CHECK(system.Stats().liveAllocations == 0);
    REQUIRE(array.TryPushBack(2));
    CHECK(array.IdAt(0) == 2);
}

TEST(NetContainers_ReplacingTheContentMarks) {
    SystemAllocator allocator;
    Watched scene(allocator);
    ReplicatedInventory& inventory = scene.Inventory();
    REQUIRE(ReplaceWith(inventory.order, {3, 4}));
    CHECK(HasIds(inventory.order, Ids({3, 4})) && scene.Took("order"));
    CHECK(!ReplaceWith(inventory.order, {0}) && scene.TookNothing());
    const auto same = [](void*, usize, void*, void* value) noexcept {
        *static_cast<int32*>(value) = 5;
        return Result<void>::Success();
    };
    const RuntimeContainerOps& tags = *rocks::detail::ContainerOpsOf<NetSet<int32>>();
    REQUIRE(tags.replace(&inventory.tags, 1, allocator, nullptr, same));
    CHECK(inventory.tags.Contains(5) && scene.Took("tags"));
    CHECK(!tags.replace(&inventory.tags, 2, allocator, nullptr, same) && scene.TookNothing());
    const RuntimeContainerOps& wounds =
        *rocks::detail::ContainerOpsOf<NetMap<int32, ReplicatedHit>>();
    REQUIRE(wounds.replace(&inventory.wounds, 1, allocator, nullptr,
                           [](void*, usize, void* key, void* value) noexcept {
                               *static_cast<int32*>(key) = 2;
                               static_cast<ReplicatedHit*>(value)->damage = 6;
                               return Result<void>::Success();
                           }));
    CHECK(inventory.wounds.Find(2)->damage == 6 && scene.Took("wounds"));
}

TEST(NetContainers_EveryChangeMarksTheField) {
    SystemAllocator allocator;
    Watched scene(allocator);
    ReplicatedInventory& inventory = scene.Inventory();
    const auto changeSequence = [&](auto& list, StringView field) noexcept {
        REQUIRE(list.TryPushBack(1));
        CHECK(scene.Took(field));
        REQUIRE(list.TryPushBack(2));
        CHECK(scene.Took(field));
        REQUIRE(list.TrySet(0, 3));
        CHECK(scene.Took(field));
        REQUIRE(list.TryModify(0, [](auto& value) noexcept { ++value; }));
        CHECK(scene.Took(field));
        CHECK(!list.TrySet(7, 3) && !list.TryRemoveAt(7));
        REQUIRE(list.TryReserve(8));
        CHECK(list[0] == 4 && list.Last() == 2 && scene.TookNothing());
        REQUIRE(list.TryRemoveAt(0));
        CHECK(scene.Took(field));
        list.Clear();
        CHECK(scene.Took(field));
        list.Clear();
        list.Reset();
        CHECK(scene.TookNothing());
    };
    changeSequence(inventory.bytes, "bytes");
    changeSequence(inventory.order, "order");
    REQUIRE(inventory.order.TryInsert(5, 0));
    CHECK(scene.Took("order"));
    REQUIRE(inventory.order.TryPopBack());
    CHECK(scene.Took("order"));
    CHECK(!inventory.order.TryPopBack() && scene.TookNothing());

    // 대입은 받는 쪽과 비워진 쪽을 표시한다. 묶음은 옮겨 가지 않는다.
    NetList<int32> other(allocator);
    REQUIRE(other.TryPushBack(8));
    CHECK(scene.TookNothing());
    inventory.order = Move(other);
    CHECK(scene.Took("order"));
    REQUIRE(other.TryPushBack(8));
    CHECK(scene.TookNothing());
    NetList<int32> taken(Move(inventory.order));
    CHECK(scene.Took("order"));
    REQUIRE(taken.TryPushBack(1));
    CHECK(taken.Size() == 2 && scene.TookNothing());

    NetMap<int32, String>& labels = inventory.labels;
    REQUIRE(labels.Insert(1, String(allocator)));
    CHECK(scene.Took("labels"));
    REQUIRE(labels.Insert(1, String(allocator))); // 이미 있다
    CHECK(!labels.Erase(2) && labels.Find(1) != nullptr && scene.TookNothing());
    REQUIRE(labels.InsertOrAssign(1, String(allocator)));
    CHECK(scene.Took("labels"));
    REQUIRE(labels.TryModify(1, [](String& text) noexcept { CHECK(text.TryAssign("one")); }));
    CHECK(labels.Find(1)->View() == "one" && scene.Took("labels"));
    CHECK(ErrorOf(labels.TryModify(2, [](String&) noexcept {})) == ErrorCode::NotFound);
    REQUIRE(labels.EraseIf([](const auto&, const auto&) noexcept { return false; }));
    CHECK(scene.TookNothing());
    REQUIRE(labels.EraseIf([](const auto&, const auto&) noexcept { return true; }));
    CHECK(scene.Took("labels"));
    REQUIRE(labels.Insert(2, String(allocator)));
    CHECK(labels.Erase(2) && scene.Took("labels"));
    REQUIRE(labels.Insert(2, String(allocator)));
    labels.Clear();
    CHECK(scene.Took("labels"));
    labels.Reset();
    CHECK(scene.TookNothing());

    NetSet<int32>& tags = inventory.tags;
    REQUIRE(tags.Add(4));
    CHECK(scene.Took("tags"));
    REQUIRE(tags.Add(4));
    CHECK(!tags.Erase(5) && scene.TookNothing());
    CHECK(tags.Erase(4) && scene.Took("tags"));
    REQUIRE(tags.Add(4) && tags.Add(5));
    scene.sink.marks = 0;
    REQUIRE(tags.EraseIf([](const int32& tag) noexcept { return tag == 4; }));
    CHECK(tags.Count() == 1 && scene.Took("tags"));
    tags.Clear();
    CHECK(scene.Took("tags"));
}

TEST(NetContainers_ReflectionAndPathWritesReachTheContent) {
    SystemAllocator allocator;
    Watched scene(allocator);
    ReplicatedInventory& inventory = scene.Inventory();
    const TypeId type = TypeIdOf<ReplicatedInventory>();
    REQUIRE(inventory.order.TryPushBack(5) && inventory.order.TryPushBack(6));
    REQUIRE(inventory.labels.Insert(3, String(allocator)));
    ReplicatedHit hit(allocator);
    hit.damage = 7;
    REQUIRE(inventory.hits.TryPushBack(Move(hit)));
    ReplicatedHit wound(allocator);
    wound.damage = 8;
    REQUIRE(inventory.wounds.Insert(4, Move(wound)));
    scene.sink.marks = 0;

    REQUIRE(scene.Write(scene.object, type, "order[1]", scene.Int(60)));
    CHECK(inventory.order[1] == 60 && inventory.order.IdAt(1) == 2 && scene.Took("order"));
    REQUIRE(scene.Write(scene.object, type, "hits[0].damage", scene.Int(70)));
    CHECK(inventory.hits[0].damage == 70 && inventory.hits.IdAt(0) == 1 && scene.Took("hits"));

#if ROCKS_WITH_EDITOR_DATA
    // 통째로 떼어 다른 객체에 쓴다. 저장과 불러오기는 NetContainerGraphTests가 본다.
    auto lease = scene.types.Acquire(type);
    REQUIRE(lease);
    auto otherRoot = scene.Make<ReplicatedInventory>();
    ReplicatedInventory& other = scene.Get(otherRoot);
    for (const char* name : {"hits", "order", "labels", "tags", "bytes", "wounds"}) {
        const Guid fields[] = {Scene::IdOf(lease.Value(), StringView(name))};
        DetachedValue box(scene.registry.ObjectAllocator());
        REQUIRE(CaptureUndoValue(scene.registry, scene.access, scene.object, fields[0], box));
        DetachedValue* const boxes[] = {&box};
        REQUIRE(AssignDetachedValues(scene.registry, scene.access,
                                     UndoTarget{otherRoot.Handle(), fields, boxes, {}, {}}));
    }

    CHECK(scene.TookNothing()); // 다른 객체는 켜지 않았다
    CHECK(HasValues(other.order, {5, 60}) && HasIds(other.order, Ids({1, 2})));
    CHECK(other.hits.Size() == 1 && other.hits[0].damage == 70 && other.labels.Count() == 1);
    REQUIRE(other.wounds.Count() == 1);
    CHECK(other.wounds.Find(4)->damage == 8);
#endif
}

TEST(NetContainers_BindingFollowsTheObject) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registry.SetNetDirtySink(scene.access, &scene.sink));
    auto token = scene.types.Acquire(TypeIdOf<ReplicatedInventory>());
    REQUIRE(token);
    auto root = scene.Make<ReplicatedInventory>();
    const ObjectHandle object = root.Handle();
    REQUIRE(scene.Get(root).order.TryPushBack(1));
    CHECK(scene.TookNothing());
    REQUIRE(scene.registry.WatchNetDirty(scene.access, object));
    REQUIRE(scene.Get(root).order.TryPushBack(2));
    CHECK(scene.TookOnly(object, TypeIdOf<ReplicatedInventory>(), "order"));
    REQUIRE(scene.registry.UnwatchNetDirty(scene.access, object));
    REQUIRE(scene.Get(root).order.TryPushBack(3));
    CHECK(scene.TookNothing());

    // 타입이 바뀌면 새 객체 저장소의 컨테이너가 다시 묶인다.
    REQUIRE(scene.registry.WatchNetDirty(scene.access, object));
    REQUIRE(scene.types.RegisterRevision(scene.inventoryToken,
                                         GeneratedType<ReplicatedInventory>::Schema(),
                                         GeneratedType<ReplicatedInventory>::Ops()));
    auto next = scene.types.Acquire(TypeIdOf<ReplicatedInventory>());
    REQUIRE(next);
    REQUIRE(scene.registry.ReplaceRevision(scene.access, object, next.Value()));
    scene.sink.marks = 0;
    ReplicatedInventory& replaced = scene.Get(root);
    CHECK(HasValues(replaced.order, {1, 2, 3}));
    REQUIRE(replaced.order.TryPushBack(4) && replaced.tags.Add(1));
    CHECK(scene.sink.marks == 2 && scene.sink.objects[0] == object);
}

} // namespace net_containers_tests_file
