#pragma once

#include <Core/Text/StringView.h>
#include <WebBrowser/BrowserTypes.h>

namespace rocks::web {

// 페이지에서 일어난 일을 받는다(UE IWebBrowserWindow의 이벤트 묶음). 기본은 아무것도 하지 않는다.
//
// 스레드·재진입: 모두 게임 lane에서 BrowserEngine::Pump나 Browser 함수 안에서 불린다. 이 안에서
// Browser의 다른 함수를 불러도 되지만 그 Browser를 부수면 안 된다. StringView와 화면은 호출
// 동안만 유효하다.
class BrowserObserver {
public:
    virtual ~BrowserObserver() noexcept = default;

    virtual void OnFramePainted(const BrowserFrame& frame) noexcept {
        (void)frame;
    }

    // 주 프레임의 주소가 바뀌었다(같은 문서 안 이동 포함).
    virtual void OnUrlChanged(StringView url) noexcept {
        (void)url;
    }

    virtual void OnTitleChanged(StringView title) noexcept {
        (void)title;
    }

    // 문서 상태나 뒤로·앞으로 갈 수 있는지가 바뀌었다(값은 Browser에 묻는다).
    virtual void OnDocumentStateChanged(DocumentState state) noexcept {
        (void)state;
    }

    virtual void OnCursorChanged(input::MouseCursor cursor) noexcept {
        (void)cursor;
    }

    // 페이지가 새 창을 열려고 했다. 엔진은 창을 열지 않는다.
    virtual void OnPopupRequested(StringView url) noexcept {
        (void)url;
    }

    // 페이지의 글자 칸에 초점이 들어왔거나(editable 참) 나갔다. IME를 켜고 끄는 데 쓴다.
    virtual void OnTextInputChanged(bool editable) noexcept {
        (void)editable;
    }

    // 조합 중인 글자의 자리다(CSS 화소). IME 후보 창을 둘 곳이다.
    virtual void OnCompositionBoundsChanged(const Box2<float>& bounds) noexcept {
        (void)bounds;
    }

    // 페이지 스크립트가 window.rocks.postMessage(text)를 불렀다. 페이지가 보낸 값이므로 믿지
    // 않는다.
    virtual void OnScriptMessage(StringView message) noexcept {
        (void)message;
    }
};

} // namespace rocks::web
