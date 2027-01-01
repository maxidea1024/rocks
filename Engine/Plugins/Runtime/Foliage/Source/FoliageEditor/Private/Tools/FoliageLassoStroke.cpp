#include "FoliageLassoStroke.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageToolContext.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Search/FoliageFoundInstance.h>

namespace rocks {

FoliageLassoStroke::~FoliageLassoStroke() {
    Cancel();
}

bool FoliageLassoStroke::Begin() noexcept {
    if (!context_.types.HasEnabled()) {
        context_.Notify(FoliageEditNoticeKind::NoTypes);
        return false;
    }

    auto made = UniquePtr<Surfaces>::TryMake(FoliageAllocator(), context_.world);
    if (!made) {
        context_.Fail("selected", made.Error());
        return false;
    }

    surfaces_ = Move(made.Value());
    before_ = context_.selection->current;
    return true;
}

void FoliageLassoStroke::SetCurrent(FoliageSelection next) noexcept {
    if (!(next == context_.selection->current)) {
        context_.selection->current = Move(next);
        ++context_.selection->revision;
    }
}

Result<bool> FoliageLassoStroke::IsOnFilteredBase(const FoliageInstanceKey& key) noexcept {
    auto base = surfaces_->bases.Find(key);
    if (!base) {
        return Result<bool>::Failure(base.Error());
    }

    // 바닥이 없는 식생은 가릴 것이 없다.
    return base.Value().IsNull() ? Result<bool>::Success(true)
                                 : surfaces_->tracer.Accepts(base.Value(), context_.values.filter);
}

Result<void> FoliageLassoStroke::Collect(const Vec3d& center,
                                         Array<FoliageInstanceKey>& out) noexcept {
    const double radius = context_.values.brushSize;
    Array<FoliageFoundInstance> found(FoliageAllocator());
    for (usize index = 0; index < context_.types.Count(); ++index) {
        const FoliageToolType& entry = context_.types.At(index);
        if (!entry.isEnabled) {
            continue;
        }

        if (auto focused = context_.search.Focus(entry.type, center, radius); !focused) {
            return focused;
        }

        if (auto collected = context_.search.Collect(center, radius, found); !collected) {
            return collected;
        }
    }

    for (const FoliageFoundInstance& each : found) {
        auto accepted = IsOnFilteredBase(each.key);
        if (!accepted) {
            return Result<void>::Failure(accepted.Error());
        }

        if (accepted.Value()) {
            if (auto pushed = out.TryPushBack(each.key); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

void FoliageLassoStroke::Stamp(const Vec3d& center, bool isRemoving) noexcept {
    if (!IsActive()) {
        return;
    }

    Array<FoliageInstanceKey> keys(FoliageAllocator());
    if (auto collected = Collect(center, keys); !collected) {
        Cancel();
        context_.Fail("selected", collected.Error());
        return;
    }

    if (keys.IsEmpty()) {
        return;
    }

    auto next = context_.selection->current.Combine(
        keys.View(), isRemoving ? FoliageSelectionChange::Remove : FoliageSelectionChange::Add);
    if (!next) {
        Cancel();
        context_.Fail("selected", next.Error());
        return;
    }

    SetCurrent(Move(next.Value()));
}

void FoliageLassoStroke::End() noexcept {
    if (!IsActive()) {
        return;
    }

    // 되돌리기 단계는 바꾸기 전의 것에서 시작한다.
    FoliageSelection after = context_.selection->current;
    Cancel();
    (void)context_.Select(Move(after));
}

void FoliageLassoStroke::Cancel() noexcept {
    if (!IsActive()) {
        return;
    }

    surfaces_.Reset();
    SetCurrent(Move(before_));
    before_ = FoliageSelection();
}

void FoliageLassoStroke::Forget() noexcept {
    surfaces_.Reset();
    before_ = FoliageSelection();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
