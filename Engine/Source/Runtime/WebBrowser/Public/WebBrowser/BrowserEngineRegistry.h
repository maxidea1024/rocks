#pragma once

#include <Core/Module/HostServiceKey.h>
#include <WebBrowser/BrowserEngine.h>

namespace rocks::web {

// 호스트가 HostServices에 올리는 웹 페이지 엔진 자리다(TemporalUpscalerRegistry와 같은 꼴).
// 엔진 모듈(WebBrowserChromium)의 Startup이 넣고 Shutdown이 뺀다. 화면 호스트는 모듈을 띄운 뒤
// Engine으로 읽어 WebBrowserPresenter를 붙이고, 모듈을 내리기 전에 Application을 닫는다.
//
// 스레드: 로더 스레드에서만 쓴다(HostServices 계약).
//
// 사용 예:
//   // 호스트:
//   web::BrowserEngineRegistry browsers;
//   (void)loader.Services().Register(browsers);
//   // 엔진 모듈 Startup:
//   if (auto* browsers = context.Services().Find<web::BrowserEngineRegistry>()) {
//       claimed_ = browsers->Claim(engine_);
//   }
class BrowserEngineRegistry final {
public:
    // 비어 있으면 넣고 참이다(같은 엔진이면 참). 다른 엔진이 있으면 거짓이고 그대로 둔다.
    bool Claim(BrowserEngine& engine) noexcept {
        if (engine_ != nullptr && engine_ != &engine) {
            return false;
        }

        engine_ = &engine;
        return true;
    }

    // 자기 것만 뺀다.
    void Release(const BrowserEngine& engine) noexcept {
        if (engine_ == &engine) {
            engine_ = nullptr;
        }
    }

    // 넣은 엔진이다. 엔진 모듈이 없으면 nullptr이다.
    BrowserEngine* Engine() const noexcept {
        return engine_;
    }

private:
    BrowserEngine* engine_ = nullptr;
};

} // namespace rocks::web

ROCKS_DECLARE_HOST_SERVICE(rocks::web::BrowserEngineRegistry, ROCKS_WEBBROWSER_API)
