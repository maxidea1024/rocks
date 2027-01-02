#include "AssetBrowserView.h"

#include "../AssetBrowserLog.h"
#include "../Model/AssetBrowserAssetLookup.h"
#include "AssetBrowserAssetRow.h"

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::editor {

namespace {

// 저장 안 된 표시를 다시 보는 간격이다(초).
constexpr double UnsavedRefreshSeconds = 0.1;

} // namespace

bool AssetBrowserView::IsUnsaved(AssetId asset) const noexcept {
    return HasUnsavedChanges(session_, asset);
}

void AssetBrowserView::RefreshUnsavedMarks() noexcept {
    ui::ListView* view = AssetView();
    if (view == nullptr) {
        return;
    }

    for (usize at = 0; at < view->ChildCount(); ++at) {
        if (auto* row = ui::ElementCast<AssetBrowserAssetRow>(view->ChildAt(at))) {
            row->RefreshUnsaved();
        }
    }
}

void AssetBrowserView::OnUiHostServicesChanged() noexcept {
    unsavedTimer_.Reset();
    Element::OnUiHostServicesChanged();
    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    if (app == nullptr || self.Get() != this) {
        return;
    }

    auto timer = app->StartTimer(
        self, UnsavedRefreshSeconds,
        Delegate<void()>::CreateLambda([this]() noexcept { RefreshUnsavedMarks(); }));
    if (!timer) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not start watching for unsaved assets ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    unsavedTimer_ = Move(timer.Value());
}

} // namespace rocks::editor
