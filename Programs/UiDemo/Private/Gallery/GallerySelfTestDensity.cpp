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

// 재는 Widgets 표 행이다: 버튼(이름 스타일 "PrimaryButton")·토글 체크 상자("ToggleButtonCheckbox")·
// 콤보("ComboBox") — 셋 다 가로 여백이 밀도마다 다른 단계다. Simple 콤보는 단추 여백이 xxSmall(세
// 프리셋 모두 2)이라 폭이 그대로다(이름 추종은 UiFramework 시험이 본다).
constexpr usize PrimaryButtonRow = 0;
constexpr usize ToggleButtonRow = 5;
constexpr usize ComboRow = 9;
constexpr usize DensityRows[] = {PrimaryButtonRow, ToggleButtonRow, ComboRow};
constexpr usize DensityRowCount = sizeof(DensityRows) / sizeof(DensityRows[0]);

} // namespace

bool VerifyGalleryDensity(Allocator& allocator, Application& app, DockManager& area,
                          GalleryWindow& gallery, const Geometry& viewport) noexcept {
    auto registry = CreateStandardStyleRegistry(allocator);
    if (!registry) {
        Log::Error(LogGalleryDensity, "The density style registry could not be made: {Error}",
                   ErrorCodeName(registry.Error()));
        return false;
    }

    // 앞 등록부와 밀도를 끝에 되돌린다(창처럼 등록부를 가진 앱이어도 뒤 단계 조건이 같다).
    const SharedPtr<StyleRegistry> previous = app.GetStyleRegistry();
    GalleryContext& context = gallery.Context();
    const StyleDensity previousDensity = context.density;
    app.SetStyleRegistry(registry.Value());
    ROCKS_ON_SCOPE_EXIT {
        app.SetStyleRegistry(previous);
        context.density = previousDensity;
    };
    const GalleryGrid* widgets = gallery.Widgets();
    if (!widgets || widgets->RowCount() <= ComboRow) {
        Log::Error(LogGalleryDensity, "The Widgets grid is missing");
        return false;
    }

    // Widgets 탭을 앞에 두고 잴 행 내용의 원하는 폭이다(그리기 실패·빈 행은 −1).
    struct Widths {
        float row[DensityRowCount] = {};
    };
    const auto measure = [&]() noexcept -> Widths {
        Widths widths;
        const bool painted =
            area.ActivateTab(GalleryWindow::WidgetsTab) && app.UpdatePaintCache(viewport, 1);
        for (usize i = 0; i < DensityRowCount; ++i) {
            const SharedPtr<Element> row = painted ? widgets->RowContent(DensityRows[i]) : nullptr;
            widths.row[i] = row ? row->GetDesiredSize().x : -1.0f;
        }

        return widths;
    };
    // 모든 행이 기준보다 넓은지(wider) 좁은지(!wider)다. 아니면 그 행을 Error로 남긴다.
    const auto compare = [](const Widths& base, const Widths& now, bool wider,
                            StringView preset) noexcept {
        for (usize i = 0; i < DensityRowCount; ++i) {
            const bool ok =
                wider ? now.row[i] > base.row[i] : now.row[i] > 0 && now.row[i] < base.row[i];
            if (!ok) {
                Log::Error(LogGalleryDensity,
                           "{Preset} did not change Widgets row {Row} ({Before} -> {After})",
                           preset, DensityRows[i], base.row[i], now.row[i]);
                return false;
            }
        }

        return true;
    };
    const auto apply = [&](StyleDensity density) noexcept {
        if (auto applied = ApplyGalleryDensity(context, app, density); !applied) {
            Log::Error(LogGalleryDensity, "The density could not be applied: {Error}",
                       ErrorCodeName(applied.Error()));
            return false;
        }

        return context.density == density;
    };

    const Widths base = measure();
    for (const float width : base.row) {
        if (width <= 0) {
            Log::Error(LogGalleryDensity, "The default density could not be measured");
            return false;
        }
    }

    if (!apply(StyleDensity::Comfortable)) {
        return false;
    }

    // 전환 뒤 모든 최상위 탭이 다시 재고 그려진다.
    for (StringView id : GalleryWindow::TopLevelTabs) {
        if (!area.ActivateTab(id) || !app.UpdatePaintCache(viewport, 1)) {
            Log::Error(LogGalleryDensity, "The '{Tab}' tab failed after the density change", id);
            return false;
        }
    }

    if (!compare(base, measure(), true, "Comfortable") || !apply(StyleDensity::Compact)) {
        return false;
    }

    if (!compare(base, measure(), false, "Compact") || !apply(StyleDensity::Default)) {
        return false;
    }

    const Widths restored = measure();
    for (usize i = 0; i < DensityRowCount; ++i) {
        if (restored.row[i] != base.row[i]) {
            Log::Error(LogGalleryDensity,
                       "Default did not restore Widgets row {Row} ({Before} -> {After})",
                       DensityRows[i], base.row[i], restored.row[i]);
            return false;
        }
    }

    return true;
}

} // namespace rocks::ui::gallery
