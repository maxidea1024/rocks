#include "VirtualListWidgetBudgetScene.h"

#include <UiFramework/Lists/ListView.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Lists/TreeViewWidget.generated.h>

namespace rocks::ui::budget {

namespace {

constexpr StringView VirtualListWidgetName = "List";

} // namespace

VirtualListWidgetBudgetScene::~VirtualListWidgetBudgetScene() noexcept {
    ReleaseRoot();
    view_ = nullptr;
    list_.Reset();
}

uint32 VirtualListWidgetBudgetScene::CaseCount() const noexcept {
    return VirtualListKindCount * VirtualListSizeCount;
}

StringView VirtualListWidgetBudgetScene::CaseName(uint32 caseIndex) const noexcept {
    return VirtualListBudgetScene::NameOf(caseIndex);
}

uint32 VirtualListWidgetBudgetScene::ComparisonGroup() const noexcept {
    return VirtualListSizeCount;
}

Result<SharedPtr<Element>> VirtualListWidgetBudgetScene::Build(BudgetSceneContext& context,
                                                               uint32 caseIndex) noexcept {
    if (caseIndex >= CaseCount()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = PrepareHost(context); !ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    // 앞 경우의 보기를 먼저 놓는다(원본은 Widget이 쥔다 — 놓은 Widget과 함께 거두어진다).
    ReleaseRoot();
    view_ = nullptr;
    list_.Reset();
    const VirtualListKind kind = VirtualListBudgetScene::KindOf(caseIndex);
    const bool tree = kind == VirtualListKind::Tree;
    auto source =
        SharedRef<BudgetRowSource>::TryMake(context.allocator, context.allocator, context.font,
                                            VirtualListBudgetScene::ItemsOf(caseIndex), tree);
    if (!source) {
        return Result<SharedPtr<Element>>::Failure(source.Error());
    }

    gallery::GalleryWidgetHost& host = Host();
    const TypeId type =
        tree ? GeneratedType<TreeViewWidget>::Id() : GeneratedType<ListViewWidget>::Id();
    auto made = host.ConstructRoot(type, VirtualListWidgetName);
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    list_ = Move(made.Value());
    auto set = host.Edit<ListViewWidget>(list_.Handle(), [&](ListViewWidget& list) noexcept {
        Result<void> ready = list.SetSource(source.Value());
        if (ready && kind == VirtualListKind::MeasuredList) {
            ready = list.SetRowHeightMode(ListRowHeightMode::Measured);
        }

        if (!ready) {
            return ready;
        }

        return list.SetRowHeight(VirtualListRowHeight);
    });
    if (!set) {
        return Result<SharedPtr<Element>>::Failure(set.Error());
    }

    auto content = TakeRoot(list_.Handle());
    if (!content) {
        return content;
    }

    view_ = &StaticElementCast<ListView>(*content.Value());
    if (tree) {
        // 모두 펼친다(처음 한 번 — 항목 수에 비례하는 목록 만들기는 측정 밖이다).
        auto expanded = host.Edit<TreeViewWidget>(
            list_.Handle(), [](TreeViewWidget& view) noexcept { return view.ExpandAll(); });
        if (!expanded) {
            return Result<SharedPtr<Element>>::Failure(expanded.Error());
        }
    }

    return content;
}

Result<void> VirtualListWidgetBudgetScene::Update(uint64 frame) noexcept {
    if (view_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const double offset = VirtualListBudgetScene::ScrollOffsetAt(*view_, frame);
    return Host().Edit<ListViewWidget>(list_.Handle(), [offset](ListViewWidget& list) noexcept {
        return list.SetScrollOffset(offset);
    });
}

ListView* VirtualListWidgetBudgetScene::CountedView() const noexcept {
    return view_;
}

} // namespace rocks::ui::budget
