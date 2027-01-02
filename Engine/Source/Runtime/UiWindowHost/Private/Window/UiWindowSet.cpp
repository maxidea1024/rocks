#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWindowHost/WindowHostLog.h>

#include "UiWindowChildService.h"
#include "UiWindowModalService.h"
#include "UiWindowSystemModalService.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <Core/Text/String.h>
#include <Localization/TextContext.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiCore/Rendering/ContentRevision.h>
#include <UiCore/TimeUnits.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Window/WindowTitleBar.h>

namespace rocks::ui {

namespace {

// 기다릴 마감이 없을 때 쉬는 상한(ms)과 초 → ms 배율이다.
constexpr uint32 MaxIdleWaitMilliseconds = 1000;
// 백그라운드 작업이 남았을 때의 유휴 대기 상한이다(약 한 프레임 — Docs/Design/UiToolkit 33.13절).
constexpr uint32 BackgroundUpdateMilliseconds = 16;
constexpr double MillisecondsPerSecond = 1000.0;
// 창 하나의 입력 큐 용량(이벤트 수)이다. 넘치면 오래된 것부터 버리고 수를 센다.
constexpr usize InputQueueCapacity = 1024;
// OS 끌기 바로 그리기의 최대 횟수다(그리는 동안의 콜백이 다시 무효화하면 한 번 더 — 36.10절).
constexpr uint32 OsFileDragRenderPasses = 2;

// 프레임에서 그리는 창인지다. 최소화했거나 크기가 없거나 닫히는 창은 그리지 않는다.
bool IsDrawn(const platform::Window& window) noexcept {
    return !window.IsMinimized() && window.Width() != 0 && window.Height() != 0 &&
           !window.IsCloseRequested();
}

} // namespace

UiWindowSet::UiWindowSet(Allocator& allocator, UiRenderer& renderer,
                         const SharedPtr<CommandList>& commands, VectorImageAtlas& icons,
                         TitleFactory&& makeTitle) noexcept
    : allocator_(allocator), renderer_(renderer), commands_(commands), icons_(icons),
      makeTitle_(Move(makeTitle)), windows_(allocator), listeners_(allocator), frame_(allocator),
      closed_(allocator), modals_(allocator), children_(allocator), systemModalTasks_(allocator),
      systemModalDisabled_(allocator), pumpQueue_(allocator), filtered_(allocator) {
    materialOrigin_ = ReadMaterialClock();
}

UiWindowSet::~UiWindowSet() noexcept {
    // listener는 집합보다 먼저 떼야 한다(계약 — 남은 listener는 소멸 뒤 이 객체를 건드린다).
    if (!listeners_.IsEmpty()) {
        Log::Error(LogUiWindowHost,
                   "The window set is destroyed with {Count} listener(s) still attached; remove "
                   "them first",
                   listeners_.Size());
    }

    // 창마다 listener OnWindowRemoved를 부르고 뺀다(주 창은 마지막).
    for (usize index = 0; index < windows_.SlotCount(); ++index) {
        const SlotHandle handle = windows_.HandleAt(index);
        if (!handle.IsNull() && handle != primary_) {
            RemoveAt(handle);
        }
    }

    if (!primary_.IsNull()) {
        RemoveAt(primary_);
    }
}

void UiWindowSet::SetFrameStats(bool enabled) noexcept {
    frameStats_ = enabled;
    ApplyFrameStats();
}

void UiWindowSet::SetFrameSamples(FrameSamples* samples) noexcept {
    frameSamples_ = samples;
    pendingSample_ = {};
    ApplyFrameStats();
}

void UiWindowSet::ApplyFrameStats() noexcept {
    // 표본을 모으면 시계를 읽되 평균 로그는 --frame-stats일 때만 남긴다(50.2절).
    const bool enabled = frameStats_ || frameSamples_ != nullptr;
    submitStats_.SetEnabled(enabled);
    submitStats_.SetLogging(frameStats_);
    for (usize index = 0; index < windows_.SlotCount(); ++index) {
        if (const UniquePtr<UiWindow>* window = windows_.FindAt(index); window && *window) {
            (*window)->stats_.SetEnabled(enabled);
            (*window)->stats_.SetLogging(frameStats_);
        }
    }
}

void UiWindowSet::SetWindowImages(Span<const platform::WindowIconImage> icons,
                                  Span<const platform::WindowIconImage> eyeDropperCursor,
                                  Vec2 eyeDropperHotspot) noexcept {
    windowIcons_ = icons;
    eyeDropperCursor_ = eyeDropperCursor;
    eyeDropperHotspot_ = eyeDropperHotspot;
}

void UiWindowSet::SetMainMenu(MainMenuFactory&& makeMenu) noexcept {
    makeMenu_ = Move(makeMenu);
}

void UiWindowSet::SetAppStyle(StringView name) noexcept {
    appStyle_ = name;
}

void UiWindowSet::SetTextContextProvider(TextContextProvider* provider) noexcept {
    textProvider_ = provider;
    // 글꼴 언어를 먼저 맞춘다(아래에서 창 문맥을 바꾸며 셰이핑하는 레이블이 새 글꼴을 쓰게).
    SyncFontCulture();
    for (usize index = 0; index < windows_.SlotCount(); ++index) {
        const SlotHandle handle = windows_.HandleAt(index);
        if (!handle.IsNull()) {
            windows_[handle]->App().SetTextContextProvider(provider);
        }
    }
}

Result<void> UiWindowSet::SetTextKeyViewer(const SharedPtr<TextShaper>& shaper) noexcept {
    textKeyShaper_ = shaper;
    Result<void> first = Result<void>::Success();
    for (usize index = 0; index < windows_.SlotCount(); ++index) {
        const SlotHandle handle = windows_.HandleAt(index);
        if (handle.IsNull()) {
            continue;
        }

        UiWindow& window = *windows_[handle];
        if (!shaper) {
            window.textKeyViewer_.Reset();
            continue;
        }

        // 새 viewer를 먼저 건 뒤 바꾼다(실패하면 그 창은 앞 viewer를 그대로 쓴다). 바꿀 때 앞
        // viewer가 버려지며 전처리기를 떼므로 단축키를 두 번 보지 않는다.
        auto viewer = TextKeyViewer::Attach(window.App(), allocator_, shaper);
        if (!viewer) {
            Log::Error(LogUiWindowHost,
                       "The text key viewer could not be attached to a window ({Error})",
                       ErrorCodeName(viewer.Error()));
            if (first) {
                first = Result<void>::Failure(viewer.Error());
            }

            continue;
        }

        ConnectTextPicker(window, *viewer.Value());
        window.textKeyViewer_ = Move(viewer.Value());
    }

    return first;
}

void UiWindowSet::SetOnTextPicked(TextPickHandler&& handler) noexcept {
    onTextPicked_ = Move(handler);
    if (!onTextPicked_.IsBound()) {
        pendingTextPick_.Reset();
    }

    for (usize index = 0; index < windows_.SlotCount(); ++index) {
        const SlotHandle handle = windows_.HandleAt(index);
        if (!handle.IsNull() && windows_[handle]->textKeyViewer_) {
            ConnectTextPicker(*windows_[handle], *windows_[handle]->textKeyViewer_);
        }
    }
}

void UiWindowSet::ConnectTextPicker(UiWindow& window, TextKeyViewer& viewer) noexcept {
    // 받을 쪽이 없으면 viewer도 비워 그 단축키가 지나가게 한다.
    if (!onTextPicked_.IsBound()) {
        viewer.SetOnTextPicked({});
        return;
    }

    const UiWindow* source = &window;
    viewer.SetOnTextPicked(TextKeyViewer::TextPickHandler::CreateLambda(
        [this, source](const Text& text, const TextContextSnapshot& context,
                       const Box2<float>& area) noexcept {
            pendingTextPick_ = PendingTextPick{text.Clone(), context, source, area};
        }));
}

void UiWindowSet::DeliverTextPick() noexcept {
    if (!pendingTextPick_) {
        return;
    }

    // handler가 다시 고를 수 있으므로 먼저 비운다.
    const PendingTextPick pick = Move(*pendingTextPick_);
    pendingTextPick_.Reset();
    UiWindow* window = nullptr;
    for (const auto& candidate : windows_) {
        if (candidate.Get() == pick.window && !candidate->removePending_) {
            window = candidate.Get();
        }
    }

    onTextPicked_.ExecuteIfBound({pick.text, pick.context, window, pick.area});
}

void UiWindowSet::SetFontText(FontText* font) noexcept {
    font_ = font;
    SyncFontCulture();
}

void UiWindowSet::SyncFontCulture() noexcept {
    if (font_ == nullptr) {
        return;
    }

    TextContextProvider* provider =
        textProvider_ != nullptr ? textProvider_ : DefaultTextContextProvider();
    if (provider == nullptr) {
        return;
    }

    const TextContextSnapshot context = provider->Acquire();
    if (!context.IsValid()) {
        platform::Fatal("A text context provider returned an invalid context");
    }

    // 같은 언어면 FontText가 아무것도 하지 않는다(세대도 그대로다).
    const uint64 generation = font_->ShapingGeneration();
    auto set = font_->SetCulture(context.Culture());
    if (!set) {
        if (context.Revision() != fontCultureFailedRevision_) {
            fontCultureFailedRevision_ = context.Revision();
            Log::Error(LogUiWindowHost,
                       "The font culture could not be set to '{Culture}' ({Error})",
                       context.Culture(), ErrorCodeName(set.Error()));
        }

        return;
    }

    if (font_->ShapingGeneration() == generation) {
        return;
    }

    // 글꼴 언어가 바뀌었다: 문맥이 그대로인 창(다른 공급자를 건 창, 문맥이 먼저 바뀐 창, 실패 뒤
    // 재시도)도 다음 측정에서 다시 적용하게 모든 창에 건다(UE InvalidateAllWidgets).
    InvalidateAllTextShaping();
}

void UiWindowSet::SetFontRasterPolicySource(Delegate<text::FontRasterPolicy()>&& source) noexcept {
    fontRasterPolicy_ = Move(source);
    SyncFontRasterPolicy();
}

void UiWindowSet::SyncFontRasterPolicy() noexcept {
    if (font_ == nullptr || !fontRasterPolicy_.IsBound()) {
        return;
    }

    // 같은 정책이면 FontText가 아무것도 하지 않는다(세대도 그대로다).
    const uint64 generation = font_->ShapingGeneration();
    font_->SetRasterPolicy(fontRasterPolicy_.Execute());
    if (font_->ShapingGeneration() != generation) {
        // 셰이핑 때 만든 글리프(거리장 값 포함)를 새 방식으로 다시 만들게 한다.
        InvalidateAllTextShaping();
    }
}

void UiWindowSet::SetHangulWrappingSource(Delegate<text::HangulWrapping()>&& source) noexcept {
    hangulWrapping_ = Move(source);
    SyncHangulWrapping();
}

void UiWindowSet::SyncHangulWrapping() noexcept {
    if (font_ == nullptr || !hangulWrapping_.IsBound()) {
        return;
    }

    const uint64 generation = font_->ShapingGeneration();
    font_->SetHangulWrapping(hangulWrapping_.Execute());
    if (font_->ShapingGeneration() != generation) {
        InvalidateAllTextShaping();
    }
}

void UiWindowSet::SetAccessibilityEnabledSource(Delegate<bool()>&& source) noexcept {
    accessibilityEnabled_ = Move(source);
}

void UiWindowSet::PumpFontDistanceFields() noexcept {
    if (font_ == nullptr) {
        return;
    }

    auto pumped = font_->PumpDistanceFields();
    if (!pumped) {
        if (pumped.Error() != fontPumpError_) {
            fontPumpError_ = pumped.Error();
            Log::Error(LogUiWindowHost,
                       "Font distance field generation could not continue ({Error}); the glyphs "
                       "keep their placeholders",
                       ErrorCodeName(pumped.Error()));
        }

        return;
    }

    fontPumpError_ = ErrorCode::None;
    // 자리와 metric이 같아 다시 셰이핑하지 않는다. 바뀐 페이지는 그리기의 Upload가 올린다.
    if (pumped.Value()) {
        ++fontCommitSerial_;
    }
}

void UiWindowSet::SetFontUnloadFacesSource(Delegate<bool()>&& source) noexcept {
    fontUnloadFaces_ = Move(source);
}

void UiWindowSet::BeginFontFrame() noexcept {
    if (font_ == nullptr) {
        return;
    }

    if (fontUnloadFaces_.IsBound()) {
        font_->SetUnloadFacesOnFlush(fontUnloadFaces_.Execute());
    }

    if (font_->BeginFrame()) {
        InvalidateAllTextShaping();
    }
}

void UiWindowSet::InvalidateAllTextShaping() noexcept {
    for (usize index = 0; index < windows_.SlotCount(); ++index) {
        const SlotHandle handle = windows_.HandleAt(index);
        if (!handle.IsNull()) {
            windows_[handle]->App().InvalidateTextShaping();
        }
    }
}

Result<void> UiWindowSet::SetAssetResolver(UiAssetResolver* resolver) noexcept {
    assetResolver_ = resolver;
    ErrorCode first = ErrorCode::None;
    for (usize index = 0; index < windows_.SlotCount(); ++index) {
        const SlotHandle handle = windows_.HandleAt(index);
        if (handle.IsNull()) {
            continue;
        }

        // 한 창이 실패해도 나머지 창에는 단다(첫 오류를 돌려준다).
        if (auto attached = windows_[handle]->App().SetAssetResolver(resolver);
            !attached && first == ErrorCode::None) {
            first = attached.Error();
        }
    }

    return first == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(first);
}

Result<void> UiWindowSet::SetStyleRegistry(const SharedPtr<StyleRegistry>& styles) noexcept {
    if (!windows_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    styles_ = styles;
    return Result<void>::Success();
}

Result<void> UiWindowSet::AddListener(UiWindowSetListener& listener) noexcept {
    for (UiWindowSetListener* existing : listeners_) {
        if (existing == &listener) {
            return Result<void>::Success();
        }
    }

    return listeners_.TryPushBack(&listener);
}

void UiWindowSet::RemoveListener(UiWindowSetListener& listener) noexcept {
    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (listeners_[index] == &listener) {
            (void)listeners_.TryRemoveAt(index, 1);
            return;
        }
    }
}

UiWindow* UiWindowSet::Primary() noexcept {
    return primary_.IsNull() ? nullptr : windows_[primary_].Get();
}

bool UiWindowSet::AnyMenusOpen() noexcept {
    for (usize index = 0; index < windows_.SlotCount(); ++index) {
        const SlotHandle handle = windows_.HandleAt(index);
        if (!handle.IsNull() && windows_[handle]->App().HasOpenPopups()) {
            return true;
        }
    }

    return false;
}

Result<void> UiWindowSet::CollectWindows(Array<UiWindow*>& out) noexcept {
    out.Clear();
    if (UiWindow* primary = Primary()) {
        if (auto added = out.TryPushBack(primary); !added) {
            return added;
        }
    }

    for (usize index = 0; index < windows_.SlotCount(); ++index) {
        const SlotHandle handle = windows_.HandleAt(index);
        if (handle.IsNull() || handle == primary_) {
            continue;
        }

        if (auto added = out.TryPushBack(windows_[handle].Get()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> UiWindowSet::SetTitle(UiWindow& window, const Text& title) noexcept {
    const UniquePtr<UiWindow>* found = windows_.Find(window.slot_);
    if (found == nullptr || found->Get() != &window) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    window.title_ = title.Clone();
    // 다음 Step이 새 제목을 풀어 OS에 넘긴다(같은 글자면 넘기지 않는 규칙은 SyncTitle 그대로).
    window.titleRevision_ = NotAppliedTextRevision;
    if (!window.chrome_ || !window.chrome_->TitleBar()) {
        return Result<void>::Success();
    }

    SharedPtr<TextLabel> label;
    if (window.title_.IsValid()) {
        auto made = MakeTitle(window.title_, DefaultWindowStyle().title.font);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        label = Move(made.Value());
    }

    return window.chrome_->TitleBar()->SetTitle(Move(label));
}

void UiWindowSet::SetWindowsHidden(bool hidden) noexcept {
    windowsHidden_ = hidden;
}

void UiWindowSet::RevealWindow(UiWindow& window) noexcept {
    if (!windowsHidden_) {
        window.window_->ShowAndActivate();
    }
}

void UiWindowSet::SetCloseGuard(Delegate<bool()>&& guard) noexcept {
    closeGuard_ = Move(guard);
}

Result<SharedPtr<TextLabel>> UiWindowSet::MakeTitle(const Text& text,
                                                    const FontStyle& font) noexcept {
    if (!makeTitle_.IsBound()) {
        return Result<SharedPtr<TextLabel>>::Success(SharedPtr<TextLabel>{});
    }

    return makeTitle_.Execute(text, font);
}

Result<void> UiWindowSet::AttachPlainRoot(UiWindow& host,
                                          const MainMenuFactory* makeMenu) noexcept {
    // OS 테두리 창(직접 그린 테두리를 못 쓰는 플랫폼)의 루트도 WindowChrome처럼 Overlay(팝업
    // 호스트)다 — 주 메뉴가 없는 창도 콤보·문맥 메뉴가 팝업을 연다.
    auto root = SharedPtr<Overlay>::TryMake(allocator_, allocator_);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    SharedPtr<Element> body = host.content_;
    if (makeMenu != nullptr) {
        // 주 메뉴는 내용 위 줄에 둔다(UW7c R11).
        auto menu = makeMenu->Execute(host.app_, *host.window_);
        if (!menu) {
            return Result<void>::Failure(menu.Error());
        }

        auto stack = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
        if (!stack) {
            return Result<void>::Failure(stack.Error());
        }

        auto added = stack.Value()->TryAddSlot(menu.Value(), Auto);
        if (added) {
            added = stack.Value()->TryAddSlot(host.content_, Fill(1));
        }

        if (!added) {
            return added;
        }

        body = Move(stack.Value());
    }

    if (auto added = root.Value()->TryAddChild(body); !added) {
        return added;
    }

    host.app_.SetRoot(root.Value());
    return Result<void>::Success();
}

Result<void> UiWindowSet::AttachChrome(UiWindow& host, bool modal,
                                       const MainMenuFactory& windowMenu) noexcept {
    // 창 공장이 먼저이고, 비었으면 주 창만 SetMainMenu의 공장을 쓴다(33.21절 1).
    const MainMenuFactory* makeMenu = nullptr;
    if (windowMenu.IsBound()) {
        makeMenu = &windowMenu;
    } else if (host.primary_ && makeMenu_.IsBound()) {
        makeMenu = &makeMenu_;
    }

    if (host.window_->Frame() != platform::WindowFrame::Custom) {
        return AttachPlainRoot(host, makeMenu);
    }

    auto bar = SharedPtr<WindowTitleBar>::TryMake(allocator_, allocator_);
    auto chrome = SharedPtr<WindowChrome>::TryMake(allocator_, allocator_);
    if (!bar || !chrome) {
        return Result<void>::Failure(!bar ? bar.Error() : chrome.Error());
    }

    // 무효 제목이면 제목 막대에 제목이 없다.
    SharedPtr<TextLabel> titleLabel;
    if (host.title_.IsValid()) {
        auto label = MakeTitle(host.title_, DefaultWindowStyle().title.font);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        titleLabel = Move(label.Value());
    }

    // 메뉴가 있는 창은 제목 막대 왼쪽에 둔다(UE 에디터 메인 프레임·에셋 편집기 창).
    SharedPtr<Element> menu;
    if (makeMenu != nullptr) {
        auto made = makeMenu->Execute(host.app_, *host.window_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        menu = Move(made.Value());
    }

    // 창 버튼은 그 창의 동작을 부른다(닫기는 OS 닫기 경로를 탄다). 창이 UiWindow보다 먼저 사라지지
    // 않으므로 창 포인터를 그대로 잡는다. 전체 화면이면 최대화 자리 버튼이 전체 화면을 끈다.
    platform::Window* window = host.window_.Get();
    auto built = bar.Value()->Construct(
        {.title = Move(titleLabel),
         .leftContent = Move(menu),
         .largeAppIcon = host.primary_ && largeAppIcon_,
         // 모달 창과 최소화·최대화를 허용하지 않는 창은 단추를 끈다(41.3절 — UE
         // SupportsMinimize·SupportsMaximize(false), SWindowTitleBar IsEnabled(HasMinimizeBox)).
         .canMinimize = !modal && window->IsMinimizable(),
         .canMaximize = !modal && window->IsResizable() && window->IsMaximizable(),
         .makeLabel =
             TitleFactory::CreateLambda([this](const Text& text, const FontStyle& font) noexcept {
                 return MakeTitle(text, font);
             }),
         .onMinimize = Delegate<void()>::CreateLambda([window]() noexcept { window->Minimize(); }),
         .onToggleMaximize = Delegate<void()>::CreateLambda([window]() noexcept {
             if (window->GetWindowMode() != platform::WindowMode::Windowed) {
                 (void)window->SetWindowMode(platform::WindowMode::Windowed);
             } else {
                 window->ToggleMaximize();
             }
         }),
         .onClose = Delegate<void()>::CreateLambda([window]() noexcept { window->RequestClose(); }),
         // 전체 화면 제목 줄 두 번 누르기는 창 모드로 돌린다(UE RequestToggleFullscreen — 19.2절).
         .onToggleFullscreen = Delegate<void()>::CreateLambda([window]() noexcept {
             (void)window->SetWindowMode(platform::WindowMode::Windowed);
         })});
    if (built) {
        built = chrome.Value()->Construct({.titleBar = bar.Value(), .content = host.content_});
    }

    if (!built) {
        return built;
    }

    host.chrome_ = Move(chrome.Value());
    host.app_.SetRoot(host.chrome_);
    if (host.attention_) {
        host.attention_->SetTitleBar(bar.Value());
    }

    return Result<void>::Success();
}

Result<UiWindow*> UiWindowSet::Add(UniquePtr<platform::Window> window,
                                   const SharedPtr<Element>& content, const Text& title) noexcept {
    return AddWindow(Move(window), content, title, false, MainMenuFactory{});
}

Result<UiWindow*> UiWindowSet::Add(UniquePtr<platform::Window> window,
                                   const SharedPtr<Element>& content, const Text& title,
                                   MainMenuFactory&& makeMenu) noexcept {
    return AddWindow(Move(window), content, title, false, makeMenu);
}

Result<UiWindow*> UiWindowSet::AddWindow(UniquePtr<platform::Window> window,
                                         const SharedPtr<Element>& content, const Text& title,
                                         bool modal, const MainMenuFactory& makeMenu) noexcept {
    if (!window || !content) {
        return Result<UiWindow*>::Failure(ErrorCode::InvalidArgument);
    }

    // 스포이드 커서 그림을 건다(25.2절). 걸지 못하면 Crosshair로 보인다.
    if (!eyeDropperCursor_.IsEmpty()) {
        if (auto set = window->SetCursorImages(input::MouseCursor::EyeDropper, eyeDropperCursor_,
                                               eyeDropperHotspot_);
            !set) {
            Log::Info(LogUiWindowHost, "EyeDropper cursor image is not set ({Error})",
                      ErrorCodeName(set.Error()));
        }
    }

    auto created =
        UniquePtr<UiWindow>::TryMake(allocator_, allocator_, renderer_, Move(window), content);
    if (!created) {
        return Result<UiWindow*>::Failure(created.Error());
    }

    UiWindow& host = *created.Value();
    host.primary_ = windows_.IsEmpty();
    host.stats_.SetEnabled(frameStats_ || frameSamples_ != nullptr);
    host.stats_.SetLogging(frameStats_);
    host.statsIndex_ = nextStatsIndex_++;
    if (!styles_) {
        auto styles = CreateStandardStyleRegistry(allocator_);
        if (!styles) {
            return Result<UiWindow*>::Failure(styles.Error());
        }

        styles_ = styles.Value();
    }

    host.app_.SetStyleRegistry(styles_);
    if (auto styled = host.app_.SetAppStyle(appStyle_); !styled) {
        return Result<UiWindow*>::Failure(styled.Error());
    }

    // 복제는 할당하지 않는다(같은 노드를 공유한다).
    host.title_ = title.Clone();
    if (host.accessibility_) {
        host.accessibility_->SetDialog(modal);
    }

    if (auto chromed = AttachChrome(host, modal, makeMenu); !chromed) {
        return Result<UiWindow*>::Failure(chromed.Error());
    }

    if (modal) {
        // 요소 초점이 없어도 대화상자가 Enter·Escape를 받는다(20.7절 창 키 대상 — UE 대화상자는
        // SWindow 자신이다).
        host.app_.SetWindowKeyTarget(host.content_);
    }

    host.app_.SetVectorImageResolver(&icons_);
    host.surfaces_.SetVectorImages(&icons_);
    auto initialized = host.app_.SetCommands({}, commands_);
    if (initialized) {
        initialized = host.queue_.TryInitialize(InputQueueCapacity);
    }

    if (!initialized) {
        return Result<UiWindow*>::Failure(initialized.Error());
    }

    // 창 표면 생성은 lane 작업이 끝날 때까지 기다리므로 실패를 바로 안다(18.4절).
    auto native = host.window_->NativeHandle();
    UiWindowSurfaceDesc desc;
    desc.nativeWindow = native.window;
    desc.nativeInstance = native.instance;
    desc.width = 1u > host.window_->Width() ? 1u : host.window_->Width();
    desc.height = 1u > host.window_->Height() ? 1u : host.window_->Height();
    auto surface = renderer_.CreateWindowSurface(desc);
    if (!surface) {
        return Result<UiWindow*>::Failure(surface.Error());
    }

    host.surface_ = surface.Value();
    // 창 테두리를 끄는 동안 호스트 루프가 멈추므로 창이 이 콜백으로 그 창만 다시 그리게 한다.
    // 시스템 모달 task 동안은 그리지 않는다(입력을 끌 수 없는 플랫폼의 재진입 — STD59).
    host.window_->SetLiveResizeHandler(
        platform::Window::LiveResizeHandler::CreateLambda([this, source = &host]() noexcept {
            if (!systemModal_ && !holding_) {
                RenderNow(*source);
            }
        }));
    if (auto attached = AttachOsFileDrag(host); !attached) {
        return Result<UiWindow*>::Failure(attached.Error());
    }

    if (auto attached = AttachModalService(host); !attached) {
        return Result<UiWindow*>::Failure(attached.Error());
    }

    if (auto attached = AttachChildService(host); !attached) {
        return Result<UiWindow*>::Failure(attached.Error());
    }

    if (auto attached = AttachSystemModalService(host); !attached) {
        return Result<UiWindow*>::Failure(attached.Error());
    }

    if (auto attached = host.App().SetAssetResolver(assetResolver_); !attached) {
        return Result<UiWindow*>::Failure(attached.Error());
    }

    if (textKeyShaper_) {
        auto viewer = TextKeyViewer::Attach(host.App(), allocator_, textKeyShaper_);
        if (!viewer) {
            return Result<UiWindow*>::Failure(viewer.Error());
        }

        ConnectTextPicker(host, *viewer.Value());
        host.textKeyViewer_ = Move(viewer.Value());
    }

    auto slot = windows_.TryAdd(Move(created.Value()));
    if (!slot) {
        return Result<UiWindow*>::Failure(slot.Error());
    }

    host.slot_ = slot.Value();
    host.App().SetTextContextProvider(textProvider_);
    if (host.primary_) {
        primary_ = slot.Value();
    }

    for (usize index = 0; index < listeners_.Size(); ++index) {
        listeners_[index]->OnWindowAdded(host);
    }

    return Result<UiWindow*>::Success(&host);
}

void UiWindowSet::Remove(UiWindow& window) noexcept {
    if (window.primary_) {
        Log::Error(LogUiWindowHost, "The primary window cannot be removed from its window set");
        return;
    }

    // OS 파일 끌기 콜백 안이면 다음 Step에서 뺀다(OS 대상 콜백 도중 창을 부수지 않는다).
    if (window.osFileDragDispatching_) {
        window.removePending_ = true;
        return;
    }

    RemoveAt(window.slot_);
}

void UiWindowSet::RemoveAt(SlotHandle slot) noexcept {
    if (slot.IsNull() || windows_.Find(slot) == nullptr) {
        return;
    }

    // owner인 모달을 먼저 뺀다(OS가 owner와 함께 owned 창을 부순다 — UE RequestDestroyWindow도
    // 자식이 먼저다).
    RemoveOwnedModals(slot);
    RemoveOwnedChildren(slot);
    // 위의 알림이 이 창을 이미 뺐을 수 있다.
    if (windows_.Find(slot) == nullptr) {
        return;
    }

    UiWindow& window = *windows_[slot];
    const bool wasActive = window.wasActive_;
    SlotHandle opener;
    const ChildWindowId child = StartChildRemoval(slot, opener);
    for (usize index = 0; index < listeners_.Size(); ++index) {
        listeners_[index]->OnWindowRemoved(window);
    }

    if (slot == primary_) {
        primary_ = {};
    }

    if (window.modal_) {
        window.modal_->Detach();
    }

    if (window.child_) {
        window.child_->Detach();
    }

    if (window.systemModal_) {
        window.systemModal_->Detach();
    }

    OnWindowRemovedForModal(slot);
    // slot을 먼저 비우고 창은 그 뒤에 부순다(33.18절 3 — 창 소멸 중 내용 Element가 창 목록을 모아도
    // 소멸 중인 창이 들지 않는다).
    {
        auto taken = windows_.TryTake(slot);
        if (!taken) {
            Log::Error(LogUiWindowHost,
                       "A window could not be taken out of the window set ({Error})",
                       ErrorCodeName(taken.Error()));
        }
    }

    // 쓰던 자식 창이 빠졌으면 연 창이 이어받는다.
    if (auto* next = windows_.Find(opener);
        next != nullptr && wasActive && !IsInputBlocked(**next)) {
        RevealWindow(**next);
    }

    if (child != 0) {
        const Delegate<void()> closed = FinishChildRemoval(child);
        closed.ExecuteIfBound();
    }
}

void UiWindowSet::NotifyFrame(UiWindow& window, bool visible) noexcept {
    for (usize index = 0; index < listeners_.Size(); ++index) {
        listeners_[index]->OnWindowFrame(window, visible);
    }
}

void UiWindowSet::NotifyArranged(UiWindow& window, UiDrawBuffer& buffer) noexcept {
    for (usize index = 0; index < listeners_.Size(); ++index) {
        listeners_[index]->OnWindowArranged(window, buffer);
    }
}

Result<bool> UiWindowSet::Update(UiWindow& host, UiDrawBuffer& buffer) noexcept {
    host.updating_ = true;
    ROCKS_ON_SCOPE_EXIT {
        host.updating_ = false;
    };
    // 게임 스레드가 프레임 가운데에서 멈춰 있다(HoldFrames). 모달이 막은 창도 같다: 모달을 앞으로
    // 가져오는 일과 닫기 요청은 정지 뒤의 갱신이 처리한다.
    if (holding_) {
        RouteHeldInput(host);
        return host.liveResizeError_ != ErrorCode::None
                   ? Result<bool>::Failure(host.liveResizeError_)
                   : Render(host, true, buffer);
    }

    // 모달 프레임 동안 쥐어 둔 창 상태 이벤트가 먼저다(33.17절 — 그 뒤에 온 입력보다 앞선다). 정지
    // 중에 미룬 이벤트도 여기에 있다.
    for (const input::InputEvent& held : host.held_) {
        (void)host.queue_.Push(held);
    }

    host.held_.Clear();
    // OS 메시지는 Step 앞 PumpMessages가 창마다 나눴다. 이 창의 몫만 가져온다(19.2절).
    host.window_->TakeEvents(host.queue_);
    // 모달이 열린 동안 다른 창은 사용자 입력을 받지 않는다(41.3절 — UE
    // ShouldProcessUserInputMessages).
    Span<const input::InputEvent> events = host.queue_.Events();
    const bool active = host.window_->IsActive();
    if (IsInputBlocked(host)) {
        // 막힌 창이 활성이 되면(Alt+Tab·작업 표시줄) 모달을 앞으로 가져온다(UE
        // ProcessWindowActivatedEvent). 닫기 요청은 지운다(Rocks — UE는 막힌 창의 WM_CLOSE를
        // OnWindowClose로 보낸다; 모달 동안 주 창이 닫히지 않게 한다).
        if ((active && !host.wasActive_) || host.window_->IsCloseRequested()) {
            host.window_->ClearCloseRequest();
            BringModalToFront();
        }

        events = FilterBlockedInput(events);
    } else if (!host.heldPresses_.IsEmpty()) {
        events = FilterHeldReleases(host, events);
    }

    host.wasActive_ = active;

    auto sized = host.consumed_.TryResize(events.Size());
    if (!sized) {
        return Result<bool>::Failure(sized.Error());
    }

    const bool hadInput = !events.IsEmpty();
    // 프레임 시각을 입력 처리 전에 정한다(Docs/Design/UiToolkit 20.3절).
    host.app_.BeginFrame();
    host.stats_.Begin();
    // 판독기가 부탁한 동작은 사용자 입력과 같은 자리에서, 먼저 온 것으로 처리한다(53.14.5절).
    if (host.accessibility_) {
        host.accessibility_->SetEnabled(!accessibilityEnabled_.IsBound() ||
                                        accessibilityEnabled_.Execute());
        host.accessibility_->RunRequests(IsInputBlocked(host));
    }

    auto routed =
        host.adapter_.RouteBatch(events, host.consumed_.View(), host.queue_.DroppedCount());
    host.queue_.Clear();
    // 커서가 가만히 있어도 지난 프레임에 UI가 바뀌었으면 합성 이동으로 hover를 고친다(입력 뒤·배치
    // 전 — Docs/Design/UiToolkit 20.14절).
    auto synthesized = host.app_.SynthesizePointerMoves();
    if (!synthesized) {
        Log::Error(LogUiWindowHost, "Synthesized pointer move failed: {Error}",
                   ErrorCodeName(synthesized.Error()));
    }

    const bool moved = hadInput || (synthesized && synthesized.Value());
    // 커서 모양은 입력 처리 직후 정한다(무거운 프레임 처리 동안 OS가 이전 위치의 모양을 쓰지 않게 —
    // 19.5절). 배치로 커서 아래 Element가 바뀌면 Render가 한 번 더 정한다.
    if (moved) {
        host.window_->SetMouseCursor(host.adapter_.MouseCursor());
    }

    host.stats_.Mark(FrameStage::Input);
    // 입력 처리 오류는 UI 버그다. 앱을 닫지 않고 남겨 원인을 찾게 한다(넘친 큐는 정상 상황).
    if (!routed && routed.Error() != ErrorCode::CapacityExceeded) {
        Log::Error(LogUiWindowHost, "Input routing failed: {Error}", ErrorCodeName(routed.Error()));
    }

    if (host.liveResizeError_ != ErrorCode::None) {
        return Result<bool>::Failure(host.liveResizeError_);
    }

    return Render(host, moved || !routed, buffer);
}

Result<void> UiWindowSet::UploadPaintResources() noexcept {
    auto uploaded = icons_.Upload();
    if (uploaded && font_ != nullptr) {
        uploaded = font_->Upload();
    }

    return uploaded;
}

void UiWindowSet::SetMaterialClock(ClockFunction&& clock) noexcept {
    materialClock_ = Move(clock);
    materialOrigin_ = ReadMaterialClock();
    lastMaterialTime_ = -1;
}

double UiWindowSet::ReadMaterialClock() const noexcept {
    return materialClock_.IsBound()
               ? materialClock_.Execute()
               : static_cast<double>(platform::MonotonicNanoseconds()) * SecondsPerNanosecond;
}

Result<void> UiWindowSet::DrawFrame(UiDrawBuffer& buffer) noexcept {
    if (buffer.Targets().IsEmpty()) {
        return Result<void>::Success();
    }

    // 머티리얼 시간은 프레임당 하나다 — 창들이 버퍼 하나를 함께 그린다(41.15절 개정 22 1항).
    // time은 게임 시간 멈춤·배율이 생기면 realTime과 나뉜다(UE CreateDilated). delta는 UI 프레임
    // 간격과 같은 상한으로 자른다(그리지 않은 유휴 구간 뒤 한꺼번에 뛰지 않게 — UE FApp DeltaTime).
    const double now = ReadMaterialClock() - materialOrigin_;
    double delta = lastMaterialTime_ < 0 ? 0.0 : now - lastMaterialTime_;
    if (delta > MaxFrameDeltaSeconds) {
        delta = MaxFrameDeltaSeconds;
    }

    lastMaterialTime_ = now;
    buffer.SetMaterialTime(
        {static_cast<float>(now), static_cast<float>(now), static_cast<float>(delta)});

    // 그리기 목록이 받은 SVG 자리의 페이지와 글리프를 그리기 전에 올린다(17.2절). 이 올리기는 UI
    // 밖 내용 변경이 아니다(41.18절 2 개정 36 — 올리기 전 값을 본 창은 올린 뒤 값으로 넘긴다).
    const uint64 beforeUpload = renderer_.TextureContentRevision();
    auto drawn = UploadPaintResources();
    AdvanceTextureContentSeen(beforeUpload);
    if (drawn) {
        drawn = renderer_.DrawWindows(buffer);
    }

    // 창과 끼운 화면은 이미 그렸다고 적었다. 버린 것을 알려 다음 차례에 다시 그리게 한다.
    if (!drawn) {
        renderer_.NoteDroppedTargets(buffer.Targets().Size());
    }

    buffer.Clear();
    // 한도를 넘었으면 atlas를 비운다. revision이 올라 다음 그리기가 목록을 다시 만든다.
    (void)icons_.AdvanceFrame();
    return drawn;
}

Result<void> UiWindowSet::SyncTitle(UiWindow& host) noexcept {
    const SharedPtr<Element>& root = host.app_.GetRoot();
    const UiHostServices* services = root ? root->FindUiHostServices() : nullptr;
    if (!host.title_.IsValid() || host.titleUnsupported_ || services == nullptr ||
        services->TextRevision() == host.titleRevision_) {
        return Result<void>::Success();
    }

    // 해석 실패는 ResolveDisplayText가 Error 로그를 남기고 원문 패턴을 담는다(메모리 부족만 오류).
    String shown(allocator_);
    if (auto resolved = root->ResolveDisplayText(host.title_, shown);
        !resolved && resolved.Error() == ErrorCode::OutOfMemory) {
        return resolved;
    }

    // 같은 글자면 넘기지 않는다(번역하지 않는 제목·같은 번역). OS 실패는 다음 언어 전환에 다시
    // 시도한다(같은 revision으로는 다시 넘기지 않는다).
    host.titleRevision_ = services->TextRevision();
    if (shown.View() == host.shownTitle_.View()) {
        return Result<void>::Success();
    }

    if (auto set = host.window_->SetTitle(shown.View()); !set) {
        if (set.Error() == ErrorCode::Unsupported) {
            // OS 제목이 없는 플랫폼(Android·iOS)이다. 한 번 알리고 다시 넘기지 않는다.
            host.titleUnsupported_ = true;
            Log::Info(LogUiWindowHost,
                      "This platform shows no OS window title; the window title is not passed on");
        } else {
            Log::Error(LogUiWindowHost, "The window title could not be set: {Error}",
                       ErrorCodeName(set.Error()));
        }

        return Result<void>::Success();
    }

    host.shownTitle_ = Move(shown);
    return Result<void>::Success();
}

Result<bool> UiWindowSet::Render(UiWindow& host, bool refreshCursor,
                                 UiDrawBuffer& buffer) noexcept {
    // 배치 전에 글꼴 언어를 공급자 언어로 맞춘다(입력 콜백이 언어를 바꿨어도 이 창의 배치가 새
    // 글꼴로 다시 셰이핑한다 — Docs/Design/Localization 9.3절 LZ3f1). 래스터 정책(거리장)도 같은
    // 자리에서 맞춘다(49.2절 UO1b1).
    SyncFontCulture();
    SyncFontRasterPolicy();
    SyncHangulWrapping();
    // 묶음까지 갱신하지 못한 프레임(최소화·실패)은 한 일이 없는 것으로 낸다(53.10.4절 7항).
    bool published = false;
    ROCKS_ON_SCOPE_EXIT {
        if (!published) {
            host.statistics_.PublishIdle();
        }
    };
    uint32 width = 0, height = 0;
    // 값만 바뀐 머티리얼 갱신도 그린다(batch가 같아도 — Docs/Design/UiToolkit 41.12절 5항). 어느
    // 창이 그 머티리얼을 쓰는지는 렌더 lane만 알아 모든 창을 다시 그린다.
    bool repaint = host.window_->ConsumeRepaint();
    repaint = renderer_.HasPendingMaterialUpdates() || repaint;
    // 이 창이 그린 뒤 거리장 글리프가 자리표시에서 바뀌었다(어느 창이 그 글리프를 쓰는지 몰라 모두
    // 다시 그린다 — 49.2절 UO1b4).
    repaint = host.fontSerialPainted_ != fontCommitSerial_ || repaint;
    if (host.window_->ConsumeResize(width, height) && width && height) {
        auto resized = renderer_.ResizeWindowSurface(host.surface_, width, height);
        if (!resized) {
            return Result<bool>::Failure(resized.Error());
        }

        repaint = true;
    }

    if (host.window_->IsMinimized() || !host.window_->Width() || !host.window_->Height() ||
        host.window_->IsCloseRequested()) {
        // 배치를 건너뛰어도 제목은 맞춘다(최소화한 창의 작업 표시줄 제목 — Docs/Design/
        // Localization 9.2b절 LZ2b5). 호스트 문맥은 배치(PrepareLayout)가 맞추므로 여기서 맞춘다.
        host.app_.SyncTextContext();
        if (auto titled = SyncTitle(host); !titled) {
            return Result<bool>::Failure(titled.Error());
        }

        NotifyFrame(host, false);
        return Result<bool>::Success(false);
    }

    // DPI 배율은 창 루트 변환으로 준다(UE 창 루트 변환 AppScale × DPI — Docs/Design/UiToolkit
    // 19.2절). UI 창 좌표 = client 물리 픽셀이므로 입력·영역 지도·작업 영역은 변환하지 않는다. 크기
    // 조절 중 그리기에서도 매번 읽는다(모니터를 옮기는 중 WM_DPICHANGED가 배율을 먼저 바꾼다).
    const float scale = host.window_->DpiScale();
    const Vec2 viewport(static_cast<float>(host.window_->Width()) / scale,
                        static_cast<float>(host.window_->Height()) / scale);
    // 최대화하면 테두리·여백을 빼고 최대화 버튼을 복원 모양으로 바꾼다.
    if (host.chrome_) {
        host.chrome_->SetMaximized(host.window_->IsMaximized());
        host.chrome_->SetFullscreen(host.window_->GetWindowMode() !=
                                    platform::WindowMode::Windowed);
        host.chrome_->SetActive(host.window_->IsActive());
    }

    auto arranged =
        host.app_.PrepareLayout(Geometry::Root(viewport, {.m00 = scale, .m11 = scale}), scale);
    if (!arranged) {
        return Result<bool>::Failure(arranged.Error());
    }

    // 배치가 맞춘 호스트 문맥으로 제목을 맞춘다.
    if (auto titled = SyncTitle(host); !titled) {
        return Result<bool>::Failure(titled.Error());
    }

    host.stats_.Mark(FrameStage::Layout);
    // 이 창에 끼운 다른 화면의 pass가 창의 것보다 앞에 쌓인다(33.12절).
    NotifyArranged(host, buffer);

    // 보관 표면은 자식 기록이 바뀌어야 다시 그리므로, 기록이 그대로인 변화는 여기서 알린다
    // (Docs/Design/UiToolkit 53.10.3절 8항): 거리장으로 바뀐 글리프, UI 밖에서 다시 그려진 텍스처,
    // 값이 바뀐 머티리얼.
    if (host.fontSerialPainted_ != fontCommitSerial_) {
        host.surfaces_.InvalidateCaptures();
    }

    // 같은 버퍼에 다른 화면(창 안 게임 화면 등)의 pass가 먼저 있을 수 있어 이 창이 쌓은 것만
    // 버린다(53.10.8절 3항).
    const usize pendingBefore = buffer.PendingPassCount();
    if (host.surfaces_.CaptureChangedContent(renderer_.HasPendingMaterialUpdates())) {
        // 버려진 것이 창 대상일 수도 있다. 이 창을 다시 낼 때까지 내지 않은 창으로 친다.
        host.presented_ = false;
    }

    auto prepared = host.surfaces_.Record(host.content_, host.frameNumber_++, host.window_->Width(),
                                          host.window_->Height(), buffer);
    if (!prepared) {
        buffer.DiscardPending(pendingBefore);
        return Result<bool>::Failure(prepared.Error());
    }

    // 쌓인 표면 pass가 있으면(바깥 보관 표면 안쪽만 바뀐 경우 포함) 창과 함께 제출한다. 버리면 표면
    // 기록기는 그렸다고 알지만 타깃은 비어 있게 된다. 아래에서 버리면 InvalidateCaptures로 알린다.
    repaint |= prepared.Value() || buffer.PendingPassCount() > 0;
    host.stats_.Mark(FrameStage::Record);
    auto cache = host.app_.UpdateArrangedPaintCache();
    if (!cache) {
        buffer.DiscardPending(pendingBefore);
        host.surfaces_.InvalidateCaptures();
        return Result<bool>::Failure(cache.Error());
    }

    host.stats_.Mark(FrameStage::PaintCache);

    // 이번 배치의 영역 지도를 창에 게시한다(바뀐 때만 — Docs/Design/UiToolkit 19.2절). OS 영역
    // 질의는 UI 트리 대신 이 지도를 읽는다.
    input::WindowRegionMap regions;
    WindowRegionMapStats regionStats;
    host.app_.BuildWindowRegionMap(regions, &regionStats);
    // 모달이 막은 창은 모든 점을 Client로 답하게 한다(41.7절 9항 — 제목 끌기 막기).
    regions.inputBlocked = host.modalBlocked_;
    if (!regions.SameAs(host.regions_)) {
        host.window_->PublishRegionMap(regions);
        host.regions_ = regions;
    }

    host.stats_.Mark(FrameStage::Regions);
    host.stats_.NoteCandidates(regionStats.candidates);
    // 확장 지점(독의 끌기 미리보기 등 — 33.5절)이다.
    NotifyFrame(host, true);

    const bool changed = !host.presented_ || cache.Value()->Revision() != host.batchRevision_;
    if (refreshCursor || changed) {
        host.window_->SetMouseCursor(host.adapter_.MouseCursor());
    }

    if (changed) {
        auto batched = host.batch_.Update(*cache.Value());
        if (!batched) {
            buffer.DiscardPending(pendingBefore);
            host.surfaces_.InvalidateCaptures();
            return Result<bool>::Failure(batched.Error());
        }

        host.batchRevision_ = cache.Value()->Revision();
        repaint = true;
    }

    // UI 밖에서 내용이 바뀐 텍스처(장면 viewport 렌더 타깃 등)를 그리면 목록이 같아도 다시
    // 제출한다(Docs/Design/UiToolkit 41.18절).
    const uint64 textureContent = renderer_.TextureContentRevision();
    repaint = DrawsChangedTexture(host) || repaint;
    // 창 전체 색을 바꾸는 설정(색각 보정)이 바뀌면 목록이 같아도 다시 제출한다.
    const uint64 outputRevision = renderer_.OutputRevision();
    repaint = repaint || outputRevision != host.outputRevisionSeen_;
    host.statistics_.PublishFrame(host.app_, &host.surfaces_, host.batch_);
    published = true;
    // 배치가 끝난 트리를 판독기에 낸다(도구가 없으면 아무 일도 하지 않는다 — 53.14.5절).
    if (host.accessibility_) {
        host.accessibility_->Publish(IsInputBlocked(host));
    }

    host.stats_.Mark(FrameStage::Batch);
    host.stats_.EndFrame(host.statsIndex_);
    if (frameSamples_) {
        for (usize stage = 0; stage < FrameStageCount; ++stage) {
            pendingSample_.stages[stage] += host.stats_.LastFrame(static_cast<FrameStage>(stage));
        }
    }

    if (!repaint) {
        return Result<bool>::Success(false);
    }

    // 다시 그리는 창만 센다(FrameSampleRow::drawnWindows — 바뀐 것이 없어 건너뛴 창은 빼고).
    if (frameSamples_) {
        ++pendingSample_.drawnWindows;
    }

    // 창 바탕은 테마 Background다(내용이 덮지 않는 틈에 보인다). 대상은 버퍼에 쌓고 제출은 Step 끝
    // DrawFrame이 모든 창을 한 번에 한다(Docs/Design/UiToolkit 18.3절).
    const LinearColor background = host.app_.Theme().Get(ThemeSlot::Background);
    auto added = buffer.AddWindow(host.surface_, host.window_->Width(), host.window_->Height(),
                                  background, host.batch_);
    if (!added) {
        buffer.DiscardPending(pendingBefore);
        host.surfaces_.InvalidateCaptures();
        return Result<bool>::Failure(added.Error());
    }

    host.presented_ = true;
    host.presentedWidth_ = host.window_->Width();
    host.presentedHeight_ = host.window_->Height();
    host.presentedIconsRevision_ = icons_.Revision();
    host.presentedFontRevision_ = font_ != nullptr ? font_->ResourceRevision() : 0;
    host.fontSerialPainted_ = fontCommitSerial_;
    host.textureContentSeen_ = textureContent;
    host.outputRevisionSeen_ = outputRevision;
    return Result<bool>::Success(true);
}

void UiWindowSet::AdvanceTextureContentSeen(uint64 beforeUpload) noexcept {
    const uint64 now = renderer_.TextureContentRevision();
    if (now == beforeUpload) {
        return;
    }

    for (usize i = 0; i < windows_.SlotCount(); ++i) {
        const SlotHandle handle = windows_.HandleAt(i);
        if (handle.IsNull()) {
            continue;
        }

        if (windows_[handle]->textureContentSeen_ >= beforeUpload) {
            windows_[handle]->textureContentSeen_ = now;
        }

        windows_[handle]->surfaces_.AdvanceTextureContentSeen(beforeUpload);
    }

    for (usize index = 0; index < listeners_.Size(); ++index) {
        listeners_[index]->OnTexturesUploaded(beforeUpload);
    }
}

bool UiWindowSet::DrawsChangedTexture(UiWindow& host) noexcept {
    const uint64 now = renderer_.TextureContentRevision();
    if (now == host.textureContentSeen_) {
        return false;
    }

    // 값이 바뀐 머티리얼은 Step이 창과 상관없이 다시 그린다.
    if (DrawsChangedContent(renderer_, host.batch_, host.textureContentSeen_, false)) {
        return true;
    }

    // 이 창은 바뀐 텍스처를 그리지 않는다 — 다음 판정은 지금 값부터 본다.
    host.textureContentSeen_ = now;
    return false;
}

void UiWindowSet::RenderNow(UiWindow& window) noexcept {
    if (window.liveResizeError_ != ErrorCode::None) {
        return;
    }

    // 이 안에서 진행 보고가 모달 프레임을 부르면 아무 일도 하지 않는다(33.17절 — OS 모달 루프 안).
    const bool outerImmediate = immediateRendering_;
    immediateRendering_ = true;
    ROCKS_ON_SCOPE_EXIT {
        immediateRendering_ = outerImmediate;
    };
    // modal 루프 동안에도 비동기 작업 완료를 반영한다(33.13절 — 원격 이미지가 멈추지 않게).
    if (backgroundUpdate_.IsBound()) {
        backgroundPending_ = backgroundUpdate_.Execute();
    }

    // 루프의 공용 버퍼는 이 콜백 바깥(PumpMessages를 부른 Step)이 쓰는 중이라 지역 버퍼로 그 창만
    // 그린다. 그 프레임의 present까지 기다린다(OS 크기 변경·드래그 루프가 다음 메시지로 가기 전 —
    // Docs/Design/UiToolkit 18.5절).
    UiDrawBuffer buffer(allocator_);
    // modal 루프 동안에도 프레임 시각이 흐른다(Docs/Design/UiToolkit 20.3절).
    window.app_.BeginFrame();
    auto rendered = Render(window, false, buffer);
    Result<void> drawn = Result<void>::Success();
    if (rendered) {
        // 크기를 끄는 중에도 장면이 새 배치 크기로 나오게 제출 앞에서 부른다(33.22절).
        preDrawUpdate_.ExecuteIfBound();
        drawn = DrawFrame(buffer);
    }

    if (rendered && rendered.Value() && drawn) {
        drawn = renderer_.Flush();
    }

    if (!rendered) {
        window.liveResizeError_ = rendered.Error();
    } else if (!drawn) {
        window.liveResizeError_ = drawn.Error();
    }
}

void UiWindowSet::SetBackgroundUpdate(Delegate<bool()>&& update) noexcept {
    backgroundUpdate_ = Move(update);
}

void UiWindowSet::SetFrameUpdate(Delegate<void()>&& update) noexcept {
    frameUpdate_ = Move(update);
}

void UiWindowSet::SetPreDrawUpdate(Delegate<void()>&& update) noexcept {
    preDrawUpdate_ = Move(update);
}

void UiWindowSet::SetModalFrameUpdate(Delegate<void()>&& update) noexcept {
    modalFrameUpdate_ = Move(update);
}

void UiWindowSet::SetOsFileDragEnabled(bool enabled) noexcept {
    osFileDragEnabled_ = enabled;
}

Result<void> UiWindowSet::AttachOsFileDrag(UiWindow& window) noexcept {
    if (!osFileDragEnabled_) {
        return Result<void>::Success();
    }

    auto operation = SharedPtr<OsFileDragOperation>::TryMake(allocator_, allocator_);
    if (!operation) {
        return Result<void>::Failure(operation.Error());
    }

    window.osFileDrag_ = operation.Value();
    auto dropped =
        window.window_->SetOsFileDropHandler(platform::Window::OsFileDropHandler::CreateLambda(
            [this, target = &window](IntVec2 position, Span<const String> paths) noexcept {
                (void)HandleOsFileDrag(*target, platform::OsFileDragPhase::Drop, position, paths);
            }));
    // 지원하지 않는 플랫폼은 기능이 꺼질 뿐이다(그 밖의 오류는 창을 더하지 못한다).
    if (!dropped && dropped.Error() != ErrorCode::Unsupported) {
        return dropped;
    }

    auto tracked =
        window.window_->SetOsFileDragHandler(platform::Window::OsFileDragHandler::CreateLambda(
            [this, target = &window](platform::OsFileDragPhase phase, IntVec2 position,
                                     Span<const String> paths) noexcept {
                return HandleOsFileDrag(*target, phase, position, paths);
            }));
    if (!tracked && tracked.Error() != ErrorCode::Unsupported) {
        // drop은 되고 끄는 동안의 후보 표시만 없다 — 원인을 남긴다.
        Log::Warning(LogUiWindowHost, "Live file drag feedback is unavailable: {Error}",
                     ErrorCodeName(tracked.Error()));
    }

    return Result<void>::Success();
}

namespace {

// 루트의 그리기 revision이다(하위 그리기 무효화와 배치 계획 — 둘 다 늘기만 하므로 합이 같으면
// 그대로다).
uint64 RootVisualRevision(const Application& app) noexcept {
    const SharedPtr<Element>& root = app.GetRoot();
    return root ? root->SubtreePaintRevision() + root->PaintPlanRevision() : 0;
}

} // namespace

bool UiWindowSet::HandleOsFileDrag(UiWindow& window, platform::OsFileDragPhase phase,
                                   IntVec2 position, Span<const String> paths) noexcept {
    // 시스템 모달 task 동안은 받지 않는다(STD59 — 대화상자 루프 안 재진입).
    if (systemModal_) {
        return false;
    }

    // 정지 동안도 받지 않는다(놓기는 임포트를 시작하고 바로 그리기는 World를 갱신한다). 끌기가
    // 끝났으면 세션만 끝낸다(대상 요소에는 끌기가 나갔다고 알린다).
    if (holding_) {
        if (phase == platform::OsFileDragPhase::Leave || phase == platform::OsFileDragPhase::Drop) {
            window.osFileDragSession_ = false;
            window.app_.LeaveExternalDrag();
            if (auto cleared = window.osFileDrag_->SetPaths({}); !cleared) {
                Log::Warning(LogUiWindowHost,
                             "The dragged file paths could not be cleared: {Error}",
                             ErrorCodeName(cleared.Error()));
            }
        }

        return false;
    }

    const Vec2 point{static_cast<float>(position.x), static_cast<float>(position.y)};
    Application& app = window.app_;
    const bool sessionBefore = app.IsExternalDragging();
    // 요소 콜백 안의 Remove는 removePending_으로 미룬다 — 바로 그리기(그 안의 드롭 표시·경로 재판정
    // 콜백)가 끝날 때까지 이 창이 쓰인다.
    window.osFileDragDispatching_ = true;
    bool accepted = false;
    switch (phase) {
    case platform::OsFileDragPhase::Enter: {
        window.osFileDragSession_ = true;
        // 플랫폼이 Enter부터 경로를 주면 둔다(UE FExternalDragOperation — 받는 요소가 형식으로 고를
        // 수 있다). 주지 않으면 드롭 때 온다.
        if (auto stored = window.osFileDrag_->SetPaths(paths); !stored) {
            Log::Warning(LogUiWindowHost, "The dragged file paths could not be stored: {Error}",
                         ErrorCodeName(stored.Error()));
        }

        if (auto began = app.BeginExternalDrag(window.osFileDrag_, point); began) {
            accepted = began.Value();
        } else {
            Log::Warning(LogUiWindowHost, "An OS file drag could not start: {Error}",
                         ErrorCodeName(began.Error()));
        }

        break;
    }
    case platform::OsFileDragPhase::Over:
        accepted = app.UpdateExternalDrag(point);
        break;
    case platform::OsFileDragPhase::Leave:
        window.osFileDragSession_ = false;
        app.LeaveExternalDrag();
        break;
    case platform::OsFileDragPhase::Drop: {
        const bool hadSession = window.osFileDragSession_;
        window.osFileDragSession_ = false;
        if (!app.IsExternalDragging()) {
            if (hadSession) {
                // 끄는 동안 앱 세션이 취소됐다(입력 끊김 — 36.10절) — 놓기를 받지 않는다.
                Log::Info(LogUiWindowHost, "An OS file drop arrived after its drag was cancelled; "
                                           "it is rejected");
                break;
            }

            // 실시간 피드백 없이 드롭만 오는 경로(WM_DROPFILES)는 여기서 세션을 연다(36.5절).
            if (auto began = app.BeginExternalDrag(window.osFileDrag_, point); !began) {
                Log::Warning(LogUiWindowHost, "An OS file drop could not start a drag: {Error}",
                             ErrorCodeName(began.Error()));
                break;
            }
        }

        if (auto stored = window.osFileDrag_->SetPaths(paths); stored) {
            accepted = app.DropExternalDrag(point);
        } else {
            Log::Warning(LogUiWindowHost, "The dropped file paths could not be stored: {Error}",
                         ErrorCodeName(stored.Error()));
            app.LeaveExternalDrag();
        }

        break;
    }
    }

    // 끝 신호 뒤에는 경로를 쥐지 않는다(OnDrop 안에서만 유효 — OsFileDragOperation).
    if (!window.osFileDragSession_) {
        if (auto cleared = window.osFileDrag_->SetPaths({}); !cleared) {
            Log::Warning(LogUiWindowHost, "The dragged file paths could not be cleared: {Error}",
                         ErrorCodeName(cleared.Error()));
        }
    }

    // 끄는 중에는 Step이 돌지 않는다 — 세션이 시작·끝났거나 받아들임이 바뀌었거나 마지막으로 그린
    // 뒤 그리기 revision이 바뀌었을 때만 그 창을 바로 그린다(36.4절 — 같은 표시면 GPU 제출을
    // 반복하지 않는다). 그리는 동안의 콜백(드롭 표시·경로 재판정)이 다시 무효화하면 한 번 더
    // 그린다.
    const bool over = accepted && phase != platform::OsFileDragPhase::Drop;
    if (sessionBefore != app.IsExternalDragging() || window.osFileDragOver_ != over ||
        RootVisualRevision(app) != window.osFileDragRendered_) {
        window.osFileDragOver_ = over;
        for (uint32 pass = 0; pass < OsFileDragRenderPasses; ++pass) {
            const uint64 before = RootVisualRevision(app);
            RenderNow(window);
            if (RootVisualRevision(app) == before) {
                break;
            }
        }

        window.osFileDragRendered_ = RootVisualRevision(app);
    }

    window.osFileDragDispatching_ = false;
    return accepted;
}

uint32 UiWindowSet::IdleWaitMilliseconds() const noexcept {
    double wait = NoTimerDeadline;
    for (const auto& window : windows_) {
        wait = math::Min(wait, window->app_.SecondsUntilNextTimer());
    }

    // 마감이 없으면 상한까지만 기다린다(창 밖 상태 변화를 늦게나마 본다). 올림해서 마감 전에 깨지
    // 않게 한다.
    const double milliseconds = math::Ceil(wait * MillisecondsPerSecond);
    // task 안에서 맡긴 시스템 모달 task는 기다리지 않고 다음 Step에 돈다.
    if (!systemModalTasks_.IsEmpty()) {
        return 0;
    }

    // 고른 문구는 다음 Step이 넘긴다.
    if (pendingTextPick_) {
        return 0;
    }

    // 반영한 거리장 글리프를 아직 그리지 않은 창이 있으면 기다리지 않는다(Step 끝·모달 프레임·
    // Step 안 모달 루프에서 반영한 경우 — 49.2절 UO1b4). 그리기를 건너뛰는 창(Render의 최소화·
    // 크기 0·닫기 요청)은 보지 않는다(복원하면 그린다).
    for (const auto& window : windows_) {
        if (window->fontSerialPainted_ != fontCommitSerial_ && IsDrawn(*window->window_)) {
            return 0;
        }
    }

    // 남은 프레임 동작·배치 전 동작(매 프레임 결합·다음 배치로 넘긴 지연 결합)이 있으면 약 한
    // 프레임까지만 기다린다 — 입력 없는 창에서도 매 프레임 돈다(53.5.4절 9항).
    bool hostActions = false;
    for (const auto& window : windows_) {
        hostActions = hostActions || window->app_.HasPendingHostActions();
    }

    // 배치하는 중에 다시 생긴 측정 요청은 다음 프레임이 처리한다(33.29절). 배치마다 다시 요청하는
    // 요소가 있어도 CPU를 다 쓰지 않게 0으로 두지 않는다. 그리지 않는 창은 배치하지 않으므로 보지
    // 않는다.
    bool layoutPending = false;
    for (const auto& window : windows_) {
        layoutPending =
            layoutPending || (window->app_.HasPendingLayout() && IsDrawn(*window->window_));
    }

    // 간격 때문에 미룬 접근성 발행이 있으면 그 간격 안에 깬다(53.14.5절). 그리지 않는 창은 발행도
    // 하지 않으므로 보지 않는다.
    uint32 idleCap = MaxIdleWaitMilliseconds;
    for (const auto& window : windows_) {
        if (window->accessibility_ && window->accessibility_->IsPublishPending() &&
            IsDrawn(*window->window_)) {
            idleCap = WindowAccessibility::PublishIntervalMilliseconds;
        }
    }

    const uint32 cap =
        backgroundPending_ || hostActions || layoutPending ? BackgroundUpdateMilliseconds : idleCap;
    return milliseconds >= cap ? cap : static_cast<uint32>(milliseconds);
}

Result<bool> UiWindowSet::Step() noexcept {
    if (primary_.IsNull()) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    // 비동기 작업의 완료를 이번 바퀴에 반영한다(33.13절 — 남은 작업이 있으면 Run이 짧게 기다린다).
    backgroundPending_ = backgroundUpdate_.IsBound() && backgroundUpdate_.Execute();
    // 거리장 생성 Task를 거두고 반영한다(49.2절 UO1b4 — 반영했으면 이번 Step에서 모든 창을 그린다).
    PumpFontDistanceFields();
    // 창 집합을 바꿔도 되는 자리다(33.16절 — 아직 창을 돌지 않는다).
    frameUpdating_ = true;
    frameUpdate_.ExecuteIfBound();
    frameUpdating_ = false;
    // 고른 문구의 화면은 앞 Step의 batch로 찍으므로 창을 다시 그리기 전에 넘긴다.
    DeliverTextPick();
    for (usize index = 0; index < listeners_.Size(); ++index) {
        listeners_[index]->OnStepBegin();
    }

    bool painted = false;
    // 앞 Step이 오류로 끝났으면 쌓인 대상이 남아 있다(지금은 없을 수 있는 창의 batch를 가리킨다).
    frame_.Clear();
    closed_.Clear();
    // 쌓은 목록이 없고 아직 어느 창도 배치하지 않은 자리다. 비움을 여기서만 한다.
    BeginFontFrame();
    // 이 스레드의 OS 메시지를 한 번에 처리해 창마다 나눈다(Docs/Design/UiToolkit 19.2절).
    platform::PumpMessages();
    // 미룬 Remove(모달 닫기·OS 파일 끌기 콜백)를 갱신 전에 먼저 치운다 — 닫힌 모달이 이번 차례의
    // 다른 창 입력을 막지 않는다.
    for (usize i = 0; i < windows_.SlotCount(); ++i) {
        const SlotHandle handle = windows_.HandleAt(i);
        if (!handle.IsNull() && windows_[handle]->removePending_) {
            RemoveAt(handle);
        }
    }

    // 입력 콜백이 새 창을 열 수 있다. 슬롯 배열의 반복자·원소 참조를 콜백 너머로 보관하지 않는다.
    const usize count = windows_.SlotCount();
    for (usize i = 0; i < count; ++i) {
        const SlotHandle handle = windows_.HandleAt(i);
        if (handle.IsNull()) {
            continue;
        }

        UiWindow& window = *windows_[handle];
        // OS 파일 끌기 콜백 안에서 미룬 Remove다(그리기 전에 뺀다 — 쌓인 batch가 없다).
        if (window.removePending_) {
            RemoveAt(handle);
            continue;
        }

        auto updated = Update(window, frame_);
        if (!updated) {
            return Result<bool>::Failure(updated.Error());
        }

        painted |= updated.Value();

        // 모달 창: 내용에 맞춘 크기를 첫 배치 뒤 정하고(다음 차례에 새 크기로 그린 뒤 보인다), 닫기
        // 요청은 요청 콜백으로 바꾼다(41.3절).
        if (const usize modal = FindModalIndex(handle); modal < modals_.Size()) {
            SettleModal(modal, window);
        }
    }

    // 이번 배치 크기로 장면 프레임을 UI 제출보다 먼저 lane에 낸다(33.22절 — 그린 창이 없어도).
    preDrawUpdate_.ExecuteIfBound();
    submitStats_.Begin();
    auto drawn = DrawFrame(frame_);
    submitStats_.Mark(FrameStage::Submit);
    // 렌더 lane slot 대기는 제출 시간에서 갈라 SlotWait으로 둔다(50.2절 — UI CPU에서 뺀다).
    submitStats_.Reassign(FrameStage::Submit, FrameStage::SlotWait,
                          renderer_.LastDrawWaitMilliseconds());
    submitStats_.EndFrame(0);
    if (frameSamples_) {
        pendingSample_.stages[static_cast<usize>(FrameStage::Submit)] +=
            submitStats_.LastFrame(FrameStage::Submit);
        pendingSample_.stages[static_cast<usize>(FrameStage::SlotWait)] +=
            submitStats_.LastFrame(FrameStage::SlotWait);
        if (!frameSamples_->IsFull()) {
            if (auto added = frameSamples_->Add(pendingSample_); !added) {
                Log::Error(LogUiWindowHost, "A frame sample could not be stored: {Error}",
                           ErrorCodeName(added.Error()));
            }
        }

        pendingSample_ = {};
    }

    if (!drawn) {
        return Result<bool>::Failure(drawn.Error());
    }

    // 이번 Step의 배치·기록이 만든 거리장 작업의 Task를 바로 띄운다(다음 Step까지 기다리면 Run이
    // 상한만큼 잔다 — 49.2절 UO1b4). 반영했으면 IdleWaitMilliseconds가 0을 돌려준다.
    PumpFontDistanceFields();

    // 닫기는 프레임을 낸 뒤에 다룬다(33.12절). OnWindowClosing이 창 내용과 브러시를 놓을 수 있는데,
    // 제출 전에 놓으면 이미 기록한 batch가 없어진 머티리얼과 텍스처를 가리킨다.
    for (usize i = 0; i < count; ++i) {
        const SlotHandle handle = windows_.HandleAt(i);
        if (handle.IsNull() || handle == primary_ || windows_[handle]->removePending_ ||
            FindModalIndex(handle) < modals_.Size()) {
            continue;
        }

        UiWindow& window = *windows_[handle];
        const bool requested = window.window_->IsCloseRequested();
        // 이번 차례에 열린 모달이 막은 창이다. Update와 같이 요청을 지운다.
        if (requested && IsInputBlocked(window)) {
            window.window_->ClearCloseRequest();
            continue;
        }

        if (requested && !PrepareChildClose(handle)) {
            painted = true;
            continue;
        }

        bool closing = requested;
        for (usize index = 0; !closing && index < listeners_.Size(); ++index) {
            closing = listeners_[index]->ShouldCloseWindow(window);
        }

        if (!closing) {
            continue;
        }

        Result<void> allowed = Result<void>::Success();
        for (usize index = 0; allowed && index < listeners_.Size(); ++index) {
            allowed = listeners_[index]->OnWindowClosing(window, requested);
        }

        if (!allowed) {
            window.window_->ClearCloseRequest();
            // listener가 이 자리에서 물음 모달을 열었을 수 있다. 그 창은 숨긴 채 크기를 맞추는
            // 중이고 이번 차례의 자리 수(count) 밖일 수 있으므로 Run이 기다리지 않고 바로 다시 돌게
            // 한다.
            painted = true;
            continue;
        }

        // 다른 창의 listener 호출이 아직 이 창을 볼 수 있으므로 모두 물은 뒤에 뺀다.
        if (auto marked = closed_.TryPushBack(handle); !marked) {
            return Result<bool>::Failure(marked.Error());
        }
    }

    for (const SlotHandle handle : closed_) {
        RemoveAt(handle);
    }

    // OS 모달 대화상자는 이번 프레임을 낸 뒤 연다(STD59).
    RunSystemModalTasks();
    return Result<bool>::Success(painted);
}

Result<void> UiWindowSet::CaptureWindow(UiWindow& window, Array<uint8>& rgba, uint32& width,
                                        uint32& height) noexcept {
    const uint32 targetWidth = window.window_->Width();
    const uint32 targetHeight = window.window_->Height();
    // batch가 지금 창 크기·아이콘 atlas·글리프 텍스처와 맞아야 한다(크기 조절이 아직 반영되지
    // 않았거나 atlas나 글리프 텍스처가 비워졌으면 그 batch는 틀린 그림을 그린다 — 호출자가 Step을
    // 한 번 더 돈다).
    if (!window.presented_ || targetWidth == 0 || targetHeight == 0 ||
        window.presentedWidth_ != targetWidth || window.presentedHeight_ != targetHeight ||
        window.presentedIconsRevision_ != icons_.Revision() ||
        window.presentedFontRevision_ != (font_ != nullptr ? font_->ResourceRevision() : 0)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto target = renderer_.CreateRenderTarget(targetWidth, targetHeight, UiTextureSampling::Image);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer_.ReleaseTexture(target.Value());
    };
    // 멈춘 프레임에서도 부르므로 Step의 공용 버퍼를 쓰지 않는다.
    UiDrawBuffer buffer(allocator_);
    const LinearColor background = window.app_.Theme().Get(ThemeSlot::Background);
    auto added =
        buffer.AddOffscreen(target.Value(), targetWidth, targetHeight, background, window.batch_);
    if (!added) {
        return added;
    }

    if (auto drawn = DrawFrame(buffer); !drawn) {
        return drawn;
    }

    auto capture = renderer_.RequestCapture(target.Value());
    if (!capture) {
        return Result<void>::Failure(capture.Error());
    }

    if (auto waited = renderer_.WaitCapture(capture.Value()); !waited) {
        return waited;
    }

    if (auto taken = renderer_.TakeCapture(capture.Value(), rgba); !taken) {
        return taken;
    }

    width = targetWidth;
    height = targetHeight;
    return Result<void>::Success();
}

Result<void> UiWindowSet::Run() noexcept {
    UiWindow* primary = Primary();
    if (primary == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    while (true) {
        // 주 창 닫기 요청은 guard가 막을 수 있다(33.15절 2 — 거짓이면 요청을 지우고 계속 돈다).
        if (primary->window_->IsCloseRequested()) {
            if (!closeGuard_.IsBound() || closeGuard_.Execute()) {
                break;
            }

            primary->window_->ClearCloseRequest();
        }

        auto stepped = Step();
        if (!stepped) {
            return Result<void>::Failure(stepped.Error());
        }

        if (!stepped.Value() && !primary->window_->IsCloseRequested()) {
            // 다음 타이머·툴팁 마감까지 기다린다(입력·깨움이 먼저 오면 바로 돈다). 다른 창 대기
            // 큐에 남은 이벤트가 있으면 바로 돌아온다.
            platform::WaitForMessages(IdleWaitMilliseconds());
        }
    }

    // listener가 창을 더할 수 있어 자리 index로 걷는다.
    for (usize slot = 0; slot < windows_.SlotCount(); ++slot) {
        const SlotHandle handle = windows_.HandleAt(slot);
        if (handle.IsNull() || handle == primary_) {
            continue;
        }

        for (usize index = 0; index < listeners_.Size(); ++index) {
            if (auto closing = listeners_[index]->OnWindowClosing(*windows_[handle], false);
                !closing) {
                return closing;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
