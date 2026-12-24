// nav element 색인(Docs/Design/Navigation 4.10절 NV4a3a).
#include "NavElementIndex.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Navigation/NavigationAllocator.h>

namespace rocks::navigation {

namespace {

// 모든 요소가 쓰는 질의 mask다(종류는 항목이 쥔다).
constexpr uint32 NavIndexFilterMask = 1u;
// Tick마다 도는 LooseOctree 유지보수 작업 수다.
constexpr uint32 NavIndexMaintenanceOperations = 64u;

} // namespace

NavElementIndex::NavElementIndex() noexcept
    : slots_(NavigationAllocator()), freeSlots_(NavigationAllocator()),
      lookup_(NavigationAllocator()) {
}

NavElementIndex::~NavElementIndex() = default;

Result<void> NavElementIndex::Activate() noexcept {
    Deactivate();
    if (!octree_.HasValue()) {
        Result<spatial::LooseOctree> created =
            spatial::LooseOctree::TryCreate(spatial::LooseOctreeConfig{}, NavigationAllocator());
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        octree_.Emplace(Move(created.Value()));
    }

    active_ = true;
    ++revision_;
    return Result<void>::Success();
}

void NavElementIndex::Deactivate() noexcept {
    if (octree_.HasValue()) {
        octree_.Value().Clear();
    }

    slots_.Clear();
    freeSlots_.Clear();
    lookup_.Clear();
    active_ = false;
    ++revision_;
}

const NavIndexedElement* NavElementIndex::Find(ObjectHandle handle) const noexcept {
    const uint32* slot = lookup_.Find(handle);
    return slot != nullptr ? &slots_[*slot].element : nullptr;
}

Result<void> NavElementIndex::Set(ObjectHandle handle, const NavIndexedElement& element) noexcept {
    const Box<double>& bounds = element.bounds;
    if (!active_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!bounds.IsValid() || element.kind == NavElementKind::None) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    spatial::LooseOctree& octree = octree_.Value();
    if (const uint32* existing = lookup_.Find(handle); existing != nullptr) {
        Slot& slot = slots_[*existing];
        if (Result<void> updated = octree.TryUpdateBounds(slot.proxy, bounds); !updated) {
            return updated;
        }

        slot.element = element;
        ++revision_;
        return Result<void>::Success();
    }

    // 자리를 먼저 잡고(빈 자리 재사용) 프록시·찾기 표를 더한다. 실패하면 되돌린다.
    uint32 index = 0;
    const bool reused = !freeSlots_.IsEmpty();
    if (reused) {
        index = freeSlots_[freeSlots_.Size() - 1];
    } else {
        if (slots_.Size() >= static_cast<usize>(NumericLimits<uint32>::Max())) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        index = static_cast<uint32>(slots_.Size());
        if (!slots_.TryPushBack(Slot{})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    spatial::SpatialProxyDesc desc;
    desc.bounds = bounds;
    desc.filterMask = NavIndexFilterMask;
    desc.userValue = index;
    Result<spatial::SpatialProxyHandle> added = octree.TryAdd(desc);
    if (!added) {
        if (!reused) {
            (void)slots_.TryResize(index);
        }

        return Result<void>::Failure(added.Error());
    }

    if (Result<InsertOutcome> inserted = lookup_.Insert(handle, index); !inserted) {
        (void)octree.TryRemove(added.Value());
        if (!reused) {
            (void)slots_.TryResize(index);
        }

        return Result<void>::Failure(inserted.Error());
    }

    if (reused) {
        (void)freeSlots_.TryResize(freeSlots_.Size() - 1);
    }

    Slot& slot = slots_[index];
    slot.handle = handle;
    slot.element = element;
    slot.proxy = added.Value();
    ++revision_;
    return Result<void>::Success();
}

bool NavElementIndex::Remove(ObjectHandle handle) noexcept {
    const uint32* found = lookup_.Find(handle);
    if (found == nullptr) {
        return false;
    }

    const uint32 index = *found;
    (void)octree_.Value().TryRemove(slots_[index].proxy);
    (void)lookup_.Erase(handle);
    slots_[index] = Slot{};
    ++revision_;
    // 빈 자리로 돌려 다시 쓴다(목록 할당 실패면 그 자리는 다시 쓰지 않을 뿐이다).
    (void)freeSlots_.TryPushBack(index);
    return true;
}

Result<void> NavElementIndex::Query(const Box<double>& box,
                                    Array<ObjectHandle>& out) const noexcept {
    if (!active_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const usize before = out.Size();
    bool appended = true;
    Result<spatial::QueryOutcome> queried =
        Result<spatial::QueryOutcome>::Failure(ErrorCode::NotReady);
    {
        spatial::SpatialReadScope read(octree_.Value());
        queried = read.Reader().QueryBox(
            box, NavIndexFilterMask, [&](const spatial::SpatialProxyHit& hit) noexcept {
                appended = out.TryPushBack(slots_[static_cast<usize>(hit.userValue)].handle).IsOk();
                return appended ? spatial::QueryControl::Continue : spatial::QueryControl::Stop;
            });
    }

    if (!queried || !appended) {
        (void)out.TryResize(before);
        return Result<void>::Failure(!queried ? queried.Error() : ErrorCode::OutOfMemory);
    }

    algo::Sort(Span<ObjectHandle>(out.Data() + before, out.Size() - before), &ObjectHandleLess);
    return Result<void>::Success();
}

void NavElementIndex::Maintain() noexcept {
    if (active_) {
        (void)octree_.Value().RunMaintenance(
            spatial::MaintenanceBudget::Operations(NavIndexMaintenanceOperations));
    }
}

} // namespace rocks::navigation
