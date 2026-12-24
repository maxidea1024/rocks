#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/WindowHostLog.h>

#include <Core/Diagnostics/Log.h>
#include <PlatformWindow/ScreenPixel.h>

namespace rocks::ui {

UiWindow::UiWindow(Allocator& allocator, UiRenderer& renderer, UniquePtr<platform::Window> window,
                   const SharedPtr<Element>& content) noexcept
    : renderer_(renderer), window_(Move(window)), content_(content), app_(allocator),
      adapter_(app_), queue_(allocator), held_(allocator), consumed_(allocator), batch_(allocator),
      surfaces_(allocator, renderer), shownTitle_(allocator) {
    // 색을 정하지 않은 글자는 테마 전경색이다(UE SWindow DefaultForeground — 53.16.2절). 테마 색은
    // 루트가 받는 소스라 실패하지 않는다.
    (void)app_.SetForegroundColor(ColorRef::FromTheme(ThemeSlot::Foreground));
    app_.SetRoot(content_);
    // 팝업(메뉴·툴팁·콤보)은 그 앵커가 놓인 모니터의 작업 영역 안에만 놓인다(UW7d). UI 좌표는
    // client 픽셀과 같다. 등록에 실패하면 팝업이 창 경계만 지킨다.
    (void)app_.SetPopupWorkArea(
        Element::PopupWorkArea::CreateLambda([this](Vec2 point, Box2<float>& area) noexcept {
            IntVec2 client;
            if (!math::TryTruncToInt32(point.x, client.x) ||
                !math::TryTruncToInt32(point.y, client.y)) {
                return false;
            }

            auto work = window_->WorkAreaAt(client);
            if (!work) {
                return false;
            }

            const IntRect rect = work.Value();
            area = {{static_cast<float>(rect.min.x), static_cast<float>(rect.min.y)},
                    {static_cast<float>(rect.max.x), static_cast<float>(rect.max.y)}};
            return true;
        }));
    // 편집 칸은 이 창의 IME 문맥이 된다(Docs/Design/UiToolkit 19.2절).
    auto service = SharedPtr<WindowTextInput>::TryMake(allocator, *window_);
    if (service) {
        textInput_ = Move(service.Value());
        (void)app_.SetTextInputService(textInput_);
    }

    // 끄는 동안 커서를 숨기고 놓으면 되돌린다(23.5절). 만들지 못하면 잠금은 capture만 한다.
    auto pointer = SharedPtr<WindowCursor>::TryMake(allocator, *window_);
    if (pointer) {
        cursor_ = Move(pointer.Value());
        (void)app_.SetCursorService(cursor_);
    }

    // 스포이드가 OS 커서 아래 화소를 읽는다(25.8절). 읽을 수 없는 플랫폼은 달지 않는다(버튼
    // 비활성).
    if (platform::CanReadScreenPixels()) {
        auto screen = SharedPtr<DesktopScreenColor>::TryMake(allocator);
        Result<void> attached =
            screen ? Result<void>::Success() : Result<void>::Failure(screen.Error());
        if (attached) {
            screenColor_ = Move(screen.Value());
            attached = app_.SetScreenColorService(screenColor_);
        }

        if (!attached) {
            Log::Warning(LogUiWindowHost,
                         "The screen color service could not be attached ({Error}); the eye "
                         "dropper is disabled",
                         ErrorCodeName(attached.Error()));
        }
    }

    // 리치 텍스트 링크가 href를 OS 기본 처리기로 연다(27.10절). 없으면 링크가 경고만 남긴다.
    auto linkService = SharedPtr<SystemLinkService>::TryMake(allocator, allocator);
    Result<void> linked =
        linkService ? Result<void>::Success() : Result<void>::Failure(linkService.Error());
    if (linked) {
        links_ = Move(linkService.Value());
        linked = app_.SetLinkService(links_);
    }

    if (!linked) {
        Log::Warning(LogUiWindowHost,
                     "The link service could not be attached ({Error}); rich text links do not "
                     "open",
                     ErrorCodeName(linked.Error()));
    }

    // 제목 막대 반짝임·작업 표시줄 주의다(39.1절). 제목 막대는 AttachChrome이 단다.
    auto attention = SharedPtr<NativeWindowAttention>::TryMake(allocator, *window_);
    Result<void> attended =
        attention ? Result<void>::Success() : Result<void>::Failure(attention.Error());
    if (attended) {
        attention_ = Move(attention.Value());
        attended = app_.SetWindowAttentionService(attention_);
    }

    if (!attended) {
        Log::Warning(LogUiWindowHost,
                     "The window attention service could not be attached ({Error}); window "
                     "flashing is disabled",
                     ErrorCodeName(attended.Error()));
    }

    // 화면 판독기와 UI 자동화 도구에 이 창을 내준다(53.14.5절).
    auto accessibility = WindowAccessibility::Attach(allocator, app_, *window_);
    if (accessibility) {
        accessibility_ = Move(accessibility.Value());
    } else {
        Log::Warning(LogUiWindowHost,
                     "The accessibility service could not be attached ({Error}); screen readers "
                     "cannot read the window",
                     ErrorCodeName(accessibility.Error()));
    }
}

UiWindow::~UiWindow() noexcept {
    // 창이 멤버 중 거의 마지막에 파괴되므로 그 전에 이 객체를 가리키는 콜백을 먼저 끊는다.
    window_->SetLiveResizeHandler({});
    // OS 파일 drop·drag 처리기도 이 창과 집합을 잡는다(Docs/Design/UiToolkit 33.13절). 처리기를
    // 걸지 않은 창이나 지원하지 않는 플랫폼에서 비우기는 할 일이 없다.
    if (osFileDrag_) {
        // 처리기를 걸 수 있었던 창이라 비우기는 실패하지 않는다 — 실패하면 원인을 남긴다.
        if (auto cleared = window_->SetOsFileDropHandler({}); !cleared) {
            Log::Warning(LogUiWindowHost, "The OS file drop handler could not be cleared: {Error}",
                         ErrorCodeName(cleared.Error()));
        }

        if (auto cleared = window_->SetOsFileDragHandler({});
            !cleared && cleared.Error() != ErrorCode::Unsupported) {
            Log::Warning(LogUiWindowHost, "The OS file drag handler could not be cleared: {Error}",
                         ErrorCodeName(cleared.Error()));
        }
    }

    // 팝업 공급자는 이 객체를 잡는다 — 내용이 더 오래 살 수 있어 먼저 뗀다.
    (void)app_.SetPopupWorkArea({});
    // 편집 요소가 서비스를 더 오래 쥘 수 있어 창과의 연결을 먼저 끊는다.
    if (textInput_) {
        textInput_->Detach();
    }

    if (cursor_) {
        cursor_->Detach();
    }

    if (attention_) {
        attention_->Detach();
    }

    if (accessibility_) {
        accessibility_->Detach();
    }

    // 루트를 떼고 미룬 해체 통지를 돌린다(Docs/Design/UiToolkit 21.4절 — Application 소멸 전).
    app_.Shutdown();
    // 창 표면 파괴는 그 창의 프레임이 모두 처리될 때까지 기다린다. 그 뒤 native 창이 부서진다
    // (window_ 멤버는 이 본문 뒤에 파괴된다 — Docs/Design/UiToolkit 18.4절).
    if (!surface_.IsNull()) {
        (void)renderer_.DestroyWindowSurface(surface_);
    }
}

} // namespace rocks::ui
