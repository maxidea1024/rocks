#pragma once

#include <Base/Compiler.h>
#include <Object/EditObjects.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditRestore.h"

namespace rocks::detail {

// 객체 하나의 쓰기를 문지기(EditGuard::AcceptsResult)에 묻고, 거부하면 쓰기 전 값으로 되돌린다
// (Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절 E8). 객체마다 새로 만든다.
class EditResultCheck {
public:
    EditResultCheck(ObjectRegistry& registry, const ObjectAccessContext& access,
                    Span<const EditItem> items) noexcept
        : registry_(registry), access_(access), items_(items), values_(registry.ObjectAllocator()) {
    }

    // 쓰기 바로 전이다. guard가 결과를 보겠다면 편집 필드와 objectIndex의 동반 필드를 떠 둔다.
    // 실패하면 쓰지 않는다. 되돌릴 수 없는 값을 쓰게 된다.
    Result<void> Begin(const EditGuard* guard, ObjectHandle object, uint32 objectIndex,
                       Span<const EditCompanion> companions) noexcept;

    // 쓴 바로 뒤다. 거부된 쓰기는 되돌리고 written을 쓰지 않음과 Unsupported로 바꾼다. 쓰기가 이미
    // 실패했으면 그 오류를 둔다. 되돌리지 못하면 written은 쓴 채로 두고 그 오류다.
    void Finish(const EditGuard* guard, EditWrite& written) noexcept;

private:
    Result<void> AddField(Guid field) noexcept;
    Result<void> Restore() noexcept;

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    Span<const EditItem> items_;
    ObjectHandle object_{};
    EditStartValues values_;
    bool active_ = false;
};

} // namespace rocks::detail

#endif
