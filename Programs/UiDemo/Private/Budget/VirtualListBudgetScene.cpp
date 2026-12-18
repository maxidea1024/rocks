#include "VirtualListBudgetScene.h"

#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::ui::budget {

namespace {

// 경우 이름이다(종류 × 크기 순서 — CaseName이 돌려주는 정적 문자열).
constexpr StringView VirtualListCaseNames[] = {
    "List100",         "List10000",         "List1000000",
    "Tree100",         "Tree10000",         "Tree1000000",
    "MeasuredList100", "MeasuredList10000", "MeasuredList1000000"};

} // namespace

uint32 VirtualListBudgetScene::CaseCount() const noexcept {
    return VirtualListKindCount * VirtualListSizeCount;
}

StringView VirtualListBudgetScene::NameOf(uint32 caseIndex) noexcept {
    return caseIndex < VirtualListKindCount * VirtualListSizeCount ? VirtualListCaseNames[caseIndex]
                                                                   : StringView{};
}

StringView VirtualListBudgetScene::CaseName(uint32 caseIndex) const noexcept {
    return NameOf(caseIndex);
}

VirtualListKind VirtualListBudgetScene::KindOf(uint32 caseIndex) noexcept {
    return static_cast<VirtualListKind>(caseIndex / VirtualListSizeCount);
}

uint32 VirtualListBudgetScene::ComparisonGroup() const noexcept {
    return VirtualListSizeCount;
}

uint32 VirtualListBudgetScene::ItemsOf(uint32 caseIndex) noexcept {
    return VirtualListSizes[caseIndex % VirtualListSizeCount];
}

Result<SharedPtr<Element>> VirtualListBudgetScene::Build(BudgetSceneContext& context,
                                                         uint32 caseIndex) noexcept {
    if (caseIndex >= CaseCount()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = context.allocator;
    const VirtualListKind kind = KindOf(caseIndex);
    const bool tree = kind == VirtualListKind::Tree;
    // 앞 경우의 보기가 원본을 빌리므로 보기를 먼저 놓는다.
    view_.Reset();
    auto source = UniquePtr<BudgetRowSource>::TryMake(allocator, allocator, context.font,
                                                      ItemsOf(caseIndex), tree);
    if (!source) {
        return Result<SharedPtr<Element>>::Failure(source.Error());
    }

    source_ = Move(source.Value());
    if (tree) {
        auto made = SharedPtr<TreeView>::TryMake(allocator, allocator, *source_);
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        // 모두 펼친다(처음 한 번 — 항목 수에 비례하는 목록 만들기는 측정 밖이다).
        if (auto expanded = made.Value()->ExpandAll(); !expanded) {
            return Result<SharedPtr<Element>>::Failure(expanded.Error());
        }

        view_ = made.Value();
    } else {
        auto made = SharedPtr<ListView>::TryMake(allocator, allocator, *source_);
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        view_ = made.Value();
    }

    if (kind == VirtualListKind::MeasuredList) {
        view_->SetRowHeightMode(ListRowHeightMode::Measured);
    }

    if (auto sized = view_->SetRowHeight(VirtualListRowHeight); !sized) {
        return Result<SharedPtr<Element>>::Failure(sized.Error());
    }

    return Result<SharedPtr<Element>>::Success(view_);
}

double VirtualListBudgetScene::ScrollOffsetAt(const ListView& view, uint64 frame) noexcept {
    // 프레임마다 정확히 한 줄씩 움직인다: 끝 줄에 닿으면 방향을 바꿔 되돌아간다(항목 100도 측정
    // 내내 한 줄씩 — 처음으로 뛰면 그 프레임에 모든 행을 다시 묶어 크기끼리의 횟수가 달라진다).
    // 배치 전(첫 프레임)이면 최대 범위가 0이라 0에 머문다.
    const auto lines = static_cast<uint64>(view.MaxScrollOffset() / VirtualListRowHeight);
    uint64 line = 0;
    if (lines > 0) {
        const uint64 phase = frame % (2 * lines);
        line = phase <= lines ? phase : 2 * lines - phase;
    }

    return static_cast<double>(line) * VirtualListRowHeight;
}

Result<void> VirtualListBudgetScene::Update(uint64 frame) noexcept {
    if (!view_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return view_->SetScrollOffset(ScrollOffsetAt(*view_, frame));
}

ListView* VirtualListBudgetScene::CountedView() const noexcept {
    return view_.Get();
}

} // namespace rocks::ui::budget
