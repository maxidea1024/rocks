#include "PlanOrder.h"

#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/AssetId.h>

namespace rocks::clip_retarget {

namespace {

using ItemRows = HashMap<AssetId, usize, SeededHash<AssetId>>;

bool UsesOtherBase(const ClipRetargetItem& item) noexcept {
    return !item.baseClip.IsNull() && !(item.baseClip == item.source);
}

// item이 쓰는 줄마다 body(줄 번호)를 부른다.
template <class Body>
void ForEachUsed(const ClipRetargetItem& item, const ItemRows& rows, const Body& body) noexcept {
    if (UsesOtherBase(item)) {
        body(*rows.Find(item.baseClip));
    }

    for (const AssetId clip : item.clips) {
        body(*rows.Find(clip));
    }
}

// 줄을 놓을 차례를 정한다.
class PlanOrder {
public:
    PlanOrder(Array<ClipRetargetItem>& items, Allocator& allocator) noexcept
        : items_(&items), allocator_(&allocator), rows_(allocator), depths_(allocator),
          order_(allocator), isNeeded_(allocator) {
    }

    Result<void> Run() noexcept {
        auto step = Prepare();
        if (!step) {
            return step;
        }

        MeasureDepths();
        MakeOrder();
        for (const usize row : order_) {
            PassFailure((*items_)[row]);
        }

        step = MarkNeeded();
        return step ? Rearrange() : Move(step);
    }

private:
    Result<void> Prepare() noexcept {
        const usize count = items_->Size();
        for (usize row = 0; row < count; ++row) {
            if (auto added = rows_.Insert((*items_)[row].source, row); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        auto step = depths_.TryResize(count);
        if (step) {
            step = isNeeded_.TryResize(count);
        }

        return step ? order_.TryReserve(count) : Move(step);
    }

    // 기준 클립을 따라 올라간 걸음의 수가 깊이다. 걸음이 줄의 수를 넘으면 기준 클립이 서로를
    // 가리킨다.
    void MeasureDepths() noexcept {
        const usize count = items_->Size();
        for (usize row = 0; row < count; ++row) {
            ClipRetargetItem& item = (*items_)[row];
            const ClipRetargetItem* at = &item;
            usize depth = 0;
            bool returns = false;
            while (depth <= count && UsesOtherBase(*at)) {
                at = &(*items_)[*rows_.Find(at->baseClip)];
                returns = returns || at == &item;
                ++depth;
            }

            const bool isEndless = depth > count;
            if (isEndless && item.issue == ClipRetargetIssue::None) {
                item.issue = returns ? ClipRetargetIssue::BaseClipCycle
                                     : ClipRetargetIssue::DependencyFailed;
            }

            depths_[row] = isEndless ? 0 : depth;
            deepest_ = math::Max(deepest_, depths_[row]);
        }
    }

    // Prepare가 자리를 잡아 두었으므로 더하기는 실패하지 않는다.
    void MakeOrder() noexcept {
        for (usize depth = 0; depth <= deepest_; ++depth) {
            AddRows(ClipRetargetKind::Clip, depth);
        }

        AddRows(ClipRetargetKind::Composition, 0);
    }

    void AddRows(ClipRetargetKind kind, usize depth) noexcept {
        for (usize row = 0; row < items_->Size(); ++row) {
            if ((*items_)[row].kind == kind && depths_[row] == depth) {
                (void)order_.TryPushBack(row);
            }
        }
    }

    // item이 쓰는 줄의 issue는 이미 정해졌다.
    void PassFailure(ClipRetargetItem& item) noexcept {
        if (item.issue != ClipRetargetIssue::None) {
            return;
        }

        ForEachUsed(item, rows_, [&](usize used) noexcept {
            if ((*items_)[used].issue != ClipRetargetIssue::None) {
                item.issue = ClipRetargetIssue::DependencyFailed;
            }
        });
    }

    Result<void> MarkNeeded() noexcept {
        Array<usize> reached(*allocator_);
        if (auto reserved = reached.TryReserve(items_->Size()); !reserved) {
            return reserved;
        }

        const auto reach = [&](usize row) noexcept {
            if (!isNeeded_[row]) {
                isNeeded_[row] = true;
                (void)reached.TryPushBack(row);
            }
        };
        for (usize row = 0; row < items_->Size(); ++row) {
            if (!(*items_)[row].isAdded) {
                reach(row);
            }
        }

        for (usize next = 0; next < reached.Size(); ++next) {
            const ClipRetargetItem& item = (*items_)[reached[next]];
            const bool isMade = item.issue == ClipRetargetIssue::None;
            const bool isBlocked = item.issue == ClipRetargetIssue::DependencyFailed ||
                                   item.issue == ClipRetargetIssue::BaseClipCycle;
            ForEachUsed(item, rows_, [&](usize used) noexcept {
                if (isMade || (isBlocked && (*items_)[used].issue != ClipRetargetIssue::None)) {
                    reach(used);
                }
            });
        }

        return Result<void>::Success();
    }

    Result<void> Rearrange() noexcept {
        Array<ClipRetargetItem> sorted(items_->GetAllocator());
        if (auto reserved = sorted.TryReserve(items_->Size()); !reserved) {
            return reserved;
        }

        for (const usize row : order_) {
            if (isNeeded_[row]) {
                (void)sorted.TryPushBack(Move((*items_)[row]));
            }
        }

        *items_ = Move(sorted);
        return Result<void>::Success();
    }

    Array<ClipRetargetItem>* items_;
    Allocator* allocator_;
    ItemRows rows_;
    Array<usize> depths_;
    usize deepest_ = 0;
    // 줄 번호를 놓을 차례다.
    Array<usize> order_;
    Array<bool> isNeeded_;
};

} // namespace

Result<void> OrderPlanItems(Array<ClipRetargetItem>& items, Allocator& allocator) noexcept {
    PlanOrder order(items, allocator);
    return order.Run();
}

} // namespace rocks::clip_retarget
