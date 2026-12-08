#include "GallerySelfTestDensity.h"

#include "GalleryGrid.h"
#include "MainMenu.h"

#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <UiCore/StyleRegistry.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogGalleryDensity{"UiDemo.SelfTest"};

} // namespace

bool VerifyGalleryDensity(Allocator& allocator, Application& app, DockManager& area,
                          GalleryWindow& gallery, const Geometry& viewport) noexcept {
    auto registry = CreateStandardStyleRegistry(allocator);
    if (!registry) {
        Log::Error(LogGalleryDensity, "The density style registry could not be made: {Error}",
                   ErrorCodeName(registry.Error()));
        return false;
    }

    app.SetStyleRegistry(registry.Value());
    GalleryContext& context = gallery.Context();
    ROCKS_ON_SCOPE_EXIT {
        app.SetStyleRegistry({});
        context.density = StyleDensity::Default;
    };
    const GalleryGrid* widgets = gallery.Widgets();
    if (!widgets || widgets->RowCount() == 0) {
        Log::Error(LogGalleryDensity, "The Widgets grid is missing");
        return false;
    }

    // Widgets 탭을 앞에 두고 첫 행 내용(Primary Button — 가로 여백이 단계 값)의 원하는 폭이다.
    const auto measure = [&]() noexcept -> float {
        if (!area.ActivateTab(GalleryWindow::WidgetsTab) || !app.UpdatePaintCache(viewport, 1)) {
            return -1.0f;
        }

        const SharedPtr<Element> row = widgets->RowContent(0);
        return row ? row->GetDesiredSize().x : -1.0f;
    };
    const auto apply = [&](StyleDensity density) noexcept {
        if (auto applied = ApplyGalleryDensity(context, app, density); !applied) {
            Log::Error(LogGalleryDensity, "The density could not be applied: {Error}",
                       ErrorCodeName(applied.Error()));
            return false;
        }

        return context.density == density;
    };

    const float base = measure();
    if (base <= 0 || !apply(StyleDensity::Comfortable)) {
        Log::Error(LogGalleryDensity, "The default density could not be measured");
        return false;
    }

    // 전환 뒤 모든 최상위 탭이 다시 재고 그려진다.
    for (StringView id : GalleryWindow::TopLevelTabs) {
        if (!area.ActivateTab(id) || !app.UpdatePaintCache(viewport, 1)) {
            Log::Error(LogGalleryDensity, "The '{Tab}' tab failed after the density change", id);
            return false;
        }
    }

    const float comfortable = measure();
    if (!(comfortable > base) || !apply(StyleDensity::Compact)) {
        Log::Error(LogGalleryDensity,
                   "Comfortable did not widen the first row ({Before} -> {After})", base,
                   comfortable);
        return false;
    }

    const float compact = measure();
    if (!(compact > 0 && compact < base) || !apply(StyleDensity::Default)) {
        Log::Error(LogGalleryDensity, "Compact did not narrow the first row ({Before} -> {After})",
                   base, compact);
        return false;
    }

    if (const float restored = measure(); restored != base) {
        Log::Error(LogGalleryDensity, "Default did not restore the first row ({Before} -> {After})",
                   base, restored);
        return false;
    }

    return true;
}

} // namespace rocks::ui::gallery
