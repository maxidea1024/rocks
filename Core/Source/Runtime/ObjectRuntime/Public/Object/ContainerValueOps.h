#pragma once

#include <Base/TypeTraits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Optional.h>
#include <Object/GeneratedFieldAccess.h>
#include <Object/NetContainersForward.h>
#include <Object/OwnedReference.h>
#include <Object/ValueCopy.h>

namespace rocks {

// 원소 형식을 모르는 호출자가 컨테이너 값(Array·OrderedSet·OrderedMap·Optional·정적 배열·Registry
// 컨테이너)을 읽고 통째로 바꾸는 연산이다(Docs/Design/GameNetworking 6.16절 — 복제 직렬화기가
// 쓴다). C++ 형식마다 detail::ContainerOpsOf<T>()가 정적 표를 준다.
//
// key와 value는 원소 주소다. key는 Map과 identity가 ElementId인 컨테이너만 있고 나머지는 null이다.
namespace detail {
struct NetFieldBinding;
} // namespace detail

// 원소 단위로 복제하는 컨테이너(Object/NetContainers.h)의 원소를 알아보는 방법이다.
enum class RuntimeElementIdentity : uint8 {
    None,      // 보통 컨테이너. 필드를 통째로 보낸다
    Key,       // NetMap·NetSet. 키가 원소를 가리킨다
    ElementId, // NetArray·NetList. visit와 replace의 key가 uint32 ID의 주소다
};

struct RuntimeContainerOps {
    usize (*count)(const void* container) noexcept = nullptr;

    // 원소를 순회 순서로 넘긴다. visitor가 거짓을 돌려주면 멈추고 거짓이다. 순회 중 컨테이너를
    // 바꾸지 않는다.
    bool (*visit)(const void* container, void* user,
                  bool (*visitor)(void* user, const void* key,
                                  const void* value) noexcept) noexcept = nullptr;

    // 내용을 원소 count개로 바꾼다. 원소마다 기본값을 만들어 fill에 넘기고, 모두 성공한 뒤에
    // 바꾸므로 실패하면 이전 내용이 남는다. allocator는 자기 allocator가 없는
    // 컨테이너(Optional·정적 배열)의 원소가 쓴다. identity가 있는 컨테이너는 묶인 필드를 표시한다.
    // 오류: fill의 오류, 할당 실패, 겹치는 키는 InvalidArgument, Optional에 둘 이상이거나 정적
    // 배열의 원소 수와 다르면 InvalidArgument, 나올 수 없는 원소 ID도 InvalidArgument.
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

    RuntimeElementIdentity identity = RuntimeElementIdentity::None;

    // identity가 있는 컨테이너에 변경을 표시할 필드를 알려 준다(ObjectRegistry::WatchNetDirty).
    // 보통 컨테이너면 null이다.
    void (*bind)(void* container, const detail::NetFieldBinding& binding) noexcept = nullptr;

    // 강한 참조가 있어 Registry를 거쳐야 하는 컨테이너의 바꾸기다: ObjectRefArray·ObjectRefMap·
    // StructRefArray와, 옮길 수 없는 원소의 정적 배열. 그 밖은 null이고 이것이 있으면 replace가
    // null이다. 호출자는 owner.object의 Borrow를 쥔다.
    //
    // ObjectRefArray·ObjectRefMap의 value는 ObjectHandle의 주소다. 나머지는 컨테이너 안 원소의
    // 주소이고, 그 안의 ObjectRef는 받은 owner로 assignElement나 멤버의 assignReference를 불러
    // 쓴다. fill이 도는 동안만 owner.element가 그 원소를 가리킨다.
    //
    // 실패하면 ObjectRefArray는 이전 내용이 남고, 나머지는 앞의 원소가 바뀌어 있을 수 있다. 다시
    // 부르면 이어서 맞춘다. StructRefArray의 원소는 다시 쓰므로 주소가 유지된다. 오류: replace의
    // 오류, ObjectRegistry의 참조 쓰기 오류, 통지를 받은 코드가 같은 컨테이너를 바꾸면 Busy.
    //
    // 사용 예:
    //   ops.replaceOwned(&mesh.children, owner, 2, allocator, &handles,
    //                    [](void* user, usize index, void*, void* value) noexcept {
    //                        *static_cast<ObjectHandle*>(value) =
    //                            static_cast<const ObjectHandle*>(user)[index];
    //                        return Result<void>::Success();
    //                    });
    Result<void> (*replaceOwned)(void* container, RuntimeReferenceOwner& owner, usize count,
                                 Allocator& allocator, void* user,
                                 FillFunction fill) noexcept = nullptr;

    // 원소가 ObjectRef인 정적 배열의 원소를 쓴다. 그 밖은 null이다.
    RuntimeReferenceAssignFunction assignElement = nullptr;

    // identity가 Key인 컨테이너에서 from부터 첫 원소의 자리 번호다(KeyAt·ValueAt에 넘기는 번호).
    // 더 없으면 끝 번호다. 자리는 visit가 넘기는 순서로 커진다. 다른 컨테이너는 순서가 곧 자리이고
    // null이다.
    usize (*nextPosition)(const void* container, usize from) noexcept = nullptr;

    // identity가 있는 컨테이너의 사본을 만드는 연산이다. 받은 값을 쓰기 전의 원소를 남길 때 쓴다.
    // 복사할 수 없는 원소면 그 표의 copy가 null이다. 보통 컨테이너면 null이다.
    const RuntimeValueOps& (*values)() noexcept = nullptr;
};

namespace detail {

// 형식별 구현이다. 컨테이너가 아니면 Supported가 거짓이다.
template <class T>
struct ContainerValueAccess {
    static constexpr bool Supported = false;
};

struct PlainContainerAccess {
    static constexpr RuntimeElementIdentity Identity = RuntimeElementIdentity::None;
    // 바꾸기가 Replace가 아니라 ReplaceOwned다.
    static constexpr bool Owned = false;
    static constexpr RuntimeReferenceAssignFunction AssignElement = nullptr;
};

template <class E>
struct ContainerValueAccess<Array<E>> : PlainContainerAccess {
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
struct ContainerValueAccess<OrderedSet<K, Hasher, KeyEqual>> : PlainContainerAccess {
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
struct ContainerValueAccess<OrderedMap<K, V, Hasher, KeyEqual>> : PlainContainerAccess {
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
struct ContainerValueAccess<Optional<E>> : PlainContainerAccess {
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
struct ContainerValueAccess<E[N]> : PlainContainerAccess {
    static constexpr bool Supported = !IsArrayV<E>;
    // 바꾸기는 새 원소를 옮겨 넣는다. 옮길 수 없는 원소(ObjectRef를 담은 것)는 제자리에 쓴다.
    static constexpr bool Owned = !(IsNothrowMoveConstructibleV<E> && IsNothrowMoveAssignableV<E>);
    static constexpr RuntimeReferenceAssignFunction AssignElement = ReferenceAssignOf<E>();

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

    static Result<void> ReplaceOwned(E (&container)[N], RuntimeReferenceOwner&, usize count,
                                     Allocator&, void* user,
                                     RuntimeContainerOps::FillFunction fill) noexcept {
        if (count != N) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize index = 0; index < N; ++index) {
            if (auto filled = fill(user, index, nullptr, &container[index]); !filled) {
                return filled;
            }
        }

        return Result<void>::Success();
    }
};

struct OwnedContainerAccess : PlainContainerAccess {
    static constexpr bool Supported = true;
    static constexpr bool Owned = true;
};

template <class T>
struct ContainerValueAccess<ObjectRefArray<T>> : OwnedContainerAccess {
    static usize Count(const ObjectRefArray<T>& container) noexcept {
        return container.Size();
    }

    template <class Visitor>
    static bool Visit(const ObjectRefArray<T>& container, Visitor&& visitor) noexcept {
        for (const ObjectHandle& element : container.View()) {
            if (!visitor(nullptr, &element)) {
                return false;
            }
        }

        return true;
    }

    static Result<void> ReplaceOwned(ObjectRefArray<T>& container, RuntimeReferenceOwner& owner,
                                     usize count, Allocator&, void* user,
                                     RuntimeContainerOps::FillFunction fill) noexcept {
        Array<ObjectHandle> targets(container.GetAllocator());
        if (auto sized = targets.TryResize(count); !sized) {
            return sized;
        }

        bool same = container.Size() == count;
        for (usize index = 0; index < count; ++index) {
            if (auto filled = fill(user, index, nullptr, &targets[index]); !filled) {
                return filled;
            }

            same = same && container[index] == targets[index];
        }

        return same ? Result<void>::Success()
                    : owner.registry->AssignReferences(*owner.access, owner.object, container,
                                                       targets.View());
    }
};

template <class K, class T>
struct ContainerValueAccess<ObjectRefMap<K, T>> : OwnedContainerAccess {
    using Container = ObjectRefMap<K, T>;
    using Values = typename Container::MapType;

    static usize Count(const Container& container) noexcept {
        return container.Count();
    }

    template <class Visitor>
    static bool Visit(const Container& container, Visitor&& visitor) noexcept {
        return ContainerValueAccess<Values>::Visit(container.View(),
                                                   static_cast<Visitor&&>(visitor));
    }

    static Result<void> ReplaceOwned(Container& container, RuntimeReferenceOwner& owner,
                                     usize count, Allocator& allocator, void* user,
                                     RuntimeContainerOps::FillFunction fill) noexcept {
        Values wanted(container.GetAllocator());
        if (auto made = ContainerValueAccess<Values>::Replace(wanted, count, allocator, user, fill);
            !made) {
            return made;
        }

        // 지울 키는 바꾸기 전에 모은다. 지우는 데에는 메모리가 들지 않는다.
        Array<K> removed(container.GetAllocator());
        for (const auto& entry : container.View()) {
            if (wanted.Contains(entry.key)) {
                continue;
            }

            auto key = ObjectRefMapKey<K>::Make(container.GetAllocator(), entry.key);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            if (auto pushed = removed.TryPushBack(Move(key.Value())); !pushed) {
                return pushed;
            }
        }

        for (const auto& entry : wanted) {
            const ObjectHandle* existing = container.Find(entry.key);
            if (existing != nullptr && *existing == entry.value) {
                continue;
            }

            if (auto set = owner.registry->SetMapReference(*owner.access, owner.object, container,
                                                           entry.key, entry.value);
                !set) {
                return set;
            }
        }

        for (const K& key : removed) {
            auto erased =
                owner.registry->EraseMapReference(*owner.access, owner.object, container, key);
            if (!erased && erased.Error() != ErrorCode::NotFound) {
                return erased;
            }
        }

        return Result<void>::Success();
    }
};

template <class S>
struct ContainerValueAccess<StructRefArray<S>> : OwnedContainerAccess {
    using Container = StructRefArray<S>;

    static usize Count(const Container& container) noexcept {
        return container.Size();
    }

    template <class Visitor>
    static bool Visit(const Container& container, Visitor&& visitor) noexcept {
        for (usize index = 0; index < container.Size(); ++index) {
            if (!visitor(nullptr, &container[index])) {
                return false;
            }
        }

        return true;
    }

    static Result<void> ReplaceOwned(Container& container, RuntimeReferenceOwner& owner,
                                     usize count, Allocator&, void* user,
                                     RuntimeContainerOps::FillFunction fill) noexcept {
        const usize before = container.Size();
        for (usize added = before; added < count; ++added) {
            if (auto made = owner.registry->AddElement(*owner.access, owner.object, container);
                !made) {
                (void)Truncate(container, owner, before);
                return Result<void>::Failure(made.Error());
            }
        }

        for (usize index = 0; index < count; ++index) {
            // 통지를 받은 코드가 줄였을 수 있다.
            if (index >= container.Size()) {
                return Result<void>::Failure(ErrorCode::Busy);
            }

            const StructElementLocation location = StructRefArrayAccess::Location(container, index);
            owner.element = &location;
            auto filled = fill(user, index, nullptr, &container[index]);
            owner.element = nullptr;
            if (!filled) {
                return filled;
            }
        }

        return Truncate(container, owner, count);
    }

private:
    static Result<void> Truncate(Container& container, const RuntimeReferenceOwner& owner,
                                 usize count) noexcept {
        for (usize size = container.Size(); size > count; --size) {
            if (auto removed = owner.registry->RemoveElementAt(*owner.access, owner.object,
                                                               container, size - 1);
                !removed) {
                return removed;
            }
        }

        return Result<void>::Success();
    }
};

// 저장된 ID와 함께 원소를 넘긴다. 바꿀 때는 받은 ID를 그대로 갖는다.
template <class Container, class E>
struct NetSequenceAccess {
    static constexpr bool Supported = true;
    static constexpr bool Owned = false;
    static constexpr RuntimeReferenceAssignFunction AssignElement = nullptr;
    static constexpr RuntimeElementIdentity Identity = RuntimeElementIdentity::ElementId;

    static usize Count(const Container& container) noexcept {
        return container.Size();
    }

    template <class Visitor>
    static bool Visit(const Container& container, Visitor&& visitor) noexcept {
        for (usize index = 0; index < container.Size(); ++index) {
            const uint32 id = container.IdAt(index);
            if (!visitor(&id, &container[index])) {
                return false;
            }
        }

        return true;
    }

    static Result<void> Replace(Container& container, usize count, Allocator&, void* user,
                                RuntimeContainerOps::FillFunction fill) noexcept {
        Allocator& allocator = container.GetAllocator();
        Array<E> elements(allocator);
        Array<uint32> ids(allocator);
        if (auto reserved = elements.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto reserved = ids.TryReserve(count); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < count; ++index) {
            uint32 id = 0;
            E element = MakeAllocatedValue<E>(allocator);
            if (auto filled = fill(user, index, &id, &element); !filled) {
                return filled;
            }

            if (!ContainerValueAccess<Container>::IsReceivableId(id)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto pushed = elements.TryPushBack(Move(element)); !pushed) {
                return pushed;
            }

            if (auto pushed = ids.TryPushBack(id); !pushed) {
                return pushed;
            }
        }

        ContainerValueAccess<Container>::Adopt(container, Move(elements), Move(ids));
        return Result<void>::Success();
    }
};

template <class E>
struct ContainerValueAccess<NetArray<E>> : NetSequenceAccess<NetArray<E>, E> {
    static bool IsReceivableId(uint32 id) noexcept {
        return id != 0 && id <= NetArray<E>::MaxReceivedId;
    }

    static void Adopt(NetArray<E>& container, Array<E>&& elements, Array<uint32>&& ids) noexcept {
        container.Adopt(Move(elements), Move(ids));
    }
};

template <class E>
struct ContainerValueAccess<NetList<E>> : NetSequenceAccess<NetList<E>, E> {
    static bool IsReceivableId(uint32 id) noexcept {
        return id != 0 && id <= NetList<E>::MaxReceivedId;
    }

    static void Adopt(NetList<E>& container, Array<E>&& elements, Array<uint32>&& ids) noexcept {
        container.Adopt(Move(elements), Move(ids));
    }
};

template <class K, class V>
struct ContainerValueAccess<NetMap<K, V>> : ContainerValueAccess<OrderedMap<K, V>> {
    static constexpr RuntimeElementIdentity Identity = RuntimeElementIdentity::Key;

    static Result<void> Replace(NetMap<K, V>& container, usize count, Allocator& allocator,
                                void* user, RuntimeContainerOps::FillFunction fill) noexcept {
        auto replaced = ContainerValueAccess<OrderedMap<K, V>>::Replace(container, count, allocator,
                                                                        user, fill);
        if (replaced) {
            container.MarkNetChanged();
        }

        return replaced;
    }
};

template <class K>
struct ContainerValueAccess<NetSet<K>> : ContainerValueAccess<OrderedSet<K>> {
    static constexpr RuntimeElementIdentity Identity = RuntimeElementIdentity::Key;

    static Result<void> Replace(NetSet<K>& container, usize count, Allocator& allocator, void* user,
                                RuntimeContainerOps::FillFunction fill) noexcept {
        auto replaced =
            ContainerValueAccess<OrderedSet<K>>::Replace(container, count, allocator, user, fill);
        if (replaced) {
            container.MarkNetChanged();
        }

        return replaced;
    }
};

template <class T>
constexpr auto ContainerBindFunction() noexcept
    -> void (*)(void*, const NetFieldBinding&) noexcept {
    if constexpr (ContainerValueAccess<T>::Identity == RuntimeElementIdentity::None) {
        return nullptr;
    } else {
        return [](void* container, const NetFieldBinding& binding) noexcept {
            static_cast<T*>(container)->BindNetField(binding);
        };
    }
}

template <class T>
constexpr auto ContainerPositionFunction() noexcept -> usize (*)(const void*, usize) noexcept {
    if constexpr (ContainerValueAccess<T>::Identity == RuntimeElementIdentity::Key) {
        return [](const void* container, usize from) noexcept {
            const T& target = *static_cast<const T*>(container);
            while (from < target.EntryLimit() && target.KeyAt(from) == nullptr) {
                ++from;
            }

            return from;
        };
    } else {
        return nullptr;
    }
}

template <class T>
constexpr auto ContainerValuesFunction() noexcept -> const RuntimeValueOps& (*)() noexcept {
    if constexpr (ContainerValueAccess<T>::Identity == RuntimeElementIdentity::None) {
        return nullptr;
    } else {
        return &ValueOpsOf<T>;
    }
}

template <class T>
constexpr auto ContainerReplaceFunction() noexcept
    -> Result<void> (*)(void*, usize, Allocator&, void*,
                        RuntimeContainerOps::FillFunction) noexcept {
    if constexpr (ContainerValueAccess<T>::Owned) {
        return nullptr;
    } else {
        return [](void* container, usize count, Allocator& allocator, void* user,
                  RuntimeContainerOps::FillFunction fill) noexcept -> Result<void> {
            return ContainerValueAccess<T>::Replace(*static_cast<T*>(container), count, allocator,
                                                    user, fill);
        };
    }
}

template <class T>
constexpr auto ContainerReplaceOwnedFunction() noexcept
    -> Result<void> (*)(void*, RuntimeReferenceOwner&, usize, Allocator&, void*,
                        RuntimeContainerOps::FillFunction) noexcept {
    if constexpr (!ContainerValueAccess<T>::Owned) {
        return nullptr;
    } else {
        return [](void* container, RuntimeReferenceOwner& owner, usize count, Allocator& allocator,
                  void* user, RuntimeContainerOps::FillFunction fill) noexcept -> Result<void> {
            return ContainerValueAccess<T>::ReplaceOwned(*static_cast<T*>(container), owner, count,
                                                         allocator, user, fill);
        };
    }
}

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
            ContainerReplaceFunction<T>(),
            Access::Identity,
            ContainerBindFunction<T>(),
            ContainerReplaceOwnedFunction<T>(),
            Access::AssignElement,
            ContainerPositionFunction<T>(),
            ContainerValuesFunction<T>()};
        return &Ops;
    } else {
        return nullptr;
    }
}

} // namespace detail
} // namespace rocks
