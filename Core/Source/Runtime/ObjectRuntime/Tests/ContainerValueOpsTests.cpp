#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Object/ContainerValueOps.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::test {
namespace container_value_ops_tests_file {

constexpr usize NoFailure = ~usize{0};

struct Pinned {
    int32 number = 0;
    ObjectRef<Object> target;
};

// failAt번째 원소에서 오류를 돌려준다. 값은 base + index다.
struct NumberSource {
    int32 base = 0;
    usize failAt = NoFailure;
    bool sameKeys = false;
};

Result<void> FillNumber(void* user, usize index, void* key, void* value) noexcept {
    const auto& source = *static_cast<const NumberSource*>(user);
    if (index == source.failAt) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const int32 number = source.base + (source.sameKeys ? 0 : static_cast<int32>(index));
    if (key != nullptr) {
        *static_cast<int32*>(key) = number;
    }

    *static_cast<int32*>(value) = number * (key != nullptr ? 10 : 1);
    return Result<void>::Success();
}

int64 SumOf(const RuntimeContainerOps& ops, const void* container) noexcept {
    int64 sum = 0;
    CHECK(ops.visit(container, &sum, [](void* user, const void* key, const void* value) noexcept {
        *static_cast<int64*>(user) += *static_cast<const int32*>(value);
        if (key != nullptr) {
            *static_cast<int64*>(user) += *static_cast<const int32*>(key);
        }

        return true;
    }));
    return sum;
}

bool StopsAtTheFirst(const RuntimeContainerOps& ops, const void* container) noexcept {
    usize visited = 0;
    const bool finished =
        ops.visit(container, &visited, [](void* user, const void*, const void*) noexcept {
            ++*static_cast<usize*>(user);
            return false;
        });
    return !finished && visited == 1;
}

TEST(ContainerValueOps_ArraySetAndMap) {
    SystemAllocator system;
    Array<int32> array(system);
    OrderedSet<int32> set(system);
    OrderedMap<int32, int32> map(system);
    struct Case {
        const RuntimeContainerOps* ops;
        void* container;
        int64 sum;
    };
    const Case cases[] = {{detail::ContainerOpsOf<Array<int32>>(), &array, 6},
                          {detail::ContainerOpsOf<OrderedSet<int32>>(), &set, 6},
                          {detail::ContainerOpsOf<OrderedMap<int32, int32>>(), &map, 66}};
    for (const Case& entry : cases) {
        CHECK(entry.ops->count(entry.container) == 0);
        CHECK(SumOf(*entry.ops, entry.container) == 0);
        NumberSource source{.base = 1};
        CHECK(entry.ops->replace(entry.container, 3, system, &source, &FillNumber));
        CHECK(entry.ops->count(entry.container) == 3);
        CHECK(SumOf(*entry.ops, entry.container) == entry.sum);
        CHECK(StopsAtTheFirst(*entry.ops, entry.container));

        // 중간에 실패하면 이전 내용이 남는다.
        source = {.base = 50, .failAt = 2};
        CHECK(entry.ops->replace(entry.container, 4, system, &source, &FillNumber).Error() ==
              ErrorCode::CorruptData);
        CHECK(SumOf(*entry.ops, entry.container) == entry.sum);

        source = {.base = 50};
        CHECK(entry.ops->replace(entry.container, 0, system, &source, &FillNumber));
        CHECK(entry.ops->count(entry.container) == 0);
    }
}

TEST(ContainerValueOps_RepeatedKeysAreRejected) {
    SystemAllocator system;
    OrderedSet<int32> set(system);
    OrderedMap<int32, int32> map(system);
    CHECK(set.Add(9));
    CHECK(map.Insert(9, 9));
    NumberSource source{.base = 1, .sameKeys = true};
    CHECK(detail::ContainerOpsOf<OrderedSet<int32>>()
              ->replace(&set, 2, system, &source, &FillNumber)
              .Error() == ErrorCode::InvalidArgument);
    const RuntimeContainerOps& mapOps = *detail::ContainerOpsOf<OrderedMap<int32, int32>>();
    CHECK(mapOps.replace(&map, 2, system, &source, &FillNumber).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(set.Count() == 1 && set.Contains(9));
    CHECK(map.Count() == 1 && map.Contains(9));
}

TEST(ContainerValueOps_OptionalAndStaticArray) {
    SystemAllocator system;
    const RuntimeContainerOps& optionalOps = *detail::ContainerOpsOf<Optional<int32>>();
    Optional<int32> optional;
    NumberSource source{.base = 7};
    CHECK(optionalOps.replace(&optional, 1, system, &source, &FillNumber));
    CHECK(optional.HasValue() && optional.Value() == 7 && optionalOps.count(&optional) == 1);
    CHECK(StopsAtTheFirst(optionalOps, &optional));
    CHECK(optionalOps.replace(&optional, 2, system, &source, &FillNumber).Error() ==
          ErrorCode::InvalidArgument);
    source.failAt = 0;
    CHECK(!optionalOps.replace(&optional, 1, system, &source, &FillNumber));
    CHECK(optional.HasValue());
    CHECK(optionalOps.replace(&optional, 0, system, &source, &FillNumber));
    CHECK(!optional.HasValue() && optionalOps.count(&optional) == 0);

    const RuntimeContainerOps& arrayOps = *detail::ContainerOpsOf<int32[3]>();
    int32 numbers[3] = {1, 2, 3};
    source = {.base = 10, .failAt = 2};
    CHECK(!arrayOps.replace(&numbers, 3, system, &source, &FillNumber));
    CHECK(numbers[0] == 1 && numbers[2] == 3);
    source.failAt = NoFailure;
    CHECK(arrayOps.replace(&numbers, 2, system, &source, &FillNumber).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(arrayOps.replace(&numbers, 3, system, &source, &FillNumber));
    CHECK(SumOf(arrayOps, &numbers) == 33 && arrayOps.count(&numbers) == 3);

    CHECK(detail::ContainerOpsOf<int32>() == nullptr);
    CHECK(detail::ContainerOpsOf<String>() == nullptr);
    // 옮길 수 없는 원소의 정적 배열은 소유 객체를 받아 제자리에 쓴다(OwnedContainerOpsTests).
    const RuntimeContainerOps& references = *detail::ContainerOpsOf<ObjectRef<Object>[2]>();
    CHECK(references.replace == nullptr && references.replaceOwned != nullptr);
    CHECK(references.assignElement != nullptr);
    const RuntimeContainerOps& pinned = *detail::ContainerOpsOf<Pinned[2]>();
    CHECK(pinned.replace == nullptr && pinned.replaceOwned != nullptr);
    CHECK(pinned.assignElement == nullptr && arrayOps.replaceOwned == nullptr);
}

TEST(ContainerValueOps_AllocationFailureKeepsTheContent) {
    SystemAllocator system;
    NFailAllocator failing(system);
    Array<String> names(failing);
    const RuntimeContainerOps& ops = *detail::ContainerOpsOf<Array<String>>();
    const auto fill = [](void* user, usize, void*, void* value) noexcept {
        return static_cast<String*>(value)->TryAssign(*static_cast<const char* const*>(user));
    };
    const char* text = "old";
    CHECK(ops.replace(&names, 2, system, &text, fill));
    text = "new";
    uint64 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto replaced = ops.replace(&names, 2, system, &text, fill);
        failing.DisableFailure();
        if (replaced) {
            break;
        }

        ++failures;
        CHECK(replaced.Error() == ErrorCode::OutOfMemory);
        CHECK(names.Size() == 2 && names[1].View() == "old");
    }

    CHECK(failures > 0);
    CHECK(names[0].View() == "new");
}

} // namespace container_value_ops_tests_file
} // namespace rocks::test
