#pragma once

#include <Base/TypeTraits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Optional.h>
#include <Object/GeneratedFieldAccess.h>

namespace rocks {

// 원소 형식을 모르는 호출자가 컨테이너 값(Array·OrderedSet·OrderedMap·Optional·정적 배열)을 읽고
// 통째로 바꾸는 연산이다(Docs/Design/GameNetworking 6.16절 — 복제 직렬화기가 쓴다). C++ 형식마다
// detail::ContainerOpsOf<T>()가 정적 표를 준다.
//
// key와 value는 원소 주소다. Map만 key가 있고 나머지는 null이다.
struct RuntimeContainerOps {
    usize (*count)(const void* container) noexcept = nullptr;

    // 원소를 순회 순서로 넘긴다. visitor가 거짓을 돌려주면 멈추고 거짓이다. 순회 중 컨테이너를
    // 바꾸지 않는다.
    bool (*visit)(const void* container, void* user,
                  bool (*visitor)(void* user, const void* key,
                                  const void* value) noexcept) noexcept = nullptr;

    // 내용을 원소 count개로 바꾼다. 원소마다 기본값을 만들어 fill에 넘기고, 모두 성공한 뒤에
    // 바꾸므로 실패하면 이전 내용이 남는다. allocator는 자기 allocator가 없는
    // 컨테이너(Optional·정적 배열)의 원소가 쓴다. 오류: fill의 오류, 할당 실패, 겹치는 키는
    // InvalidArgument, Optional에 둘 이상이거나 정적 배열의 원소 수와 다르면 InvalidArgument.
    //
    // 사용 예:
    //   ops.replace(&names, 2, allocator, &source,
    //               [](void* user, usize index, void*, void* value) noexcept {
    //                   auto& from = *static_cast<Source*>(user);
    //                   return static_cast<String*>(value)->TryAssign(from.At(index));
    //               });
    using FillFunction = Result<void> (*)(void* user, usize index, void* key, void* value) noexcept;
    Result<void> (*replace)(void* container, usize count, Allocator& allocator, void* user,
                            FillFunction fill) noexcept = nullptr;
};

namespace detail {

// 형식별 구현이다. 컨테이너가 아니면 Supported가 거짓이다.
template <class T>
struct ContainerValueAccess {
    static constexpr bool Supported = false;
};

template <class E>
struct ContainerValueAccess<Array<E>> {
    static constexpr bool Supported = true;

    static usize Count(const Array<E>& container) noexcept {
        return container.Size();
    }

    template <class Visitor>
    static bool Visit(const Array<E>& container, Visitor&& visitor) noexcept {
        for (const E& element : container) {
            if (!visitor(nullptr, &element)) {
                return false;
            }
        }

        return true;
    }

    static Result<void> Replace(Array<E>& container, usize count, Allocator&, void* user,
                                RuntimeContainerOps::FillFunction fill) noexcept {
        Array<E> replacement(container.GetAllocator());
        if (auto reserved = replacement.TryReserve(count); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < count; ++index) {
            E element = MakeAllocatedValue<E>(container.GetAllocator());
            if (auto filled = fill(user, index, nullptr, &element); !filled) {
                return filled;
            }

            if (auto pushed = replacement.TryPushBack(Move(element)); !pushed) {
                return pushed;
            }
        }

        container = Move(replacement);
        return Result<void>::Success();
    }
};

template <class K, class Hasher, class KeyEqual>
struct ContainerValueAccess<OrderedSet<K, Hasher, KeyEqual>> {
    using Container = OrderedSet<K, Hasher, KeyEqual>;
    static constexpr bool Supported = true;

    static usize Count(const Container& container) noexcept {
        return container.Count();
    }

    template <class Visitor>
    static bool Visit(const Container& container, Visitor&& visitor) noexcept {
        for (const K& element : container) {
            if (!visitor(nullptr, &element)) {
                return false;
            }
        }

        return true;
    }

    static Result<void> Replace(Container& container, usize count, Allocator&, void* user,
                                RuntimeContainerOps::FillFunction fill) noexcept {
        Container replacement(container.GetAllocator());
        if (auto reserved = replacement.Reserve(count); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < count; ++index) {
            K element = MakeAllocatedValue<K>(container.GetAllocator());
            if (auto filled = fill(user, index, nullptr, &element); !filled) {
                return filled;
            }

            auto added = replacement.Add(Move(element));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (replacement.Count() != index + 1) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        container = Move(replacement);
        return Result<void>::Success();
    }
};

template <class K, class V, class Hasher, class KeyEqual>
struct ContainerValueAccess<OrderedMap<K, V, Hasher, KeyEqual>> {
    using Container = OrderedMap<K, V, Hasher, KeyEqual>;
    static constexpr bool Supported = true;

    static usize Count(const Container& container) noexcept {
        return container.Count();
    }

    template <class Visitor>
    static bool Visit(const Container& container, Visitor&& visitor) noexcept {
        for (const auto& entry : container) {
            if (!visitor(&entry.key, &entry.value)) {
                return false;
            }
        }

        return true;
    }

    static Result<void> Replace(Container& container, usize count, Allocator&, void* user,
                                RuntimeContainerOps::FillFunction fill) noexcept {
        Container replacement(container.GetAllocator());
        if (auto reserved = replacement.Reserve(count); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < count; ++index) {
            K key = MakeAllocatedValue<K>(container.GetAllocator());
            V value = MakeAllocatedValue<V>(container.GetAllocator());
            if (auto filled = fill(user, index, &key, &value); !filled) {
                return filled;
            }

            auto added = replacement.Insert(Move(key), Move(value));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (replacement.Count() != index + 1) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        container = Move(replacement);
        return Result<void>::Success();
    }
};

template <class E>
struct ContainerValueAccess<Optional<E>> {
    static constexpr bool Supported = true;

    static usize Count(const Optional<E>& container) noexcept {
        return container.HasValue() ? 1 : 0;
    }

    template <class Visitor>
    static bool Visit(const Optional<E>& container, Visitor&& visitor) noexcept {
        return !container.HasValue() || visitor(nullptr, &container.Value());
    }

    static Result<void> Replace(Optional<E>& container, usize count, Allocator& allocator,
                                void* user, RuntimeContainerOps::FillFunction fill) noexcept {
        if (count > 1) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (count == 0) {
            container.Reset();
            return Result<void>::Success();
        }

        E element = MakeAllocatedValue<E>(allocator);
        if (auto filled = fill(user, 0, nullptr, &element); !filled) {
            return filled;
        }

        container = Move(element);
        return Result<void>::Success();
    }
};

template <class E, usize N>
struct ContainerValueAccess<E[N]> {
    // 바꾸기는 새 원소를 옮겨 넣는다. 옮길 수 없는 원소(ObjectRef를 담은 것)는 Registry를 거쳐 써야
    // 하므로 표를 주지 않는다.
    static constexpr bool Supported = IsNothrowMoveConstructibleV<E> && IsNothrowMoveAssignableV<E>;

    static usize Count(const E (&)[N]) noexcept {
        return N;
    }

    template <class Visitor>
    static bool Visit(const E (&container)[N], Visitor&& visitor) noexcept {
        for (const E& element : container) {
            if (!visitor(nullptr, &element)) {
                return false;
            }
        }

        return true;
    }

    static Result<void> Replace(E (&container)[N], usize count, Allocator& allocator, void* user,
                                RuntimeContainerOps::FillFunction fill) noexcept {
        if (count != N) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Array<E> replacement(allocator);
        if (auto filled =
                ContainerValueAccess<Array<E>>::Replace(replacement, count, allocator, user, fill);
            !filled) {
            return filled;
        }

        for (usize index = 0; index < N; ++index) {
            container[index] = Move(replacement[index]);
        }

        return Result<void>::Success();
    }
};

// T의 컨테이너 연산 표다(정적 수명). 컨테이너가 아니면 null이다.
//
// 사용 예:
//   const RuntimeContainerOps* ops = detail::ContainerOpsOf<Array<int32>>();
template <class T>
const RuntimeContainerOps* ContainerOpsOf() noexcept {
    using Access = ContainerValueAccess<T>;
    if constexpr (Access::Supported) {
        static constexpr RuntimeContainerOps Ops{
            [](const void* container) noexcept -> usize {
                return Access::Count(*static_cast<const T*>(container));
            },
            [](const void* container, void* user,
               bool (*visitor)(void*, const void*, const void*) noexcept) noexcept -> bool {
                return Access::Visit(*static_cast<const T*>(container),
                                     [&](const void* key, const void* value) noexcept {
                                         return visitor(user, key, value);
                                     });
            },
            [](void* container, usize count, Allocator& allocator, void* user,
               RuntimeContainerOps::FillFunction fill) noexcept -> Result<void> {
                return Access::Replace(*static_cast<T*>(container), count, allocator, user, fill);
            }};
        return &Ops;
    } else {
        return nullptr;
    }
}

} // namespace detail
} // namespace rocks
