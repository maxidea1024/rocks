#pragma once

#include <ModuleLoader/HostServices.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>
#include <WebBrowser/BrowserEngineRegistry.h>

namespace rocks::ui {

// 웹 페이지 엔진 자리를 호스트 서비스로 올린다. 엔진 모듈 묶음을 시작하기 전에 만들고 묶음을 내린
// 뒤 부순다(WebBrowserChromium 모듈이 시작할 때 엔진을 넣고 내릴 때 뺀다).
class DemoBrowserEngines {
public:
    explicit DemoBrowserEngines(HostServices& services) noexcept;
    ~DemoBrowserEngines() noexcept;

    DemoBrowserEngines(const DemoBrowserEngines&) = delete;
    DemoBrowserEngines& operator=(const DemoBrowserEngines&) = delete;

    // 엔진이 없는 플랫폼이면 null이다.
    web::BrowserEngine* Engine() const noexcept {
        return registry_.Engine();
    }

private:
    HostServices& services_;
    web::BrowserEngineRegistry registry_;
    bool registered_ = false;
};

// 창마다 WebBrowserPresenter를 붙인다(탭을 떼어 낸 창 포함). UiWindowSet에 창을 더하기 전에
// AddListener로 등록한다.
class DemoWebBrowsers final : public UiWindowSetListener {
public:
    DemoWebBrowsers(Allocator& allocator, web::BrowserEngine& engine,
                    UiRenderer& renderer) noexcept;

    void OnWindowAdded(UiWindow& window) noexcept override;

private:
    Allocator& allocator_;
    web::BrowserEngine& engine_;
    UiRenderer& renderer_;
};

} // namespace rocks::ui
