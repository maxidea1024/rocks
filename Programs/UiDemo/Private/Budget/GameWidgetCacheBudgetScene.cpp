#include "GameWidgetCacheBudgetScene.h"

#include <Core/Text/StringBuilder.h>
#include <UiWidget/Core/ContentWidget.generated.h>
#include <UiWidget/Effects/CachePanelWidget.generated.h>
#include <UiWidget/Effects/OffscreenLayerWidget.generated.h>

namespace rocks::ui::budget {

namespace {

enum class CellCaching : uint8 {
    Layout,
    Cached,
    Retained,
    Count
};

constexpr StringView CellCachingNames[] = {"GameWidgetLayout", "GameWidgetCached",
                                           "GameWidgetRetained"};
static_assert(sizeof(CellCachingNames) / sizeof(CellCachingNames[0]) ==
              static_cast<usize>(CellCaching::Count));

} // namespace

GameWidgetCacheBudgetScene::GameWidgetCacheBudgetScene(Allocator& allocator) noexcept
    : GameWidgetBudgetScene(allocator), allocator_(allocator) {
}

uint32 GameWidgetCacheBudgetScene::CaseCount() const noexcept {
    return static_cast<uint32>(CellCaching::Count);
}

StringView GameWidgetCacheBudgetScene::CaseName(uint32 caseIndex) const noexcept {
    return caseIndex < CaseCount() ? CellCachingNames[caseIndex] : StringView();
}

usize GameWidgetCacheBudgetScene::ExpectedPaintingElements() const noexcept {
    return 0;
}

BudgetTargets GameWidgetCacheBudgetScene::Targets() const noexcept {
    return {};
}

Result<ObjectHandle> GameWidgetCacheBudgetScene::WrapCell(ObjectHandle cell, uint32 index,
                                                          uint32 caseIndex) noexcept {
    const auto caching = static_cast<CellCaching>(caseIndex);
    if (caching == CellCaching::Layout) {
        return Result<ObjectHandle>::Success(cell);
    }

    StringBuilder<> name(allocator_);
    if (auto written = name.TryAppendFormat("CellCache{}", index); !written) {
        return Result<ObjectHandle>::Failure(written.Error());
    }

    gallery::GalleryWidgetHost& host = Host();
    const bool retained = caching == CellCaching::Retained;
    auto panel = host.Construct(retained ? GeneratedType<OffscreenLayerWidget>::Id()
                                         : GeneratedType<CachePanelWidget>::Id(),
                                name.View());
    if (!panel) {
        return panel;
    }

    if (retained) {
        // 내용이 바뀐 칸만 텍스처를 다시 그린다.
        auto ruled = host.Edit<OffscreenLayerWidget>(panel.Value(),
                                                     [](OffscreenLayerWidget& layer) noexcept {
                                                         layer.SetRenderRules(false, true);
                                                         return Result<void>::Success();
                                                     });
        if (!ruled) {
            return Result<ObjectHandle>::Failure(ruled.Error());
        }
    }

    auto held = host.Edit<ContentWidget>(panel.Value(), [&](ContentWidget& content) noexcept {
        return content.SetContent(host.Objects(), cell);
    });
    if (!held) {
        return Result<ObjectHandle>::Failure(held.Error());
    }

    return panel;
}

} // namespace rocks::ui::budget
