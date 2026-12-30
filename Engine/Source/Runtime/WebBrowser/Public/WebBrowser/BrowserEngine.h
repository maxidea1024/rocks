#pragma once

#include <Core/Memory/UniquePtr.h>
#include <WebBrowser/Browser.h>

namespace rocks::web {

struct BrowserDesc {
    BrowserViewport viewport{};
    // 페이지가 칠하지 않은 곳을 투명하게 둔다. 거짓이면 흰 바탕이다.
    bool transparent = false;
};

// 웹 페이지 엔진이다(UE IWebBrowserSingleton). 엔진 모듈(WebBrowserChromium)이 구현한다. 프로세스에
// 하나다.
//
// 스레드: 게임 lane에서만 쓴다.
class BrowserEngine {
public:
    virtual ~BrowserEngine() noexcept = default;

    BrowserEngine(const BrowserEngine&) = delete;
    BrowserEngine& operator=(const BrowserEngine&) = delete;

    // 페이지를 만든다. observer는 돌려준 Browser보다 오래 살아야 한다. 오류: 범위 밖 viewport
    // InvalidArgument, 엔진을 띄우지 못했으면 그 원인, 할당 실패 OutOfMemory.
    virtual Result<UniquePtr<Browser>> CreateBrowser(Allocator& allocator, const BrowserDesc& desc,
                                                     BrowserObserver& observer) noexcept = 0;
    // 밀린 일과 알림을 처리한다. 프레임마다 한 번 부르며 기다리지 않는다. 한 프레임에 여러 창이
    // 불러도 되고, 알림 안에서 다시 부르면 아무 일도 하지 않는다.
    virtual void Pump() noexcept = 0;

protected:
    BrowserEngine() noexcept = default;
};

} // namespace rocks::web
