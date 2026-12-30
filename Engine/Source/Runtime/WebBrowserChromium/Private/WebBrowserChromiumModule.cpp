#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <WebBrowser/BrowserEngineRegistry.h>

#include "ChromiumEngine.h"
#include "ChromiumLog.h"

namespace rocks::web {

namespace {

// 시작 때 호스트의 웹 페이지 엔진 자리에 CEF 엔진을 넣는다(AudioMiniaudio와 같은 꼴). libcef는 처음
// 페이지를 만들 때 연다. 만든 페이지의 코드가 이 모듈에 있으므로 실행 중 해제를 거부한다.
class WebBrowserChromiumModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        registry_ = context.Services().Find<BrowserEngineRegistry>();
        if (registry_ != nullptr && !registry_->Claim(engine_)) {
            Log::Warning(LogWebBrowserChromium,
                         "Another module already provides web pages; Chromium is not registered");
            registry_ = nullptr;
        }

        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (registry_ != nullptr) {
            registry_->Release(engine_);
            registry_ = nullptr;
        }

        engine_.Shutdown();
    }

    bool SupportsUnload() const noexcept override {
        return false;
    }

private:
    SystemAllocator allocator_;
    ChromiumEngine engine_{allocator_, {}};
    BrowserEngineRegistry* registry_ = nullptr;
};

} // namespace

} // namespace rocks::web

ROCKS_IMPLEMENT_MODULE(rocks::web::WebBrowserChromiumModule, WebBrowserChromium)
