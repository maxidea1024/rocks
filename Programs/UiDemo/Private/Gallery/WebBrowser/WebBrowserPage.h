#pragma once

#include "../GalleryParts.h"

#include <UiFramework/Controls/EditableTextBox.h>
#include <UiWebBrowser/WebBrowserView.h>

namespace rocks::ui::gallery {

// Web Browser 탭이다(Docs/Design/UiToolkit/54-WebBrowser.ko.md). 뒤로·앞으로·다시 읽기 버튼과 주소
// 칸, 웹 화면이다(UE SWebBrowser의 조작 막대). 처음에는 네트워크를 쓰지 않는 안내 문서를 연다. 웹
// 페이지 엔진이 없는 플랫폼과 화면 밖 캡처에서는 웹 화면이 바탕만 보인다. context는 페이지보다 오래
// 살아야 한다.
//
// 사용 예:
//   auto page = WebBrowserPage::Create(context);
//   (void)AddTab(dock, WebBrowserTab, page.Value()->Root());
class WebBrowserPage {
public:
    static Result<SharedPtr<WebBrowserPage>> Create(GalleryContext& context) noexcept;

    explicit WebBrowserPage(GalleryContext& context) noexcept;

    SharedPtr<Element> Root() const noexcept;
    // 웹 화면이다(self-test 접근자).
    WebBrowserView& View() const noexcept;

private:
    Result<void> Initialize(const WeakPtr<WebBrowserPage>& self) noexcept;
    // 주소 칸의 주소를 연다. 형식(https:// 등)을 적지 않았으면 https다.
    void Open(StringView address) noexcept;
    void ShowStatus(StringView message) noexcept;
    void UpdateControls() noexcept;

    GalleryContext& context_;
    SharedPtr<Element> root_;
    SharedPtr<Button> back_;
    SharedPtr<Button> forward_;
    SharedPtr<Button> reload_;
    SharedPtr<EditableTextBox> address_;
    SharedPtr<TextLabel> status_;
    SharedPtr<WebBrowserView> view_;
};

} // namespace rocks::ui::gallery
