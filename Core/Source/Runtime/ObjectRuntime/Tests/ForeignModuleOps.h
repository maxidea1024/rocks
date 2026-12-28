#pragma once

#include <Object/GeneratedFieldCodec.h>
#include <Object/GeneratedPathAccess.h>
#include <Object/NativeTypeName.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefMap.h>
#include <Object/PreparedReferences.h>
#include <Object/ValueCopy.h>

// 다른 모듈이 만든 연산 표를 흉내 낸다(Docs/Design/ChangeNotification.ko.md CN-D32 "모듈 사이의
// 같은 형식"). 시험 프로그램은 Monolithic이라 형식마다 표가 하나이고 이름도 비어 있다. 그래서
// Module 번호마다 키(생성 키가 없는 형식)·함수 주소·표 주소가 다른 사본과, 그 사본을 쓰는 필드 경로
// thunk를 만든다. Named가 거짓이면 형식 이름을 비운다(이름으로 같다고 볼 수 없는 표).
namespace rocks::foreign_module_test {

// Module의 값 교환을 부른 수다(게시가 지금 모듈의 표를 썼는지 본다).
template <int Module>
inline int32 swapCount = 0;

// Module의 참조 Map 사본 연산(replaceMatching)을 부른 수다(기록이 쥔 표가 어느 모듈의 것인지 본다).
template <int Module>
inline int32 replaceCount = 0;

template <class T, int Module, bool Named>
const RuntimeValueOps& ValueOps() noexcept {
    static const RuntimeValueOps ops = [] {
        RuntimeValueOps made = detail::ValueOpsOf<T>();
        if constexpr (!requires { GeneratedType<T>::NativeKey(); }) {
            static uint8 key = 0;
            made.nativeType = &key;
        }

        made.swap = [](void* first, void* second) noexcept {
            ++swapCount<Module>;
            detail::ValueOpsOf<T>().swap(first, second);
        };
        made.typeName = Named ? detail::NativeTypeText<T>() : StringView();
        return made;
    }();
    return ops;
}

template <ValueKind Target, class T, int Module>
Result<void> EnterDetached(detail::PathCursor& cursor, void* value) noexcept {
    return detail::PathEnterDetached<Target, T>(cursor, value);
}

// 값 필드 Member의 경로 thunk다: 분리·붙이기만 Module의 표로 하고 나머지는 생성 코드와 같다.
template <class Owner, ValueKind Target, auto Member, int Module, bool Named>
Result<void> ValuePath(const RuntimeFieldOps&, detail::PathCursor& cursor) noexcept {
    const detail::PathOperation operation = cursor.Operation();
    if (!cursor.IsLast() || (operation != detail::PathOperation::Detach &&
                             operation != detail::PathOperation::Attach)) {
        return detail::PathClassField<Owner, Target>(cursor, Member);
    }

    auto owner = cursor.Owner(NativeTypeKey<Owner>());
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    auto& value = static_cast<Owner*>(owner.Value())->*Member;
    using Value = RemoveReferenceT<decltype(value)>;
    const RuntimeValueOps& ops = ValueOps<Value, Module, Named>();
    if (operation == detail::PathOperation::Detach) {
        return cursor.DetachValue(ops, &value, &EnterDetached<Target, Value, Module>);
    }

    return cursor.AttachValue(ops, &value);
}

template <class Stage, class Container, int Module, bool Named>
const detail::ReferenceStageOps& StageOps() noexcept {
    static const detail::ReferenceStageOps ops = [] {
        detail::ReferenceStageOps made = Stage::Ops();
        if (made.replaceMatching != nullptr) {
            made.replaceMatching = [](void* clone,
                                      ObjectHandle (*replace)(void*, ObjectHandle) noexcept,
                                      void* user) noexcept {
                ++replaceCount<Module>;
                return Stage::Ops().replaceMatching(clone, replace, user);
            };
        }

        made.typeName = Named ? detail::NativeTypeText<Container>() : StringView();
        return made;
    }();
    return ops;
}

// 준비 사본에 지금 내용을 Module의 표로 묶는다(undo 참조 기록은 원소 수 읽기로 묶는다).
template <int Module, bool Named, class T>
Result<void> BindStage(detail::PathCursor& cursor, ObjectRefArray<T>& array) noexcept {
    const auto& ops = StageOps<detail::ReferenceArrayStage<T>, ObjectRefArray<T>, Module, Named>();
    if (auto bound =
            cursor.BindReferences(&array, ops, array.GetAllocator(), array.View(), nullptr);
        !bound) {
        return bound;
    }

    cursor.SetLength(array.Size());
    return Result<void>::Success();
}

template <int Module, bool Named, class K, class T>
Result<void> BindStage(detail::PathCursor& cursor, ObjectRefMap<K, T>& map) noexcept {
    using Stage = detail::ReferenceMapStage<K, T>;
    using Map = typename Stage::Map;
    if (auto pinned = cursor.Pin(); !pinned) {
        return pinned;
    }

    Allocator& allocator = map.GetAllocator();
    auto memory = allocator.Allocate(sizeof(Map), alignof(Map));
    if (!memory) {
        return cursor.Fail(memory.Error());
    }

    Map* clone = ::new (memory.Value()) Map(allocator);
    if (auto copied = detail::ValueCopy<Map>::Copy(*clone, map.View(), allocator); !copied) {
        Stage::DestroyClone(clone);
        return cursor.Fail(copied.Error());
    }

    const auto& ops = StageOps<Stage, ObjectRefMap<K, T>, Module, Named>();
    if (auto bound = cursor.BindReferences(&map, ops, allocator, {}, clone); !bound) {
        return bound;
    }

    cursor.SetLength(map.Count());
    return Result<void>::Success();
}

// 참조 컨테이너 필드 Member의 경로 thunk다: 준비 사본만 Module의 표로 묶고 나머지는 생성 코드와
// 같다.
template <class Owner, auto Member, int Module, bool Named>
Result<void> ReferencePath(const RuntimeFieldOps&, detail::PathCursor& cursor) noexcept {
    if (!cursor.IsLast() || cursor.Operation() != detail::PathOperation::Length ||
        cursor.StagedReferences() == nullptr) {
        return detail::PathClassField<Owner, ValueKind::ObjectReference>(cursor, Member);
    }

    auto owner = cursor.Owner(NativeTypeKey<Owner>());
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    return BindStage<Module, Named>(cursor, static_cast<Owner*>(owner.Value())->*Member);
}

} // namespace rocks::foreign_module_test
