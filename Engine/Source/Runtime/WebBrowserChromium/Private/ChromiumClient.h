#pragma once

#include "ChromiumCounted.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Input/InputTypes.h>
#include <Platform/Sync.h>
#include <WebBrowser/BrowserObserver.h>
#include <WebBrowser/BrowserTypes.h>

namespace rocks::web {

// 페이지 하나가 CEF에서 받는 알림의 처리기다(cef_client_t와 하위 처리기). CEF 스레드(와 문서 답은
// IO 스레드)에서 불리며, 알림을 쌓아 두면 Deliver가 게임 스레드에서 BrowserObserver에 전한다. 두
// 스레드가 다른 macOS에서도 관찰자는 게임 스레드만 보고, CEF 콜백 안에서 우리 코드가 CEF를 다시
// 부르는 일이 없다.
//
// CEF가 페이지를 닫은 뒤에도 잠시 참조하므로 ChromiumPage보다 오래 살 수 있다.
class ChromiumClient final : public ChromiumCounted {
public:
    ChromiumClient(Allocator& allocator, const ChromiumFunctions& functions,
                   const BrowserViewport& viewport,
                   platform::Atomic<uint32>& openBrowsers) noexcept;

    static Result<ChromiumClient*> Create(Allocator& allocator, const ChromiumFunctions& functions,
                                          const BrowserViewport& viewport,
                                          platform::Atomic<uint32>& openBrowsers) noexcept;

    // CEF에 넘길 포인터다(참조 하나를 더한다).
    cef_client_t* Share() noexcept {
        return client_.Share();
    }

    // 다음 화면부터 이 크기다. 부른 뒤 cef_browser_host_t::was_resized를 부른다.
    void SetViewport(const BrowserViewport& viewport) noexcept;

    // 문서를 처음 요청했다. 그 전의 about:blank 알림은 버린다.
    void BeginDocument() noexcept;

    // url(정규화한 주소)을 열 때 네트워크 대신 html로 답한다. 마지막 하나만 기억한다. 다른
    // 주소로 가도 남아 있어 뒤로 가기와 다시 읽기가 같은 문서를 얻는다.
    Result<void> SetDocument(StringView url, StringView html) noexcept;

    bool CanGoBack() const noexcept;
    bool CanGoForward() const noexcept;

    // 쌓인 알림을 observer에 전한다(게임 스레드).
    void Deliver(BrowserObserver& observer) noexcept;

    // 이 뒤로 알림을 쌓지 않는다. 페이지를 닫을 때 부른다.
    void Close() noexcept;

private:
    // 전하지 않은 알림이다. 화면·주소·제목처럼 마지막 값만 뜻이 있는 것은 하나만 둔다.
    struct Mail {
        explicit Mail(Allocator& allocator) noexcept
            : url(allocator), title(allocator), popups(allocator), messages(allocator) {
        }

        bool urlChanged = false;
        bool titleChanged = false;
        bool stateChanged = false;
        bool cursorChanged = false;
        bool editableChanged = false;
        bool compositionChanged = false;
        DocumentState state = DocumentState::NoDocument;
        input::MouseCursor cursor = input::MouseCursor::Arrow;
        bool editable = false;
        Box2<float> composition{};
        String url;
        String title;
        Array<String> popups;
        Array<String> messages;
    };

    // 한 장의 화면이다. valid는 pixels가 CEF의 앞 화면과 같아 바뀐 곳만 옮겨도 되는가다.
    struct Surface {
        explicit Surface(Allocator& allocator) noexcept : pixels(allocator) {
        }

        uint32 width = 0;
        uint32 height = 0;
        bool valid = false;
        Array<uint8> pixels;
    };

    void Destroy() noexcept override;

    void BindClient() noexcept;
    void BindLoad() noexcept;
    void BindDisplay() noexcept;
    void BindRender() noexcept;
    void BindGuards() noexcept;

    void SetState(DocumentState state) noexcept;
    void Paint(cef_paint_element_type_t type, Span<const cef_rect_t> dirty, const uint8* pixels,
               uint32 width, uint32 height) noexcept;
    // 열린 select 목록(PET_POPUP)을 화면에 겹친다.
    void BlendPopup() noexcept;
    void PushText(Array<String>& list, const cef_string_t* text) noexcept;

    Allocator& allocator_;
    const ChromiumFunctions& functions_;
    platform::Atomic<uint32>& openBrowsers_;

    ChromiumHandler<cef_client_t> client_;
    ChromiumHandler<cef_life_span_handler_t> lifeSpan_;
    ChromiumHandler<cef_load_handler_t> load_;
    ChromiumHandler<cef_display_handler_t> display_;
    ChromiumHandler<cef_render_handler_t> render_;
    ChromiumHandler<cef_request_handler_t> request_;
    ChromiumHandler<cef_resource_request_handler_t> resource_;
    ChromiumHandler<cef_context_menu_handler_t> menu_;
    ChromiumHandler<cef_jsdialog_handler_t> scriptDialog_;
    ChromiumHandler<cef_dialog_handler_t> fileDialog_;
    ChromiumHandler<cef_download_handler_t> download_;

    // 아래 칸을 모두 지킨다.
    mutable platform::Mutex mutex_;
    BrowserViewport viewport_;
    Mail mail_;
    // CEF가 칠하는 화면과 관찰자에 보여 주는 화면이다. Deliver가 맞바꾼다.
    Surface back_;
    Surface front_;
    bool painted_ = false;
    Surface popup_;
    cef_rect_t popupRect_{};
    bool popupVisible_ = false;
    String documentUrl_;
    String documentHtml_;
    bool begun_ = false;
    bool closed_ = false;
    bool loadFailed_ = false;
    bool canGoBack_ = false;
    bool canGoForward_ = false;
};

} // namespace rocks::web
