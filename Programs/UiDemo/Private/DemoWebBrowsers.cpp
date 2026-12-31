#include "DemoWebBrowsers.h"

#include "DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <UiWebBrowser/WebBrowserPresenter.h>
#include <UiWindowHost/Window/UiWindow.h>

namespace rocks::ui {

DemoBrowserEngines::DemoBrowserEngines(HostServices& services) noexcept
    : services_(services), registered_(services.Register(registry_).IsOk()) {
}

DemoBrowserEngines::~DemoBrowserEngines() noexcept {
    if (registered_) {
        (void)services_.Unregister(registry_);
    }
}

DemoWebBrowsers::DemoWebBrowsers(Allocator& allocator, web::BrowserEngine& engine,
                                 UiRenderer& renderer) noexcept
    : allocator_(allocator), engine_(engine), renderer_(renderer) {
}

void DemoWebBrowsers::OnWindowAdded(UiWindow& window) noexcept {
    if (auto attached = WebBrowserPresenter::Attach(window.App(), allocator_, engine_, renderer_);
        !attached) {
        Log::Warning(LogUiDemo, "Web pages are unavailable in a window ({Error})",
                     ErrorCodeName(attached.Error()));
    }
}

} // namespace rocks::ui
