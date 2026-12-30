#include "ErasedContainerCopy.h"

#include <Object/ExternalFieldOps.h>

// 형식 지움 컨테이너의 배치 사이 복사다(Docs/Design/StateTree 2.13절).
namespace rocks::detail {

namespace {

// 형식 지움 칸 하나를 to(대상 상자 allocator)에 깊은 복사한다(struct 값은 대상 배치의 inner로
// 만든다).
Result<void> CopySlotForTarget(const ErasedSlot& from, ErasedSlot& to,
                               const RuntimeValueOps* inner) noexcept {
    to.bits = from.bits;
    to.guid = from.guid;
    to.localized = from.localized.Clone();
    if (auto copied = to.text.TryAssign(from.text.View()); !copied) {
        return copied;
    }

    if (from.structure == nullptr) {
        return Result<void>::Success();
    }

    if (inner == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = to.text.GetAllocator();
    if (auto made = MakeErasedStructSlot(*inner, allocator, to); !made) {
        return made;
    }

    return inner->copy(to.structure, from.structure, allocator);
}

} // namespace

Result<void> CopyErasedArrayValue(const ErasedArray& from, ErasedArray& to,
                                  const RuntimeValueOps* inner) noexcept {
    if (from.IsStruct() != (inner != nullptr) || to.IsStruct() != (inner != nullptr) ||
        (inner == nullptr && (from.EnumType() != to.EnumType() || !to.HasElementType()))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ErasedArray staged(to.GetAllocator());
    if (inner != nullptr) {
        staged.SetStructElements(*inner);
    } else {
        staged.SetEnumElements(to.EnumType());
    }

    if (from.Size() != 0) {
        if (auto reserved = staged.Reserve(from.Size()); !reserved) {
            return reserved;
        }
    }

    for (usize index = 0; index < from.Size(); ++index) {
        if (auto appended = staged.AppendDefault(); !appended) {
            return appended;
        }

        if (inner != nullptr) {
            if (auto copied = inner->copy(staged.StructAt(index), from.StructAt(index),
                                          staged.GetAllocator());
                !copied) {
                return copied;
            }
        } else {
            staged.SetEnumAt(index, from.EnumAt(index));
        }
    }

    to.Swap(staged);
    return Result<void>::Success();
}

Result<void> CopyErasedMapValue(const ErasedMap& from, ErasedMap& to,
                                const RuntimeValueOps* inner) noexcept {
    const ErasedMapShape& shape = to.Shape();
    if (!to.HasShape() || from.IsSet() != shape.set || from.Shape().key.kind != shape.key.kind ||
        from.Shape().value.kind != shape.value.kind) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ErasedMap staged(to.GetAllocator());
    staged.SetShape(shape);
    if (shape.set) {
        if (auto reserved = staged.Set().Reserve(from.Count()); !reserved) {
            return reserved;
        }

        for (const ErasedSlot& element : from.Set()) {
            ErasedSlot copy = staged.MakeSlot();
            if (auto copied = CopySlotForTarget(element, copy, nullptr); !copied) {
                return copied;
            }

            if (auto added = staged.Set().Add(Move(copy)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    } else {
        if (auto reserved = staged.Map().Reserve(from.Count()); !reserved) {
            return reserved;
        }

        for (auto entry : from.Map()) {
            ErasedSlot key = staged.MakeSlot();
            ErasedSlot value = staged.MakeSlot();
            if (auto copied = CopySlotForTarget(entry.key, key, nullptr); !copied) {
                return copied;
            }

            if (auto copied = CopySlotForTarget(entry.value, value, inner); !copied) {
                return copied;
            }

            if (auto added = staged.Map().Insert(Move(key), Move(value)); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    to.Swap(staged);
    return Result<void>::Success();
}

} // namespace rocks::detail
