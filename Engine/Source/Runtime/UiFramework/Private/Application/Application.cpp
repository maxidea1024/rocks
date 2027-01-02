#include <UiFramework/Application/Application.h>
#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <Localization/CultureTag.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <UiCore/TimeUnits.h>
#include <UiFramework/Assets/UiAssetResolver.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiApplication{"UiFramework"};
// 호스트 묶음에 다는 Application 소유자 마커다(주소만 쓴다 — 22.7a절).
constexpr char ApplicationOwnerKind = 0;
// 초점 위임(Element::FocusDelegate)을 따라가는 최대 횟수다(상자 안 상자 같은 중첩 — 순환 방어).
constexpr uint32 MaxFocusDelegateDepth = 8;
// 누름 경로 길이 상한이다(요소 깊이 + 팝업을 연 요소 사슬 — 넘으면 순환으로 본다).
constexpr usize MaxPressPathLength = 4096;

bool IsModifierKey(input::Key key) noexcept {
    return key == input::Key::LeftShift || key == input::Key::RightShift ||
           key == input::Key::LeftControl || key == input::Key::RightControl ||
           key == input::Key::LeftAlt || key == input::Key::RightAlt ||
           key == input::Key::LeftSuper || key == input::Key::RightSuper;
}

} // namespace

Application::Application(Allocator& allocator) noexcept
    : dragCandidates_(allocator), dragCandidateIndex_(allocator), dragDetects_(allocator),
      drags_(allocator), allocator_(allocator), cache_(allocator), hitGrid_(allocator),
      attachments_(allocator), toolTips_(allocator), hover_(allocator), pointerMemory_(allocator),
      captures_(allocator), pointerButtons_(allocator), focus_(allocator), focusPaths_(allocator),
      windowFocus_(allocator), modifiers_(allocator), commandScopes_(allocator),
      pressObservers_(allocator), pendingPressObservers_(allocator), inputPreprocessors_(allocator),
      pendingInputPreprocessors_(allocator), windowCommands_(allocator),
      navigationConfigs_(allocator), appStyleName_(allocator), deferredFocus_(allocator),
      deferredCaptures_(allocator) {
    cache_.SetTheme(&theme_);
}

void Application::SetTheme(const ThemeColors& theme) noexcept {
    if (theme == theme_) {
        return;
    }

    theme_ = theme;
    ThemeChanged();
}

const ThemeColors& Application::Theme() const noexcept {
    return theme_;
}

Result<void> Application::SetForegroundColor(ColorRef color) noexcept {
    const bool rooted =
        color.source == ColorSource::Specified || color.source == ColorSource::Theme;
    if (!rooted || !color.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (foreground_ != color) {
        foreground_ = color;
        ThemeChanged();
    }

    return Result<void>::Success();
}

ColorRef Application::GetForegroundColor() const noexcept {
    return foreground_;
}

void Application::SetVectorImageResolver(VectorImageResolver* resolver) noexcept {
    if (vectorImages_ == resolver) {
        return;
    }

    vectorImages_ = resolver;
    vectorRevision_ = resolver ? resolver->Revision() : 0;
    cache_.SetVectorImageResolver(resolver);
    // 지역 캐시(CachePanel)는 테마 revision이 바뀌어야 다시 기록한다.
    ThemeChanged();
}

Result<void> Application::SetAssetResolver(UiAssetResolver* resolver) noexcept {
    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    UiAssetResolver* previous = host->AssetResolver();
    if (previous == resolver) {
        return Result<void>::Success();
    }

    // 붙은 Application 수를 센다 — 수가 남은 채 해석기가 부서지면 Fatal이다(41.16절 4항).
    if (previous) {
        --previous->attachedHosts_;
    }

    if (resolver) {
        ++resolver->attachedHosts_;
    }

    host->SetAssetResolver(resolver);
    return Result<void>::Success();
}

UiAssetResolver* Application::GetAssetResolver() const noexcept {
    return host_ ? host_->AssetResolver() : nullptr;
}

void Application::SyncVectorRevision() noexcept {
    if (!vectorImages_ || vectorImages_->Revision() == vectorRevision_) {
        return;
    }

    vectorRevision_ = vectorImages_->Revision();
    ThemeChanged();
}

void Application::ThemeChanged() noexcept {
    ++themeRevision_;
    cache_.SetTheme(&theme_, themeRevision_);
    if (host_) {
        host_->SetTheme(&theme_, themeRevision_);
    }
}

Application::~Application() noexcept {
    if (context_) {
        *context_ = nullptr;
        context_.Reset();
    }

    CloseAttachments();
    ResetInput();
    // 루트에서 묶음을 뗀 뒤(밖에서 루트를 붙잡아도 죽은 앱의 묶음을 쥐지 않게) 트리를 놓는다. 요소
    // 소멸자가 넣는 해체 통지는 묶음이 아직 살아 있어 세어 버린다(돌리지 않는다 — 21.4절).
    DetachHostServices();
    root_ = {};
    ReleaseTimers();
    if (host_) {
        if (const usize dropped = host_->DiscardDeferredTeardown()) {
            Log::Warning(LogUiApplication,
                         "Application destroyed with {Count} deferred teardown notifications; "
                         "call Shutdown first to deliver them",
                         dropped);
        }
    }

    if (host_) {
        // 요소가 묶음을 붙잡아 이 Application보다 오래 살 수 있다 — 소유자를 뗀다.
        host_->SetOwner(nullptr, nullptr);
        host_->SetAttachmentHandler({});
        (void)host_->DiscardFrameActions();
        (void)host_->DiscardLayoutActions();
        // 해석기를 뗀다(붙은 수를 내린다 — 이 Application이 해석기보다 먼저 사라지는 보통 순서).
        (void)SetAssetResolver(nullptr);
        // 공급자 delegate가 잡은 호스트 객체보다 Element가 오래 살 수 있다.
        host_->SetPopupWorkArea({});
        host_->SetTextInputService({});
        host_->SetCursorService({});
        host_->SetScreenColorService({});
        host_->SetLinkService({});
        host_->SetAnnouncementService({});
        host_->SetWindowAttentionService({});
        host_->SetModalWindowService({});
        host_->SetChildWindowService({});
        // 이 Application보다 오래 사는 요소가 catalog를 붙잡지 않게 한다.
        host_->SetTextContext(TextContextSnapshot());
    }
}

void Application::DetachHostServices() noexcept {
    if (root_ && host_ && root_->GetUiHostServices() == host_.Get()) {
        (void)root_->SetUiHostServices({});
    }
}

void Application::SetRoot(const SharedPtr<Element>& root) noexcept {
    ResetInput();
    DetachHostServices();
    root_ = root;
    // 묶음은 루트를 받을 때 만든다(20.3절 — Element가 프레임 시각을 읽는다). 실패하면 시각 0이다.
    (void)EnsureHostServices();
    // 첫 측정 전에도 호스트 문맥이 있게 한다(Docs/Design/Localization 9.2b절 — 붙은 뒤 묶거나
    // 표시 문구를 푸는 요소가 잠정 원문 대신 호스트 언어를 받는다).
    SyncTextContext();
    cache_.Reset();
    hitGrid_.Reset();
    ApplyHostServices();
    // 부착 자료가 루트에 묶은 것을 옮긴다(53.6.1절 2항 — 애니메이션 평가기의 프레임 타이머).
    for (usize index = 0; index < attachments_.Size(); ++index) {
        attachments_[index].value->OnRootChanged();
    }
}

const SharedPtr<Element>& Application::GetRoot() const noexcept {
    return root_;
}

Application* Application::Find(const Element& element) noexcept {
    const UiHostServices* host = element.FindUiHostServices();
    return host ? static_cast<Application*>(host->FindOwner(&ApplicationOwnerKind)) : nullptr;
}

Element* Application::HitTest(Vec2 position) const noexcept {
    if (!root_) {
        return nullptr;
    }

    if (hitGrid_.HasSnapshot()) {
        return hitGrid_.Find(position, *root_).Get();
    }

    return root_->HitTest(position);
}

UiHostServices* Application::EnsureHostServices() noexcept {
    if (!host_) {
        auto made = SharedPtr<UiHostServices>::TryMake(allocator_, allocator_);
        if (!made) {
            return nullptr;
        }

        host_ = Move(made.Value());
        host_->SetOwner(&ApplicationOwnerKind, this);
        host_->SetAttachmentHandler(Delegate<void(const Element&)>::CreateLambda(
            [this](const Element& element) noexcept { AdoptTimers(element); }));
        host_->SetFrameTime(frameTime_);
        host_->SetTheme(&theme_, themeRevision_);
        ApplyHostServices();
    }

    return host_.Get();
}

Result<void> Application::SetPopupWorkArea(Element::PopupWorkArea&& provider) noexcept {
    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    host->SetPopupWorkArea(Move(provider));
    if (root_) {
        root_->InvalidateArrangement();
    }

    return Result<void>::Success();
}

double Application::ReadSourceClock() const noexcept {
    return clock_.IsBound()
               ? clock_.Execute()
               : static_cast<double>(platform::MonotonicNanoseconds()) * SecondsPerNanosecond;
}

double Application::ReadClock() const noexcept {
    return ReadSourceClock() + clockOffset_;
}

double Application::WaitClock() const noexcept {
    return externalTime_ ? frameTime_.current : ReadClock();
}

void Application::BeginFrame() noexcept {
    explicitFrames_ = true;
    const double now = ReadClock();
    if (!clockStarted_ || !(now >= lastClock_)) {
        // 첫 프레임이거나 시계가 거꾸로 갔다 — 간격 0에서 다시 센다.
        lastClock_ = now;
        clockStarted_ = true;
    }

    // UE TickTime: 시각은 시계 그대로, 간격만 자른다(앞 시각을 당긴다).
    if (now - lastClock_ > MaxFrameDeltaSeconds) {
        lastClock_ = now - MaxFrameDeltaSeconds;
    }

    StartFrame(FrameTime{now, now - lastClock_}, false);
    lastClock_ = now;
}

void Application::BeginFrame(const FrameTime& time, double maximumDelta) noexcept {
    explicitFrames_ = true;
    if (!math::IsFinite(time.current) || !math::IsFinite(time.delta)) {
        return;
    }

    StartFrame(FrameTime{time.current, math::Clamp(time.delta, 0.0, maximumDelta)}, true);
}

void Application::StartFrame(const FrameTime& time, bool external) noexcept {
    frameTime_ = time;
    externalTime_ = external;
    frameBegun_ = true;
    ++frameSerial_;
    if (host_) {
        host_->SetFrameTime(frameTime_);
        // 앞 프레임에 버려진 요소의 해체 통지다(소멸자 밖의 안전한 자리 — 21.4절).
        (void)host_->RunDeferredTeardown();
        // 트리 순회 안에서 미룬 일이다(22.6절 — 붙을 때 여는 오류 팝업). 측정·배치 전이다.
        (void)host_->RunFrameActions();
    }
}

Result<void> Application::DeferTeardown(Delegate<void()>&& teardown) noexcept {
    UiHostServices* host = EnsureHostServices();
    return host ? host->DeferTeardown(Move(teardown))
                : Result<void>::Failure(ErrorCode::OutOfMemory);
}

usize Application::RunDeferredTeardown() noexcept {
    return host_ ? host_->RunDeferredTeardown() : 0;
}

usize Application::PendingTeardownCount() const noexcept {
    return host_ ? host_->PendingTeardownCount() : 0;
}

void Application::Shutdown() noexcept {
    SetRoot({});
    (void)RunDeferredTeardown();
    // 부착 자료(애니메이션 평가기 등)는 남은 작업을 콜백 없이 끊는다(53.6.1절 2항).
    CloseAttachments();
    if (host_) {
        // 닫는 앱에서는 프레임 동작(팝업 열기 등)을 하지 않는다(22.6절).
        (void)host_->DiscardFrameActions();
        (void)host_->DiscardLayoutActions();
    }
}

void Application::EnsureFrame() noexcept {
    if (explicitFrames_ || frameBegun_) {
        return;
    }

    // 암묵 시작 호스트다(BeginFrame을 부른 적이 없다) — 앱 시계로 연다.
    const double now = ReadClock();
    if (!clockStarted_ || !(now >= lastClock_)) {
        lastClock_ = now;
        clockStarted_ = true;
    }

    if (now - lastClock_ > MaxFrameDeltaSeconds) {
        lastClock_ = now - MaxFrameDeltaSeconds;
    }

    StartFrame(FrameTime{now, now - lastClock_}, false);
    lastClock_ = now;
}

const FrameTime& Application::GetFrameTime() const noexcept {
    return frameTime_;
}

void Application::SetStyleRegistry(SharedPtr<StyleRegistry> registry) noexcept {
    styles_ = Move(registry);
    if (UiHostServices* host = EnsureHostServices()) {
        (void)host->SetStyles(styles_,
                              appStyleName_.IsEmpty() ? CoreStyleName : appStyleName_.View());
    }
}

const SharedPtr<StyleRegistry>& Application::GetStyleRegistry() const noexcept {
    return styles_;
}

Result<void> Application::SetAppStyle(StringView name) noexcept {
    if (!styles_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto set = styles_->FindSet(name);
    if (!set) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto assigned = appStyleName_.TryAssign(name); !assigned) {
        return assigned;
    }

    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return host->SetStyles(styles_, name);
}

namespace {

void InvalidateSubtreeLayout(Element& element) noexcept {
    element.InvalidateLayout();
    for (usize i = 0; i < element.ChildCount(); ++i) {
        InvalidateSubtreeLayout(*element.ChildAt(i));
    }
}

} // namespace

void Application::SyncStyleRevision() noexcept {
    // 에셋이 Ready·Failed가 되면 크기가 바뀌므로 해석기 revision을 스타일 revision에 더한다
    // (Docs/Design/UiToolkit 41.16절 3항 — 드문 일이라 전체 다시 측정으로 충분하다).
    if (host_) {
        if (const UiAssetResolver* assets = host_->AssetResolver()) {
            host_->SetAssetRevision(assets->Revision());
        }
    }

    const uint64 revision = host_ ? host_->StyleRevision() : 0;
    if (revision == styleRevision_) {
        return;
    }

    // 스타일 값이 크기를 바꿀 수 있어(여백·글꼴) 측정과 그리기 기록을 모두 다시 한다(테마와 같다).
    styleRevision_ = revision;
    ThemeChanged();
    if (root_) {
        InvalidateSubtreeLayout(*root_);
    }
}

void Application::SetTextContextProvider(TextContextProvider* provider) noexcept {
    textProvider_ = provider;
    SyncTextContext();
}

void Application::SyncTextContext() noexcept {
    if (!host_) {
        return;
    }

    TextContextProvider* provider =
        textProvider_ != nullptr ? textProvider_ : DefaultTextContextProvider();
    if (provider == nullptr) {
        if (host_->TextContext().IsValid()) {
            host_->SetTextContext(TextContextSnapshot());
        }

        // 문맥이 없으면 기본 방향으로 돌아간다. 한 번도 알리지 않은 Application은 건드리지 않는다.
        if (directionRevision_ != 0) {
            directionRevision_ = 0;
            SetLayoutDirection(FlowDirection::LeftToRight);
            SetLocalizedLayoutDirection(layoutDirection_);
        }

        return;
    }

    TextContextSnapshot context = provider->Acquire();
    if (!context.IsValid()) {
        platform::Fatal("A text context provider returned an invalid context");
    }

    SyncLayoutDirection(context);
    if (context.Revision() != host_->TextRevision()) {
        host_->SetTextContext(Move(context));
    }
}

void Application::SyncLayoutDirection(const TextContextSnapshot& context) noexcept {
    if (context.Revision() == directionRevision_) {
        return;
    }

    directionRevision_ = context.Revision();
    const auto culture = CultureTag::Parse(context.Culture());
    SetLayoutDirection(culture && IsRightToLeftCulture(culture.Value())
                           ? FlowDirection::RightToLeft
                           : FlowDirection::LeftToRight);
}

void Application::SetLayoutDirection(FlowDirection direction) noexcept {
    // 크기가 그대로인 요소도 자식을 다시 놓아야 한다.
    if (layoutDirection_ != direction && root_) {
        InvalidateSubtreeLayout(*root_);
    }

    layoutDirection_ = direction;
}

void Application::InvalidateTextShaping() noexcept {
    if (host_) {
        host_->InvalidateTextShaping();
    }

    // 그리기 기록도 모두 다시 한다. SetText로만 글자를 넣은 레이블은 다시 셰이핑하지 않으므로,
    // 지역 캐시(CachePanel·보관 표면)가 비운 글리프 텍스처를 가리키는 옛 기록을 쥘 수 있다.
    ThemeChanged();
}

void Application::SetClock(ClockFunction&& clock) noexcept {
    while (!toolTips_.IsEmpty()) {
        CloseToolTip(toolTips_[toolTips_.Size() - 1].user);
    }

    // 프레임을 연 뒤의 교체는 UI 시각을 이어 붙인다(20.3절 — 걸린 마감·부품 원점이 그대로 맞는다).
    const bool continuing = clockStarted_;
    const double ui = continuing ? lastClock_ : 0;
    clock_ = Move(clock);
    clockOffset_ = continuing ? ui - ReadSourceClock() : 0;
}

Result<void> Application::SetTextInputService(SharedPtr<TextInputService> service) noexcept {
    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    host->SetTextInputService(Move(service));
    return Result<void>::Success();
}

Result<void> Application::SetTextInputOwner(Optional<uint32> user) noexcept {
    if (focusChanging_ || cancelling_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const Optional<uint32> previous = host->TextInputOwner();
    const auto allowedBefore = [&previous](uint32 of) noexcept {
        return !previous || *previous == of;
    };
    host->SetTextInputOwner(user);
    // 초점 알림처럼 처리하는 동안 초점을 바꾸지 못하게 한다. 그래서 focus_의 순서가 그대로다.
    focusChanging_ = true;
    constexpr bool NotifyOrder[] = {false, true};
    for (const bool gains : NotifyOrder) {
        for (usize index = 0; index < focus_.Size(); ++index) {
            const uint32 holder = focus_[index].userId;
            const bool allowed = host->AllowsTextInput(holder);
            if (allowed != gains || allowed == allowedBefore(holder) ||
                focus_[index].holderDisabled) {
                continue;
            }

            // 확정의 처리기가 요소를 떼어도 알림이 끝날 때까지 살아 있게 쥔다.
            if (const SharedPtr<Element> target = focus_[index].target.Lock()) {
                target->OnTextInputOwnerChanged(holder, allowed);
            }
        }
    }

    focusChanging_ = false;
    DrainDeferredReleases();
    return Result<void>::Success();
}

Result<void> Application::SetCursorService(SharedPtr<CursorService> service) noexcept {
    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    host->SetCursorService(Move(service));
    return Result<void>::Success();
}

SharedPtr<CursorService> Application::GetCursorService() const noexcept {
    return host_ ? host_->Cursor() : SharedPtr<CursorService>{};
}

Result<void> Application::SetScreenColorService(SharedPtr<ScreenColorService> service) noexcept {
    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    host->SetScreenColorService(Move(service));
    return Result<void>::Success();
}

Result<void> Application::SetLinkService(SharedPtr<LinkService> service) noexcept {
    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    host->SetLinkService(Move(service));
    return Result<void>::Success();
}

Result<void> Application::SetAnnouncementService(SharedPtr<AnnouncementService> service) noexcept {
    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    host->SetAnnouncementService(Move(service));
    return Result<void>::Success();
}

Result<void>
Application::SetWindowAttentionService(SharedPtr<WindowAttentionService> service) noexcept {
    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    host->SetWindowAttentionService(Move(service));
    return Result<void>::Success();
}

Result<void> Application::SetModalWindowService(SharedPtr<ModalWindowService> service) noexcept {
    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    host->SetModalWindowService(Move(service));
    return Result<void>::Success();
}

Result<void> Application::SetChildWindowService(SharedPtr<ChildWindowService> service) noexcept {
    UiHostServices* host = EnsureHostServices();
    if (host == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    host->SetChildWindowService(Move(service));
    return Result<void>::Success();
}

Result<void> Application::SetSystemModalService(SharedPtr<SystemModalService> service) noexcept {
    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    host->SetSystemModalService(Move(service));
    return Result<void>::Success();
}

Result<void> Application::SetClockSource(UiClock clock, SharedPtr<UiClockSource> source) noexcept {
    UiHostServices* host = EnsureHostServices();
    if (!host) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return host->SetClockSource(clock, Move(source));
}

Result<void> Application::AddAttachment(const void* key,
                                        SharedPtr<ApplicationAttachment> attachment) noexcept {
    if (key == nullptr || !attachment) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (attachmentsClosed_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (FindAttachment(key)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return attachments_.TryPushBack(Attachment{key, Move(attachment)});
}

ApplicationAttachment* Application::FindAttachment(const void* key) const noexcept {
    for (const Attachment& item : attachments_) {
        if (item.key == key) {
            return item.value.Get();
        }
    }

    return nullptr;
}

void Application::CloseAttachments() noexcept {
    // 부르는 동안 목록이 바뀌지 않게 먼저 옮긴다(더한 순서대로 닫는다).
    attachmentsClosed_ = true;
    Array<Attachment> closing = Move(attachments_);
    for (Attachment& item : closing) {
        item.value->OnShutdown();
    }
}

bool Application::IsCursorLocked(PointerSource source, uint32 user, uint32 pointer) const noexcept {
    for (const auto& capture : captures_) {
        if (capture.source == source && capture.userId == user && capture.pointerId == pointer) {
            return capture.cursorLocked;
        }
    }

    return false;
}

bool Application::ProcessTextInput(uint32 record) noexcept {
    if (!host_ || !host_->TextInput()) {
        return false;
    }

    // IME 기록은 키 경로를 거치지 않고 문맥으로 바로 간다. 그래서 배치 전 정리를 앞당겨, 같은
    // 메시지 펌프에서 비활성이 된 초점 보유자가 기록보다 먼저 입력을 멈추게 한다(20.5절 —
    // OnFocusHolderEnabledChanged).
    ReleaseInactiveTargets();
    // 처리 중 서비스가 바뀌어도 이 호출 동안 살아 있게 쥔다.
    const SharedPtr<TextInputService> service = host_->TextInput();
    RunHoldingFocus(Delegate<void()>::CreateLambda(
        [this, &service, record]() noexcept { DispatchTextInput(*service, record); }));
    return true;
}

void Application::DispatchTextInput(TextInputService& service, uint32 record) noexcept {
    for (usize index = 0; index < focus_.Size(); ++index) {
        // 참을 돌려준 요소의 처리기는 focus_를 바꿨을 수 있다. 바로 끝낸다.
        const uint32 user = focus_[index].userId;
        const SharedPtr<Element> target = focus_[index].target.Lock();
        if (target && target->OnTextInputRecord(user, record)) {
            return;
        }
    }

    service.Process(record);
}

void Application::RunHoldingFocus(const Delegate<void()>& run) noexcept {
    RunHoldingFocusFrom(run, 0);
}

void Application::RunHoldingFocusFrom(const Delegate<void()>& run, usize index) noexcept {
    if (index < focus_.Size()) {
        const SharedPtr<Element> held = focus_[index].target.Lock();
        RunHoldingFocusFrom(run, index + 1);
        return;
    }

    run.Execute();
}

void Application::ApplyHostServices() noexcept {
    if (root_ && host_) {
        // 실패(메모리 부족)하면 팝업은 창 경계만 지키고 IME 글자는 Text 이벤트로 온다.
        (void)root_->SetUiHostServices(host_);
    }
}

namespace {

void DismissPopupsBelow(Element& element) noexcept {
    element.DismissHostedPopups();
    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (Element* child = element.ChildAt(i)) {
            DismissPopupsBelow(*child);
        }
    }
}

// element 아래(자신 포함)에 메뉴로 세는 팝업이 열린 호스트가 있는가.
bool HasPopupsBelow(const Element& element) noexcept {
    if (element.HasOpenMenuLayers()) {
        return true;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (const Element* child = element.ChildAt(i); child && HasPopupsBelow(*child)) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<uint64> Application::AddPressObserver(PressObserver&& observer) noexcept {
    if (!observer.IsBound()) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    // 알림 중에는 따로 두었다가 알림 뒤 옮긴다(실행 중인 delegate가 옮겨지지 않게). 번호가
    // 이번 누름의 cutoff 이상이라 이번 누름은 받지 않는다.
    const uint64 id = nextPressObserver_++;
    auto stored = (notifyingPress_ ? pendingPressObservers_ : pressObservers_)
                      .TryPushBack({id, Move(observer), false});
    if (!stored) {
        return Result<uint64>::Failure(stored.Error());
    }

    return Result<uint64>::Success(id);
}

void Application::RemovePressObserver(uint64 id) noexcept {
    for (usize i = 0; i < pendingPressObservers_.Size(); ++i) {
        if (pendingPressObservers_[i].id == id) {
            (void)pendingPressObservers_.TryRemoveAt(i);
            return;
        }
    }

    for (usize i = 0; i < pressObservers_.Size(); ++i) {
        if (pressObservers_[i].id != id) {
            continue;
        }

        // 알림 중이면 표시만 하고 알림이 끝난 뒤 지운다.
        if (notifyingPress_) {
            pressObservers_[i].removed = true;
        } else {
            (void)pressObservers_.TryRemoveAt(i);
        }

        return;
    }
}

void Application::NotifyPressObservers(const PointerEvent& event,
                                       Span<const SharedPtr<Element>> path,
                                       uint64 cutoff) noexcept {
    if (pressObservers_.IsEmpty() || notifyingPress_) {
        return;
    }

    notifyingPress_ = true;
    for (usize i = 0; i < pressObservers_.Size(); ++i) {
        if (!pressObservers_[i].removed && pressObservers_[i].id < cutoff) {
            pressObservers_[i].observer.Execute(event, path);
        }
    }

    notifyingPress_ = false;
    for (usize i = pressObservers_.Size(); i > 0; --i) {
        if (pressObservers_[i - 1].removed) {
            (void)pressObservers_.TryRemoveAt(i - 1);
        }
    }

    for (PressObserverEntry& pending : pendingPressObservers_) {
        if (auto moved = pressObservers_.TryPushBack(Move(pending)); !moved) {
            // 이 관찰자의 바깥 누름 닫기만 빠진다(원인을 남긴다).
            Log::Error(LogUiApplication,
                       "A press observer added during a press notification was dropped ({Error})",
                       ErrorCodeName(moved.Error()));
        }
    }

    pendingPressObservers_.Clear();
}

Result<void> Application::BuildPressPath(const SharedPtr<Element>& hit,
                                         Array<SharedPtr<Element>>& path) const noexcept {
    SharedPtr<Element> at = hit;
    while (at) {
        if (path.Size() >= MaxPressPathLength) {
            // 순환(팝업 층을 연 요소가 그 층 안)은 계약 위반이다.
            Log::Error(LogUiApplication, "The press path is longer than {Count} elements",
                       MaxPressPathLength);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = path.TryPushBack(at); !pushed) {
            return pushed;
        }

        Element* parent = at->Parent();
        if (parent == nullptr) {
            break;
        }

        // 팝업 층이면 그 층을 연 요소로 건너간다(메뉴 안 누름은 메뉴를 연 anchor 쪽이다).
        SharedPtr<Element> next = parent->HostedPopupOwner(*at);
        if (!next) {
            Element* grandparent = parent->Parent();
            next = grandparent             ? grandparent->FindChild(parent)
                   : parent == root_.Get() ? root_
                                           : SharedPtr<Element>{};
            if (!next && grandparent) {
                // 부모 목록에 없는 자식은 트리 계약 위반이다 — 경로를 거기서 자르고 원인을 남긴다.
                Log::Warning(LogUiApplication,
                             "The press path stopped at {Type}: its parent does not list it",
                             StringView(parent->GetType().name));
                break;
            }
        }

        if (!next) {
            // 소유 참조를 얻을 수 없는 꼭대기(창 루트가 아닌 범위 루트)다. 그 아래까지가 경로다.
            break;
        }

        at = Move(next);
    }

    return Result<void>::Success();
}

void Application::DismissPopups() noexcept {
    while (!toolTips_.IsEmpty()) {
        CloseToolTip(toolTips_[toolTips_.Size() - 1].user);
    }

    if (auto root = root_) {
        DismissPopupsBelow(*root);
    }
}

bool Application::HasOpenPopups() const noexcept {
    return root_ && HasPopupsBelow(*root_);
}

void Application::ResetInput() noexcept {
    while (!toolTips_.IsEmpty()) {
        CloseToolTip(toolTips_[toolTips_.Size() - 1].user);
    }

    modifiers_.Clear();
    CancelAllPointers();
    // 입력이 끊겼으니 합성 이동도 다음 실제 사건까지 보내지 않는다(20.14절).
    pointerMemory_.Clear();
    while (!hover_.IsEmpty()) {
        ClearHover(hover_[hover_.Size() - 1].user);
    }

    ClearAllFocus();
}

namespace {

// hit 대상 Element의 창 영역이다(QueryWindowRegion·BuildWindowRegionMap이 같은 규칙을 쓴다).
input::WindowRegion RegionOfTarget(const Element* target) noexcept {
    // 팝업 층 안 지점은 다른 판정보다 앞선다(직접 그린 창의 크기 조절 가장자리보다도 — UW7c R6).
    for (const Element* current = target; current && current->Parent();
         current = current->Parent()) {
        if (current->Parent()->IsHostedPopupLayer(*current)) {
            return input::WindowRegion::Popup;
        }
    }

    while (target) {
        const auto region = target->GetWindowRegion();
        if (region != input::WindowRegion::Client || target->SupportsKeyboardFocus()) {
            return region;
        }

        target = target->Parent();
    }

    return input::WindowRegion::Client;
}

// 창 좌표 사각형을 정수 client 사각형으로 바꾼다. outward면 바깥으로(구멍·Popup), 아니면 안으로.
IntRect ToClientRect(const Box2<float>& area, bool outward) noexcept {
    const auto lower = [outward](float value) noexcept {
        return static_cast<int32>(outward ? math::Floor(value) : math::Ceil(value));
    };
    const auto upper = [outward](float value) noexcept {
        return static_cast<int32>(outward ? math::Ceil(value) : math::Floor(value));
    };
    return {{lower(area.min.x), lower(area.min.y)}, {upper(area.max.x), upper(area.max.y)}};
}

bool Overlaps(const IntRect& a, const IntRect& b) noexcept {
    return a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y;
}

} // namespace

input::WindowRegion Application::QueryWindowRegion(Vec2 position) const noexcept {
    if (!root_) {
        return input::WindowRegion::Client;
    }

    const bool snapshot = hitGrid_.HasSnapshot();
    // 영역 판정은 구조라 활성을 보지 않는다(20.5절).
    const auto hit = snapshot ? hitGrid_.Find(position, *root_, true) : SharedPtr<Element>{};
    return RegionOfTarget(snapshot ? hit.Get() : root_->HitTest(position, true));
}

void Application::BuildWindowRegionMap(input::WindowRegionMap& map,
                                       WindowRegionMapStats* stats) const noexcept {
    map = {};
    if (!root_ || !hitGrid_.HasSnapshot()) {
        return;
    }

    // hit 후보를 위에서부터 보고 영역을 정한다(각 후보가 위에서 처음 걸리는 점의 답이다).
    struct Answer {
        IntRect rect;
        input::WindowRegion region;
    };
    Array<Answer> answers(allocator_);
    // 비 Client 답의 위치다(겹침 판정은 이것과만 한다 — 막대·테두리 몇 개라 O(n·m)).
    Array<usize> blockers(allocator_);
    const usize count = hitGrid_.CandidateCount();
    if (!answers.TryReserve(count)) {
        return;
    }

    if (stats) {
        *stats = {};
        stats->candidates = count;
    }

    for (usize fromTop = 0; fromTop < count; ++fromTop) {
        Box2<float> area;
        const auto candidate = hitGrid_.CandidateFromTop(fromTop, area);
        if (!candidate) {
            continue;
        }

        const auto region = RegionOfTarget(candidate.Get());
        const bool outward =
            region == input::WindowRegion::Client || region == input::WindowRegion::Popup;
        const IntRect rect = ToClientRect(area, outward);
        if (!rect.IsEmpty() && answers.TryPushBack({rect, region}) &&
            region != input::WindowRegion::Client) {
            if (!blockers.TryPushBack(answers.Size() - 1)) {
                return;
            }
        }

        map.popupOpen |= region == input::WindowRegion::Popup;
    }

    // Client가 아닌 영역과, 그 뒤(아래) 영역을 가리는 Client 구멍만 담는다(어느 항목에도 없으면
    // Client이므로 나머지 Client는 필요 없다).
    bool overflow = false;
    for (usize index = 0; index < answers.Size() && !overflow; ++index) {
        bool needed = answers[index].region != input::WindowRegion::Client;
        // Client 답은 그 아래(뒤 순번)의 비 Client 답을 가릴 때만 구멍으로 담는다.
        for (usize b = 0; b < blockers.Size() && !needed; ++b) {
            if (blockers[b] <= index) {
                continue;
            }

            if (stats) {
                ++stats->comparisons;
            }

            needed = Overlaps(answers[index].rect, answers[blockers[b]].rect);
        }

        if (needed) {
            overflow = !map.TryAdd({answers[index].rect, answers[index].region});
        }
    }

    if (!overflow) {
        return;
    }

    // 넘치면 끌기(Caption)와 구멍을 빼고 누르는 영역만 남긴다(그 밖은 Client — 끌 수 없을 뿐 잘못
    // 누르지는 않는다).
    const bool popupOpen = map.popupOpen;
    map = {};
    map.popupOpen = popupOpen;
    for (const Answer& answer : answers) {
        if (answer.region != input::WindowRegion::Client &&
            answer.region != input::WindowRegion::Caption &&
            !map.TryAdd({answer.rect, answer.region})) {
            break;
        }
    }

    if (!regionMapOverflowLogged_) {
        regionMapOverflowLogged_ = true;
        Log::Warning(LogUiApplication,
                     "The window region map overflowed {Count} rects; caption dragging is "
                     "disabled until it fits",
                     input::MaxWindowRegionRects);
    }
}

input::MouseCursor Application::QueryMouseCursor(Vec2 position, uint32 userId) const noexcept {
    if (!root_) {
        return input::MouseCursor::Arrow;
    }

    // 끌기 중이면 연산 커서, 없으면 Accept는 놓을 곳 커서·그 밖은 Unavailable이다(29.1절).
    for (const DragState& drag : drags_) {
        // 외부(OS) 끌기의 커서는 OS가 효과로 정한다(36.10절) — 사용자 커서에 섞지 않는다.
        if (drag.external || drag.source != PointerSource::Mouse || drag.user != userId) {
            continue;
        }

        if (auto cursor = drag.operation->QueryCursor(drag.over)) {
            return *cursor;
        }

        if (drag.over != DragOverReply::Accept) {
            return input::MouseCursor::Unavailable;
        }

        break;
    }

    for (const auto& capture : captures_) {
        if (capture.source == PointerSource::Mouse && capture.userId == userId &&
            capture.pointerId == 0) {
            auto target = capture.target.Lock();
            if (target && target->IsInputPathActive(*root_, true)) {
                return target->ResolveMouseCursor(position);
            }
        }
    }

    if (hitGrid_.HasSnapshot()) {
        auto target = hitGrid_.Find(position, *root_);
        return target ? target->ResolveMouseCursor(position) : input::MouseCursor::Arrow;
    }

    auto* target = root_->HitTest(position);
    return target ? target->ResolveMouseCursor(position) : input::MouseCursor::Arrow;
}

void Application::PreparePaintList(PaintList& list) const noexcept {
    list.Clear();
    list.SetTheme(&theme_, themeRevision_);
    list.SetVectorImageResolver(vectorImages_);
    list.SetFrameTime(frameTime_);
    list.SetRootForeground(foreground_.Resolve(theme_, {}));
}

Result<void> Application::BuildPaintList(const Geometry& geometry, float layoutScale,
                                         PaintList& list) noexcept {
    auto prepared = PrepareLayout(geometry, layoutScale);
    if (!prepared) {
        return prepared;
    }

    SyncVectorRevision();
    RepaintMovedDebugHighlight();
    PreparePaintList(list);
    auto painted = root_->Paint(list, 0);
    if (painted) {
        painted = hitGrid_.Update(root_);
    }

    // 새 hit grid로 예약된 끌기 경로를 다시 구한다(36.10절 DT2).
    if (painted) {
        RefreshStaleDragPaths();
    }

    return painted;
}

Result<const CacheRoot*> Application::UpdatePaintCache(const Geometry& geometry,
                                                       float layoutScale) noexcept {
    auto prepared = PrepareLayout(geometry, layoutScale);
    if (!prepared) {
        return Result<const CacheRoot*>::Failure(prepared.Error());
    }

    return UpdateArrangedPaintCache();
}

Result<const CacheRoot*> Application::UpdateArrangedPaintCache() noexcept {
    if (!root_) {
        return Result<const CacheRoot*>::Failure(ErrorCode::NotReady);
    }

    SyncVectorRevision();
    RepaintMovedDebugHighlight();
    cache_.SetFrameTime(frameTime_);
    auto updated = cache_.Update(*root_, 0, foreground_.Resolve(theme_, {}));
    if (updated) {
        updated = hitGrid_.Update(root_);
    }

    if (!updated) {
        return Result<const CacheRoot*>::Failure(updated.Error());
    }

    // 새 hit grid로 예약된 끌기 경로를 다시 구한다(36.10절 DT2).
    RefreshStaleDragPaths();
    return Result<const CacheRoot*>::Success(&cache_);
}

const PaintCacheStats& Application::LastPaintUpdate() const noexcept {
    return cache_.LastUpdate();
}

InvalidationCounts Application::Invalidations() const noexcept {
    return host_ ? host_->Invalidations() : InvalidationCounts{};
}

usize Application::AttachedListRows() const noexcept {
    return root_ ? root_->SubtreeListRows() : 0;
}

Result<void> Application::PrepareLayout(const Geometry& geometry, float layoutScale) noexcept {
    // 사라진 진단 강조는 배치 전에 뗀다(44.3절 — 떼면 배치가 바뀐다).
    PruneDebugHighlight();
    // 암묵 시작 호스트면 여기서 프레임을 연다(20.3절). 이 배치가 그 프레임을 닫는다.
    EnsureFrame();
    frameBegun_ = false;
    SyncStyleRevision();
    SyncTextContext();
    AdvanceTimers();
    AdvanceToolTips();
    AdvanceAnalogRepeats();
    AdvanceDrags();
    // 입력 처리 뒤·측정 전에 할 일이다(ViewModel 지연·매 프레임 결합 — 53.5.2절 8항). 결합이 바꾼
    // 값이 이 배치에 든다.
    if (host_) {
        (void)host_->RunLayoutActions();
    }

    SharedPtr<Element> root = root_;
    if (!root) {
        ReleaseInactiveTargets();
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 배치 방향은 프로세스에 하나다. 다른 창이나 앞의 콜백이 바꿨을 수 있으므로 측정·배치 바로
    // 앞에서 이 창의 방향으로 둔다(같으면 아무 일도 없다).
    if (directionRevision_ != 0) {
        SetLocalizedLayoutDirection(layoutDirection_);
    }

    // 묶음(보이기 포함)을 먼저 평가한 뒤 숨거나 접힌 요소의 초점·capture·hover를 푼다(같은
    // 프레임에).
    root->UpdateBoundAttributes();
    ReleaseInactiveTargets();
    auto measured = root->Prepass(layoutScale);
    if (!measured) {
        return measured;
    }

    auto arranged = root->ArrangeIfNeeded(geometry);
    // 보이기·활성·트리가 바뀌었으면 끄는 동안 후보를 다시 판정한다(36.10절 DT2).
    SyncDropInputPath();
    return arranged;
}

bool Application::HasAnyUserFocus(const Element& element) const noexcept {
    for (const auto& entry : focus_) {
        if (entry.target.Lock().Get() == &element && root_ &&
            element.IsInputPathActive(*root_, false)) {
            return true;
        }
    }

    return false;
}

bool Application::HasAnyPointerCapture() const noexcept {
    for (const auto& capture : captures_) {
        auto target = capture.target.Lock();
        if (target && root_ && target->IsInputPathActive(*root_, true)) {
            return true;
        }
    }

    return false;
}

bool Application::IsPointerButtonDown(PointerSource source, uint32 user, uint32 pointer,
                                      input::MouseButton button) const noexcept {
    for (const auto& entry : pointerButtons_) {
        if (entry.source == source && entry.userId == user && entry.pointerId == pointer) {
            return (entry.mask & (1u << static_cast<uint32>(button))) != 0;
        }
    }

    return false;
}

static_assert(static_cast<uint32>(input::MouseButton::Count) <= 32,
              "Pointer button masks hold one bit per mouse button");

void Application::TrackPointerButtons(const PointerEvent& event) noexcept {
    if (event.type != PointerEventType::Down && event.type != PointerEventType::Up &&
        event.type != PointerEventType::Cancel) {
        return;
    }

    usize index = pointerButtons_.Size();
    for (usize i = 0; i < pointerButtons_.Size(); ++i) {
        const auto& entry = pointerButtons_[i];
        if (entry.source == event.source && entry.userId == event.userId &&
            entry.pointerId == event.pointerId) {
            index = i;
            break;
        }
    }

    const uint32 bit = 1u << static_cast<uint32>(event.button);
    if (event.type == PointerEventType::Down) {
        if (index < pointerButtons_.Size()) {
            pointerButtons_[index].mask |= bit;
        } else if (auto added = pointerButtons_.TryPushBack(
                       {event.source, event.userId, event.pointerId, bit});
                   !added) {
            Log::Warning(LogUiApplication,
                         "The pressed pointer button could not be recorded: {Error}",
                         ErrorCodeName(added.Error()));
        }

        return;
    }

    if (index == pointerButtons_.Size()) {
        return;
    }

    // Cancel은 그 포인터의 모든 단추를 놓는다(터치 팬·창 비활성).
    pointerButtons_[index].mask &= event.type == PointerEventType::Cancel ? 0u : ~bit;
    if (pointerButtons_[index].mask == 0) {
        (void)pointerButtons_.TryRemoveAt(index);
    }
}

bool Application::HasPointerCapture(PointerSource source, uint32 user,
                                    uint32 pointer) const noexcept {
    for (const auto& capture : captures_) {
        if (capture.userId == user && capture.pointerId == pointer && capture.source == source) {
            auto target = capture.target.Lock();
            return target && root_ && target->IsInputPathActive(*root_, true);
        }
    }

    return false;
}

bool Application::HasMouseCapture(const Element& element, uint32 user,
                                  uint32 pointer) const noexcept {
    for (const auto& capture : captures_) {
        if (capture.userId == user && capture.pointerId == pointer &&
            capture.source == PointerSource::Mouse && capture.target.Lock().Get() == &element &&
            root_ && element.IsInputPathActive(*root_, true)) {
            return true;
        }
    }

    return false;
}

SharedPtr<Element> Application::GetFocus(uint32 userId) const noexcept {
    for (const auto& focus : focus_) {
        if (focus.userId == userId) {
            return focus.target.Lock();
        }
    }

    return {};
}

FocusCause Application::GetFocusCause(uint32 userId) const noexcept {
    for (const auto& focus : focus_) {
        if (focus.userId == userId) {
            return focus.cause;
        }
    }

    // 창 초점은 누름으로만 켜진다(UE SWindow 초점의 원인 Mouse).
    return HasWindowFocus(userId) ? FocusCause::Pointer : FocusCause::Direct;
}

bool Application::HasWindowFocus(uint32 userId) const noexcept {
    for (const uint32 user : windowFocus_) {
        if (user == userId) {
            return true;
        }
    }

    return false;
}

void Application::GrantWindowFocus(uint32 userId) noexcept {
    // 요소 초점이 있으면 창 초점은 없다(초점을 비운 알림 안에서 다른 요소를 정했을 수 있다).
    if (HasWindowFocus(userId) || GetFocus(userId)) {
        return;
    }

    if (auto added = windowFocus_.TryPushBack(userId); !added) {
        Log::Warning(LogUiApplication, "Window focus could not be recorded: {Error}",
                     ErrorCodeName(added.Error()));
    }
}

void Application::ClearWindowFocus(uint32 userId) noexcept {
    for (usize i = 0; i < windowFocus_.Size(); ++i) {
        if (windowFocus_[i] == userId) {
            (void)windowFocus_.TryRemoveAt(i);
            return;
        }
    }
}

void Application::SetWindowKeyTarget(const SharedPtr<Element>& target) noexcept {
    windowKeyTarget_ = target;
}

SharedPtr<Element> Application::ActiveWindowKeyTarget() const noexcept {
    SharedPtr<Element> target = windowKeyTarget_.Lock();
    return IsFocusablePath(target.Get()) ? target : SharedPtr<Element>{};
}

Result<bool> Application::NavigateFromWindow(uint32 userId, FocusDirection direction) noexcept {
    if (direction != FocusDirection::Next && direction != FocusDirection::Previous) {
        return Result<bool>::Success(true);
    }

    auto navigated = PerformNavigation(userId, direction, nullptr);
    return navigated ? Result<bool>::Success(true) : Move(navigated);
}

Result<void> Application::SetFocus(uint32 userId, Element& target, FocusCause cause) noexcept {
    auto owned = root_.Get() == &target ? root_
                                        : (target.Parent() ? target.Parent()->FindChild(&target)
                                                           : SharedPtr<Element>{});
    return owned ? SetFocus(userId, owned, cause) : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> Application::SetFocus(uint32 userId, const SharedPtr<Element>& requested,
                                   FocusCause cause) noexcept {
    if (focusChanging_ || cancelling_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 초점을 직접 받지 않는 요소는 위임한 자손이 받는다(Element::FocusDelegate — 22.2절). 위임은
    // 자기 하위 트리 안이어야 하고 MaxFocusDelegateDepth번까지 따라간다.
    SharedPtr<Element> target = requested;
    for (uint32 depth = 0;
         target && !target->SupportsKeyboardFocus() && depth < MaxFocusDelegateDepth; ++depth) {
        SharedPtr<Element> next = target->FocusDelegate();
        if (!next || next.Get() == target.Get() || !next->IsWithin(*target)) {
            break;
        }

        target = Move(next);
    }

    // 키보드 툴팁 예약이 프레임 시각을 본다 — 암묵 시작 호스트면 프레임을 연다(20.3절).
    EnsureFrame();
    // 비활성 요소에는 직접 초점을 주지 않는다(UE SetUserFocus는 활성을 보지 않는다 — 20.5절,
    // 47.6절 차이 테이블). 이미 쥔 초점은 비활성이 되어도 남는다(ReleaseInactiveTargets).
    if (target && (!target->SupportsKeyboardFocus() || !IsFocusablePath(target.Get()))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 요소 초점을 정하거나 비우면 창 초점은 끝난다(20.7절).
    ClearWindowFocus(userId);
    usize index = focus_.Size();
    for (usize i = 0; i < focus_.Size(); ++i) {
        if (focus_[i].userId == userId) {
            index = i;
            break;
        }
    }

    SharedPtr<Element> previous =
        index < focus_.Size() ? focus_[index].target.Lock() : SharedPtr<Element>();
    // 외곽선은 키보드·게임패드 이동으로 옮긴 초점에만 보인다(UE SetUserFocus의 ShowFocus).
    const bool outline = target && ResolveFocusOutline(*target, cause);
    // 같은 대상이면 알림 없이 원인·외곽선만 새 원인으로 바꾼다. UE SetUserFocus는 같은 위젯이면
    // 아무것도 바꾸지 않지만(SlateApplication.cpp 3026–3032행), Rocks 외곽선은 마지막 입력을
    // 따른다(9장 UW4f1 — 47.6절 차이 테이블).
    if (previous.Get() == target.Get() && (target || index == focus_.Size())) {
        if (target) {
            const bool causeChanged = focus_[index].cause != cause;
            focus_[index].cause = cause;
            // 여기 온 대상은 활성이다 — 잠시 끈 외곽선은 새 원인으로 다시 정한다.
            focus_[index].outlineSuspended = false;
            if (focus_[index].outline != outline) {
                focus_[index].outline = outline;
                target->SetFocusOutlineVisible(outline);
            }

            // 정리 전에 다시 활성이 되어 바로 다시 정한 보유자에게 멈춘 일을 잇게 알린다.
            if (focus_[index].holderDisabled) {
                focus_[index].holderDisabled = false;
                focusChanging_ = true;
                target->OnFocusHolderEnabledChanged(userId, true);
                focusChanging_ = false;
                DrainDeferredReleases();
            }

            // 같은 대상이라도 원인이 Navigation으로 바뀌면 키보드 툴팁을 예약한다.
            if (causeChanged) {
                ObserveFocusToolTip(userId, target, cause);
            }
        }

        return Result<void>::Success();
    }

    // 아래에서 상태를 바꾸기 전에 경로를 만든다(할당에 실패하면 앞 초점이 그대로다).
    Array<WeakPtr<Element>> path(allocator_);
    if (target) {
        if (auto built = BuildFocusPath(userId, *target, path); !built) {
            return built;
        }
    }

    const bool hadOutline = index < focus_.Size() && focus_[index].outline;
    if (target && index == focus_.Size()) {
        auto added = focus_.TryPushBack({userId, WeakPtr<Element>(target), cause, outline});
        if (!added) {
            return added;
        }
    } else if (target) {
        focus_[index] = {userId, WeakPtr<Element>(target), cause, outline};
    } else if (index < focus_.Size()) {
        (void)focus_.TryRemoveAt(index);
    }

    if (hadOutline && previous) {
        previous->SetFocusOutlineVisible(false);
    }

    if (outline) {
        target->SetFocusOutlineVisible(true);
    }

    ++focusVersion_;
    focusChanging_ = true;
    if (previous) {
        previous->OnFocusLost(userId);
    }

    if (target && IsFocusablePath(target.Get())) {
        target->OnFocusReceived(userId);
    }

    SwitchFocusPath(userId, Move(path));
    focusChanging_ = false;
    DrainDeferredReleases();
    // 툴팁 층을 닫는 일은 트리를 바꾸므로 초점 알림이 모두 끝난 뒤에 한다. 미룬 놓기가 새 초점을
    // 풀었을 수 있으므로 지금 초점으로 본다(풀렸으면 키보드 툴팁을 닫고 예약하지 않는다).
    ObserveFocusToolTip(userId, GetFocus(userId), cause);
    return Result<void>::Success();
}

bool Application::ResolveFocusOutline(const Element& target, FocusCause cause) const noexcept {
    // 초점 잎에서 루트 방향으로 처음 답한 요소를 따른다.
    for (const Element* node = &target; node; node = node->Parent()) {
        if (const Optional<bool> answer = node->OnQueryShowFocus(cause)) {
            return *answer;
        }
    }

    return cause == FocusCause::Navigation;
}

bool Application::RouteGamepadButtons(uint32 user, uint32 pressed, uint32 released,
                                      const SharedPtr<Element>& scope) noexcept {
    EnsureFrame();
    // 키보드 KeyDown처럼 버튼 누름도 열린 툴팁을 닫는다.
    if (pressed != 0) {
        CloseToolTip(user);
    }

    const NavigationConfig& config = GetNavigationConfig(user);
    KeyChord chord;
    chord.shift = IsShiftDown(user);
    chord.control = IsControlDown(user);
    chord.alt = IsAltDown(user);
    bool handled = false;
    for (uint32 i = 0; i < input::GamepadButtonCount; ++i) {
        const uint32 bit = uint32{1} << i;
        if (!((pressed | released) & bit)) {
            continue;
        }

        const auto button = static_cast<input::GamepadButton>(i);
        const bool down = (pressed & bit) != 0;
        const auto event = down ? input::InputEvent::KeyDown(input::Key::None)
                                : input::InputEvent::KeyUp(input::Key::None);
        chord.gamepad = button;
        const KeyEvent key{user, event, chord,
                           down ? config.DirectionFromGamepad(button) : Optional<FocusDirection>{},
                           config.ActionFromGamepad(button)};
        auto routed = RouteKeyEvent(key, scope);
        handled = handled || (routed && routed.Value());
    }

    return handled;
}

Result<bool> Application::RouteGamepadState(uint32 user, uint32 index,
                                            const input::GamepadSnapshot& pad,
                                            const SharedPtr<Element>& scope) noexcept {
    if (index >= input::MaxGamepads) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    EnsureFrame();
    PadState& state = pads_[index];
    state.user = user;
    state.scope = WeakPtr<Element>(scope);
    state.scoped = static_cast<bool>(scope);
    // 끊긴 패드의 뗌은 누름 취소다(뗌으로 보내면 버튼이 눌린다 — 예전 ScreenInputRouter와 같다).
    if (!pad.connected) {
        if (state.buttons != 0) {
            CancelGamepadKeys(user);
        }

        state = {};
        return Result<bool>::Success(false);
    }

    const uint32 pressed = pad.buttons & ~state.buttons;
    const uint32 released = state.buttons & ~pad.buttons;
    state.buttons = pad.buttons;
    bool handled = (pressed | released) && RouteGamepadButtons(user, pressed, released, scope);

    // 왼쪽 스틱: 임계값을 넘는 순간 한 번, 그 뒤 반복 간격마다(UE GetNavigationDirectionFromAnalog
    // 83–105행). 간격은 프레임 시각으로 잰다(20.3절). 민 채 이벤트가 끊겨도 AdvanceAnalogRepeats가
    // 프레임마다 잇는다.
    const NavigationConfig& config = GetNavigationConfig(user);
    const float x = pad.axes[static_cast<uint32>(input::GamepadAxis::LeftX)];
    const float y = pad.axes[static_cast<uint32>(input::GamepadAxis::LeftY)];
    const auto direction = config.DirectionFromAnalog(x, y);
    if (!direction) {
        state.analog = {};
        state.analogRepeats = 0;
        return Result<bool>::Success(handled);
    }

    state.analogPressure = math::Max(x < 0 ? -x : x, y < 0 ? -y : y);
    if (state.analog != direction) {
        state.analog = direction;
        state.analogRepeats = 0;
    }

    auto routed = RouteAnalogNavigation(index);
    if (!routed) {
        return routed;
    }

    return Result<bool>::Success(handled || routed.Value());
}

Result<bool> Application::RouteAnalogNavigation(uint32 index) noexcept {
    PadState& state = pads_[index];
    if (!state.analog) {
        return Result<bool>::Success(false);
    }

    const double now = frameTime_.current;
    if (state.analogRepeats != 0 &&
        now - state.analogLast <=
            NavigationConfig::AnalogRepeatInterval(state.analogPressure, state.analogRepeats - 1)) {
        return Result<bool>::Success(false);
    }

    state.analogLast = now;
    ++state.analogRepeats;
    const SharedPtr<Element> scope = state.scoped ? state.scope.Lock() : SharedPtr<Element>{};
    if (state.scoped && !scope) {
        return Result<bool>::Success(false);
    }

    // 스틱 navigation은 키 없는 navigation 이벤트로 초점 경로에 보낸다(초점 요소가 쓸 수 있다).
    const auto event = input::InputEvent::KeyDown(input::Key::None);
    const KeyEvent key{state.user, event, {}, state.analog, NavigationAction::None};
    return RouteKeyEvent(key, scope);
}

void Application::AdvanceAnalogRepeats() noexcept {
    for (uint32 i = 0; i < input::MaxGamepads; ++i) {
        if (pads_[i].analog) {
            (void)RouteAnalogNavigation(i);
        }
    }
}

void Application::CancelGamepadKeys(uint32 user) noexcept {
    auto target = GetFocus(user);
    for (Element* node = target.Get(); node; node = node->Parent()) {
        node->OnKeyCancelled(user, input::Key::None);
    }
}

void Application::SuspendUserInput(uint32 user) noexcept {
    // 어느 키를 누르고 있는지는 요소만 안다. 모든 키를 취소로 알린다(None은 패드 누름이다).
    for (uint32 key = 0; key < static_cast<uint32>(input::KeyCount); ++key) {
        const SharedPtr<Element> target = GetFocus(user);
        for (Element* node = target.Get(); node; node = node->Parent()) {
            node->OnKeyCancelled(user, static_cast<input::Key>(key));
        }
    }

    ClearHover(user);
    ForgetPointer(user);
    for (usize index = 0; index < modifiers_.Size(); ++index) {
        if (modifiers_[index].userId == user) {
            (void)modifiers_.TryRemoveAt(index);
            break;
        }
    }
}

void Application::SyncGamepadState(uint32 user, uint32 index,
                                   const input::GamepadSnapshot& pad) noexcept {
    if (index >= input::MaxGamepads) {
        return;
    }

    PadState& state = pads_[index];
    const uint32 buttons = pad.connected ? pad.buttons : 0;
    // UI가 뗌을 받지 못하므로 눌려 있던 패드 키는 취소로 끝낸다.
    if (state.buttons & ~buttons) {
        CancelGamepadKeys(user);
    }

    state.buttons = buttons;
    const NavigationConfig& config = GetNavigationConfig(user);
    const auto direction =
        pad.connected
            ? config.DirectionFromAnalog(pad.axes[static_cast<uint32>(input::GamepadAxis::LeftX)],
                                         pad.axes[static_cast<uint32>(input::GamepadAxis::LeftY)])
            : Optional<FocusDirection>{};
    // 민 채 넘긴 스틱은 이어지는 방향으로 본다(반복 간격부터 센다).
    if (direction != state.analog) {
        state.analog = direction;
        state.analogRepeats = direction ? 1 : 0;
        state.analogLast = frameTime_.current;
    }
}

void Application::ResetGamepads() noexcept {
    for (auto& pad : pads_) {
        pad = {};
    }
}

Result<void> Application::SetNavigationConfig(uint32 userId,
                                              const NavigationConfig& config) noexcept {
    for (auto& entry : navigationConfigs_) {
        if (entry.user == userId) {
            entry.config = config;
            return Result<void>::Success();
        }
    }

    return navigationConfigs_.TryPushBack({userId, config});
}

const NavigationConfig& Application::GetNavigationConfig(uint32 userId) const noexcept {
    for (const auto& entry : navigationConfigs_) {
        if (entry.user == userId) {
            return entry.config;
        }
    }

    return NavigationConfig::Default();
}

Result<bool> Application::PerformNavigation(uint32 userId, FocusDirection direction,
                                            const SharedPtr<Element>& scope) noexcept {
    constexpr FocusCause cause = FocusCause::Navigation;
    if (direction == FocusDirection::Next || direction == FocusDirection::Previous) {
        const bool forward = direction == FocusDirection::Next;
        // 팝업·modal 범위 안의 Tab은 범위 안에서 돈다.
        return scope ? MoveFocusWithin(userId, scope, forward, true, cause)
                     : MoveFocus(userId, forward, false, cause);
    }

    return Navigate(userId, direction, scope, cause);
}

Result<bool> Application::RouteKey(uint32 userId, const input::InputEvent& event) noexcept {
    return RouteKeyWithin(userId, event, {});
}

Result<bool> Application::RouteKeyWithin(uint32 userId, const input::InputEvent& event,
                                         const SharedPtr<Element>& scope) noexcept {
    EnsureFrame();
    if (event.type != input::InputEventType::KeyDown &&
        event.type != input::InputEventType::KeyUp && event.type != input::InputEventType::Text) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 입력 전처리기가 먼저 본다(44.2절 — 소비하면 수정키·툴팁·명령 상태도 바꾸지 않는다). Text
    // 사건은 보이지 않는다(48.4절 — UE IInputProcessor에 문자 처리기가 없어 입력란 글자를 가로챌
    // 수 없다).
    if (event.type != input::InputEventType::Text &&
        PreviewInput(InputPreview{.pointer = nullptr, .key = &event, .user = userId})) {
        return Result<bool>::Success(true);
    }

    // 끌기 중 Escape는 다른 키 처리보다 먼저 끌기를 취소하고 소비한다(UE SlateApplication.cpp
    // 4992행).
    if (event.type == input::InputEventType::KeyDown && event.key == input::Key::Escape &&
        IsDragging(userId)) {
        CancelDrag(userId);
        return Result<bool>::Success(true);
    }

    // 보조 키만 누를 때는 닫지 않는다(Shift·Ctrl을 누른 채 툴팁을 읽을 수 있게 — UE는 닫는다).
    if (event.type == input::InputEventType::KeyDown && !IsModifierKey(event.key)) {
        CloseToolTip(userId);
    }

    auto chord = UpdateChord(userId, event);
    if (!chord) {
        return Result<bool>::Failure(chord.Error());
    }

    // 끌기 중 수정키가 바뀌면 지금 위치로 Over·커서를 다시 평가한다(Ctrl 복사 전환 — 29.3절). 키는
    // 평소대로도 간다.
    if (event.type != input::InputEventType::Text && IsModifierKey(event.key) &&
        IsDragging(userId)) {
        RefreshDragOver(userId);
    }

    // 키마다 navigation 방향·동작을 사용자의 대응으로 미리 계산한다(Element는 Application을
    // 모른다).
    const NavigationConfig& config = GetNavigationConfig(userId);
    const KeyEvent key{userId, event, chord.Value(), config.DirectionFromKey(event, chord.Value()),
                       config.ActionFromKey(event)};
    return RouteKeyEvent(key, scope);
}

Result<bool> Application::RouteKeyEvent(const KeyEvent& key,
                                        const SharedPtr<Element>& scope) noexcept {
    const uint32 userId = key.user;
    const input::InputEvent& event = key.input;
    const bool down = event.type == input::InputEventType::KeyDown;
    if (down) {
        lastInputUser_ = userId;
    }

    SharedPtr<Element> target = GetFocus(userId);
    // 요소 초점 대신 창 키 대상의 경로로 보내는 키인지다(20.7절).
    bool forWindow = false;
    if (!target || !IsFocusHeldPath(target.Get())) {
        if (target) {
            auto cleared = SetFocus(userId, {});
            if (!cleared) {
                return Result<bool>::Failure(cleared.Error());
            }
        }

        // 초점 요소가 막 사라졌어도 창 키 대상이 이 키부터 받는다. scope 라우팅은 범위의 주인이
        // 정하므로 쓰지 않는다(열린 메뉴의 Escape를 대화상자가 가져가지 않는다).
        target = scope ? SharedPtr<Element>{} : ActiveWindowKeyTarget();
        forWindow = static_cast<bool>(target);
    }

    if (!target) {
        if (down && !scope && ProcessCommands(nullptr, key.chord, event.repeat)) {
            return Result<bool>::Success(true);
        }

        // 창 초점이면 창이 navigation 키를 바꾼다(UE SWindow::SupportsKeyboardFocus — 20.7절).
        // Tab은 첫 대상, Shift+Tab은 마지막 대상으로 가고(UE는 Shift+Tab에 머문다 — 47.6절 차이
        // 테이블), 방향키는 출발 기하가 없어 옮기지 않는다(UE와 같다). 창 초점은 scope 없는
        // 라우팅만 쓴다 — scope 라우팅(화면·팝업)은 처리 안 됨으로 돌려 범위의 주인이 정한다(20.8절
        // 화면 초점 규칙, 게임 입력). 초점이 전혀 없으면 전역 명령만이다.
        if (!down || !key.navigation || scope || !HasWindowFocus(userId)) {
            return Result<bool>::Success(false);
        }

        return NavigateFromWindow(userId, *key.navigation);
    }

    Array<SharedPtr<Element>> path(allocator_);
    if (scope && !target->IsWithin(*scope)) {
        return Result<bool>::Success(false);
    }

    auto pathResult = BuildPath(target.Get(), scope ? scope : root_, path);
    if (!pathResult) {
        return Result<bool>::Failure(pathResult.Error());
    }

    // 비활성이 된 보유자(20.5절)면 막힌 부분(맨 위 비활성 요소부터 잎까지)은 키를 받지 않는다 —
    // path는 잎부터 루트 순서다.
    usize firstActive = 0;
    for (usize i = 0; i < path.Size(); ++i) {
        if (!path[i]->IsEnabled()) {
            firstActive = i + 1;
        }
    }

    if (down) {
        for (usize i = path.Size(); i > firstActive; --i) {
            if (path[i - 1]->OnPreviewKeyChord(userId, event, key.chord)) {
                return Result<bool>::Success(true);
            }
        }
    }

    for (usize i = firstActive; i < path.Size(); ++i) {
        if (down && ProcessCommands(path[i].Get(), key.chord, event.repeat)) {
            return Result<bool>::Success(true);
        }

        const KeyReply reply = path[i]->OnKeyEvent(key);
        if (const auto& direction = reply.Navigation()) {
            // navigation 응답이면 라우팅을 멈추고(조상은 키를 받지 않는다) 탐색한다. 찾지 못해도
            // 키는 처리된 것이다(UE FReply::SetNavigation).
            if (forWindow) {
                return NavigateFromWindow(userId, *direction);
            }

            auto navigated = PerformNavigation(userId, *direction, scope);
            return navigated ? Result<bool>::Success(true) : Move(navigated);
        }

        if (reply.IsHandled()) {
            return Result<bool>::Success(true);
        }
    }

    if (down && !scope && ProcessCommands(nullptr, key.chord, event.repeat)) {
        return Result<bool>::Success(true);
    }

    // 경로의 아무도 바꾸지 않은 navigation 키는 창이 바꾼다(초점 받는 조상이 없는 초점 요소,
    // 비활성이 된 보유자 — UE SWindow::OnKeyDown, 20.7절). scope는 그 범위의 창이다.
    if (!down || !key.navigation) {
        return Result<bool>::Success(false);
    }

    if (forWindow) {
        return NavigateFromWindow(userId, *key.navigation);
    }

    auto navigated = PerformNavigation(userId, *key.navigation, scope);
    return navigated ? Result<bool>::Success(true) : Move(navigated);
}

void Application::CancelAllPointers() noexcept {
    if (cancelling_) {
        return;
    }

    // 입력이 끊기면 끌기·감지도 취소한다(29.3절).
    CancelDrags({});
    cancelling_ = true;
    while (captures_.Size() != 0) {
        ReleaseCapture(captures_[0].source, captures_[0].userId, captures_[0].pointerId);
    }

    ReleaseTouchHover();
    cancelling_ = false;
    DrainDeferredReleases();
}

void Application::CancelPointers(PointerSource source) noexcept {
    if (cancelling_) {
        return;
    }

    CancelDrags(source);
    cancelling_ = true;
    usize index = 0;
    while (index < captures_.Size()) {
        if (captures_[index].source == source) {
            ReleaseCapture(source, captures_[index].userId, captures_[index].pointerId);
        } else {
            ++index;
        }
    }

    // 끊긴 손가락은 hover도 없다. 커서는 자리에 남으므로 그대로 둔다(20.14절).
    if (source == PointerSource::Touch) {
        ReleaseTouchHover();
    }

    cancelling_ = false;
    DrainDeferredReleases();
}

Result<bool> Application::RoutePointer(const PointerEvent& event) noexcept {
    return RoutePointerWithin(event, {});
}

Result<bool> Application::RoutePointerWithin(const PointerEvent& event,
                                             const SharedPtr<Element>& scope) noexcept {
    return RoutePointerImpl(event, scope, false);
}

Result<bool> Application::SynthesizePointerMoves() noexcept {
    if (!root_ || !hitGrid_.HasSnapshot()) {
        return Result<bool>::Success(false);
    }

    bool sent = false;
    // 보내는 동안 콜백이 기억을 바꿀 수 있어(입력 끊김 등) 매번 앞에서부터 남은 항목을 찾는다.
    // 처리한 항목은 판을 맞추므로 다시 고르지 않는다. 처음 항목 수를 상한으로 둔다.
    const usize limit = pointerMemory_.Size();
    for (usize pass = 0; pass < limit; ++pass) {
        usize i = 0;
        while (i < pointerMemory_.Size() && !pointerMemory_[i].stale &&
               pointerMemory_[i].gridRevision == hitGrid_.Revision() &&
               pointerMemory_[i].paintRevision == PointerPaintRevision(pointerMemory_[i])) {
            ++i;
        }

        if (i == pointerMemory_.Size()) {
            break;
        }

        // 보내기 전에 맞춰 둔다(보내다 실패하거나 일찍 끝나도 같은 항목을 다시 고르지 않는다).
        ResolvePointer(pointerMemory_[i].user);
        const PointerMemory memory = pointerMemory_[i];
        auto scope = memory.scope.Lock();
        if (memory.scoped && !scope) {
            (void)pointerMemory_.TryRemoveAt(i);
            continue;
        }

        // 끌어 놓기 중이면 DT2(36.10절)가 경로를 다시 구한다.
        if (IsDragging(memory.user)) {
            continue;
        }

        PointerEvent event{PointerEventType::Move, memory.position, memory.pointerId, memory.user};
        auto routed = RoutePointerImpl(event, scope, true);
        if (!routed) {
            return routed;
        }

        // 합성 이동이 부른 Move 처리기의 다시 그리기로는 다시 합성하지 않는다(20.14절 — 이동마다
        // 다시 그리는 요소가 프레임마다 합성을 되풀이하지 않게).
        ResolvePointer(memory.user);
        sent = true;
    }

    return Result<bool>::Success(sent);
}

bool Application::HasPendingPointerSynthesis() const noexcept {
    if (!root_ || !hitGrid_.HasSnapshot()) {
        return false;
    }

    for (const auto& memory : pointerMemory_) {
        if (memory.stale || memory.gridRevision != hitGrid_.Revision() ||
            memory.paintRevision != PointerPaintRevision(memory)) {
            return true;
        }
    }

    return false;
}

uint64 Application::PointerPaintRevision(const PointerMemory& memory) const noexcept {
    if (memory.scoped) {
        const auto scope = memory.scope.Lock();
        return scope ? scope->SubtreePaintRevision() : 0;
    }

    return root_ ? root_->SubtreePaintRevision() : 0;
}

void Application::ResolvePointer(uint32 user) noexcept {
    for (auto& memory : pointerMemory_) {
        if (memory.user == user) {
            memory.gridRevision = hitGrid_.Revision();
            memory.paintRevision = PointerPaintRevision(memory);
            memory.stale = false;
            return;
        }
    }
}

void Application::ForgetPointer(uint32 user) noexcept {
    for (usize i = 0; i < pointerMemory_.Size(); ++i) {
        if (pointerMemory_[i].user == user) {
            (void)pointerMemory_.TryRemoveAt(i);
            return;
        }
    }
}

Result<void> Application::RememberPointer(const PointerEvent& event,
                                          const SharedPtr<Element>& scope) noexcept {
    if (event.source != PointerSource::Mouse) {
        return Result<void>::Success();
    }

    usize index = 0;
    while (index < pointerMemory_.Size() && pointerMemory_[index].user != event.userId) {
        ++index;
    }

    if (event.type == PointerEventType::Cancel) {
        if (index < pointerMemory_.Size()) {
            (void)pointerMemory_.TryRemoveAt(index);
        }

        return Result<void>::Success();
    }

    const PointerMemory memory{event.userId,
                               event.pointerId,
                               event.position,
                               WeakPtr<Element>(scope),
                               static_cast<bool>(scope),
                               0,
                               0,
                               true};
    if (index < pointerMemory_.Size()) {
        pointerMemory_[index] = memory;
        return Result<void>::Success();
    }

    return pointerMemory_.TryPushBack(memory);
}

Result<bool> Application::RoutePointerImpl(const PointerEvent& routed,
                                           const SharedPtr<Element>& scope,
                                           bool synthetic) noexcept {
    // 잠근 capture면 이동량을 채운다(아래 capture 찾기). 그 밖에는 이동량이 없다.
    PointerEvent event = routed;
    event.hasDelta = false;
    event.delta = {};
    if (event.type == PointerEventType::Down) {
        lastInputUser_ = event.userId;
    }

    EnsureFrame();
    TrackPointerButtons(event);
    if (cancelling_) {
        return Result<bool>::Failure(ErrorCode::Busy);
    }

    // 손가락이 떨어지면 그 hover도 끝난다(20.18절). 처리기를 부른 뒤에 알리고, 전처리기가
    // 삼켰거나 오류로 끝난 사건도 같다.
    const bool touchEnds =
        event.source == PointerSource::Touch &&
        (event.type == PointerEventType::Up || event.type == PointerEventType::Cancel);
    ROCKS_ON_SCOPE_EXIT {
        if (touchEnds) {
            ClearHover(event.source, event.userId, event.pointerId);
        }
    };

    // 입력 전처리기가 먼저 본다(44.2절 — 소비하면 아무 상태도 바꾸지 않는다). 합성 이동은
    // 전처리기를 거치지 않는다(UE ProcessMouseMoveEvent 6399행, 20.14절). 실제 사건은 먼저 "다시
    // 구함"으로 기억하고 hover를 구한 직후 판을 적는다. 삼킨 사건이나 경로로 보내기 전에 끝난
    // 사건은 다음 합성 이동이 hover를 구한다.
    if (!synthetic) {
        auto remembered = RememberPointer(event, scope);
        if (!remembered) {
            return Result<bool>::Failure(remembered.Error());
        }
    }

    if (!synthetic &&
        PreviewInput(InputPreview{.pointer = &event, .key = nullptr, .user = event.userId})) {
        return Result<bool>::Success(true);
    }

    SharedPtr<Element> root = scope ? scope : root_;
    if (!root || (scope && !IsFocusablePath(scope.Get()))) {
        return Result<bool>::Success(false);
    }

    // 끄는 포인터의 이동·시작 버튼 놓음·취소는 끌기 라우팅이다(Docs/Design/UiToolkit 29.3절). 누름·
    // 휠·다른 버튼의 놓음은 평소대로 간다(그 버튼으로 잡은 capture가 놓음을 받는다).
    if (IsDragPointerEvent(event)) {
        return RouteDragPointer(event);
    }

    // 감지는 라우팅보다 먼저다(UE SlateApplication.cpp 5705–5728행). 시작하지 않으면 그 이동은
    // 평소대로 captor에 간다. 합성 이동은 감지하지 않는다(5705행).
    if (event.type == PointerEventType::Move && !synthetic) {
        auto detected = DetectDrag(event, root);
        if (!detected) {
            return Result<bool>::Failure(detected.Error());
        }

        if (detected.Value()) {
            return Result<bool>::Success(true);
        }
    } else if (event.type == PointerEventType::Up) {
        ClearDragDetect(event.source, event.userId, event.pointerId, event.button);
    } else if (event.type == PointerEventType::Cancel) {
        ClearDragDetect(event.source, event.userId, event.pointerId);
    }

    SharedPtr<Element> captured;
    Vec2 pressPosition{};
    bool allowTouchPan = false;
    bool cursorLocked = false;
    bool releaseOnUp = event.source == PointerSource::Touch;
    for (usize i = 0; i < captures_.Size(); ++i) {
        if (captures_[i].source == event.source && captures_[i].userId == event.userId &&
            captures_[i].pointerId == event.pointerId) {
            captured = captures_[i].target.Lock();
            pressPosition = captures_[i].pressPosition;
            allowTouchPan = captures_[i].allowTouchPan;
            releaseOnUp = releaseOnUp || captures_[i].button == event.button;
            // 끄는 동안 잠근 capture: Move에 이동량을 싣는다. 창이 잰 값(relative)이 있으면 그대로,
            // 없으면(서비스 없음·잠금 실패) 직전 위치와의 차이다(23.5절).
            if (captures_[i].cursorLocked) {
                cursorLocked = true;
                if (event.type == PointerEventType::Move) {
                    event.hasDelta = true;
                    event.delta =
                        routed.hasDelta ? routed.delta : event.position - captures_[i].lastPosition;
                }

                if (!routed.hasDelta) {
                    captures_[i].lastPosition = event.position;
                }
            }

            if (!captured) {
                ReleaseCapture(event.source, event.userId, event.pointerId);
            }
            break;
        }
    }

    // 분리된 Element가 이전 capture를 계속 받지 않도록 현재 루트 소속을 확인한다.
    if (captured && (!IsFocusablePath(captured.Get()) || (scope && !captured->IsWithin(*scope)))) {
        captured.Reset();
        ReleaseCapture(event.source, event.userId, event.pointerId);
    }

    // 닿은 손가락의 hover는 이동에서만 여기서 구한다. 누름은 처리기 뒤에 들어오고, 뗌은 처리기 뒤에
    // 나간다(20.18절).
    const bool updatesHover =
        event.source == PointerSource::Mouse ||
        (event.source == PointerSource::Touch && event.type == PointerEventType::Move);
    SharedPtr<Element> recorded;
    Element* hit = nullptr;
    if (!captured || updatesHover) {
        if (hitGrid_.HasSnapshot()) {
            recorded = hitGrid_.Find(event.position, *root);
            hit = recorded.Get();
        } else {
            // 아직 첫 프레임을 그리지 않은 호스트에서는 직접 지정한 Geometry를 쓴다.
            hit = root->HitTest(event.position);
        }
    }

    // 끄는 동안 잠갔으면 hover·툴팁을 멈춘다(커서가 보이지 않는다 — 23.5절). 끌어 놓기 중인
    // 사용자도 멈춘다(29.3절 — 끝나면 다시 구한다).
    const bool dragging = IsDragging(event.userId);
    if (updatesHover && !cursorLocked && !dragging) {
        const uint64 previousHoverVersion = hoverVersion_;
        // capture 중에는 captor 경로(captor와 조상)에 든 요소만 들어옴·나감을 받는다(UE
        // RoutePointerMoveEvent 5800–5832행). 두 경로 모두 루트에서 이어지므로 겹치는 부분은 맞은
        // 요소와 captor의 가장 깊은 공통 조상까지다. 목록처럼 터치 팬을 기다리려고 자손 대신 잡은
        // capture는 UE에 없다. 팬이 시작될 때까지 captor 안에서는 맞은 요소를 그대로 쓴다(20.18절).
        Element* hovered = hit;
        const bool waitsForPan = allowTouchPan && event.source == PointerSource::Touch;
        if (captured && !(waitsForPan && hovered && hovered->IsWithin(*captured))) {
            while (hovered && !captured->IsWithin(*hovered)) {
                hovered = hovered->Parent();
            }
        }

        auto updated =
            UpdateHover(event.source, event.userId, event.pointerId,
                        event.type == PointerEventType::Cancel ? nullptr : hovered, root);
        if (!updated) {
            return Result<bool>::Failure(updated.Error());
        }

        // 이 자리의 hover를 지금 판으로 구했다(들어옴·나감 통지의 다시 그리기까지 든다).
        if (event.source == PointerSource::Mouse) {
            ResolvePointer(event.userId);
        }

        if (!root_ || (scope ? !IsFocusablePath(scope.Get()) : root != root_)) {
            return Result<bool>::Success(false);
        }

        // 진입/이탈 콜백에서 트리가 바뀔 수 있다. 같은 경로 위의 이동은 한 번만 조회한다.
        if (previousHoverVersion != hoverVersion_) {
            if (hitGrid_.HasSnapshot()) {
                recorded = hitGrid_.Find(event.position, *root);
                hit = recorded.Get();
            } else {
                hit = root->HitTest(event.position);
            }
        }
    }

    if (event.source == PointerSource::Mouse && !cursorLocked && !dragging) {
        // 툴팁은 비활성 요소도 띄운다 — 활성을 무시한 대상으로 본다(UE SlateUser.cpp 1351행).
        SharedPtr<Element> tipRecorded;
        Element* tipHit = hit;
        if (!captured) {
            if (hitGrid_.HasSnapshot()) {
                tipRecorded = hitGrid_.Find(event.position, *root, true);
                tipHit = tipRecorded.Get();
            } else {
                tipHit = root->HitTest(event.position, true);
            }
        }

        ObserveToolTip(event, tipHit, root);
        // 마지막 툴팁을 닫으면 임시 루트가 해제된다. 같은 누름은 원래 화면에 계속 전달한다.
        if (!scope && root != root_) {
            root = root_;
            if (!root) {
                return Result<bool>::Success(false);
            }

            recorded.Reset();
            hit = root->HitTest(event.position);
        }
    }

    // 누름 관찰자(메뉴·메뉴 막대·서랍의 바깥 누름 닫기)는 누름을 경로로 보내고 초점까지 정한 뒤
    // 본다(UE 메뉴 stack이 누름 뒤 초점 바뀜으로 닫는 순서 — 20.15절). 누름은 아래 요소에 그대로
    // 간다. 안·밖 판정에 쓰는 누름 경로는 라우팅 전에 잡는다(처리기가 메뉴를 닫아 층이 해제되어도
    // 그대로다). 이 누름을 보내는 동안 붙은 관찰자(그 누름이 연 메뉴)는 뺀다.
    const bool notifyPress = event.type == PointerEventType::Down && !captured && !synthetic &&
                             !pressObservers_.IsEmpty();
    Array<SharedPtr<Element>> pressPath(allocator_);
    bool pressReady = false;
    uint64 pressCutoff = 0;
    if (notifyPress) {
        SharedPtr<Element> pressed = recorded;
        if (!pressed && hit) {
            pressed = hit == root.Get() ? root
                      : hit->Parent()   ? hit->Parent()->FindChild(hit)
                                        : SharedPtr<Element>{};
        }

        auto built = BuildPressPath(pressed, pressPath);
        pressReady = static_cast<bool>(built);
        if (!pressReady) {
            // 바깥 누름 닫기만 빠진다(잘못 닫지 않게 알리지 않는다).
            Log::Error(
                LogUiApplication,
                "The press path could not be built ({Error}); menus stay open for this press",
                ErrorCodeName(built.Error()));
        }

        pressCutoff = nextPressObserver_;
    }

    // 빈 곳 누름이 요소 초점을 쥐었는지다(아래 초점 고르기가 정한다).
    bool emptyPressKeptFocus = false;
    ROCKS_ON_SCOPE_EXIT {
        if (pressReady) {
            NotifyPressObservers(event, pressPath.View(), pressCutoff);
        }

        // 쥔 초점이 관찰자가 닫은 메뉴 안이라 경로를 잃었으면 창이 초점을 가진다(UE는 빈 곳
        // 누름에서 창이 초점을 가져가 메뉴가 닫힌다 — 47장 MenuOutsideEmpty).
        // 만료된 항목도 쥔 초점이 아니다. scope 라우팅은 창 초점을 만들지 않는다(20.7절).
        if (emptyPressKeptFocus) {
            const auto kept = GetFocus(event.userId);
            if (!kept || !IsFocusHeldPath(kept.Get())) {
                if (auto cleared = SetFocus(event.userId, {}); !cleared) {
                    Log::Warning(LogUiApplication,
                                 "The focus inside a closed menu could not be cleared: {Error}",
                                 ErrorCodeName(cleared.Error()));
                } else if (!scope) {
                    GrantWindowFocus(event.userId);
                }
            }
        }
    };

    // 합성 이동은 captor에 보내지 않는다(UE 5873–5878행 — hover만 위에서 고쳤다).
    if (synthetic && captured) {
        return Result<bool>::Success(false);
    }

    if (captured && captured->IsInputPathActive(*root, true)) {
        hit = captured.Get();
    } else if (captured && event.source != PointerSource::Mouse) {
        // 잡힌 손가락 아래 요소는 hover만 정한다. 잡은 요소가 입력을 못 받으면 아무 데도 가지
        // 않는다.
        hit = nullptr;
    }

    if (hit == nullptr) {
        return Result<bool>::Success(false);
    }

    Array<SharedPtr<Element>> path(allocator_);
    auto pathResult = BuildPath(hit, root, path);
    if (!pathResult) {
        return Result<bool>::Failure(pathResult.Error());
    }

    // 이벤트 전달 후 capture 요청을 저장할 공간을 미리 확보한다.
    auto reserved = captures_.TryEnsureCapacity(captures_.Size() + 1);
    if (!reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    // Up의 reply가 capture를 요청하면(풀기 없이) 그 Up에서 capture를 풀지 않는다(UE 놓음 reply의
    // CaptureMouse — 스포이드가 누르고 놓아 켠 뒤 다음 놓음까지 포인터를 쥔다, 25.8절).
    bool keptOnUp = false;
    auto applyReply = [&](const PointerReply& reply,
                          const SharedPtr<Element>& target) noexcept -> Result<void> {
        // 놓을 자리는 capture를 풀기 전에 기억한다(같은 reply의 releaseCapture가 그 자리를 쓴다).
        if (reply.releaseCursorAt) {
            StoreCursorRelease(event, target, reply.releaseCursorAt.Value());
        }

        if (reply.releaseCapture) {
            ReleaseCapture(event.source, event.userId, event.pointerId);
        } else if (reply.capture) {
            if (!IsFocusablePath(target.Get())) {
                target->OnPointerCaptureLost(event.source, event.userId, event.pointerId);
                return Result<void>::Success();
            }

            auto stored = SetCapture(event, target, reply.allowTouchPan);
            if (!stored) {
                return stored;
            }

            // 잡은 순간 captor 경로 밖 hover 요소가 나간다(UE ProcessReply 3497–3535행). 끌어 놓기
            // 중이거나 잠근 capture면 hover를 멈춰 두었다(29.3절, 23.5절).
            if (!cursorLocked && !IsDragging(event.userId)) {
                auto narrowed = NarrowHoverToCaptor(event, *target, root);
                if (!narrowed) {
                    return narrowed;
                }
            }

            keptOnUp = keptOnUp || event.type == PointerEventType::Up;
        }

        if (reply.lockCursor && !reply.releaseCapture) {
            LockCaptureCursor(event, target);
        }

        // 끌기는 OnDragDetected reply만 시작한다(29.2절).
        if (reply.beginDrag) {
            DiscardDrag(SharedPtr<DragOperation>(reply.beginDrag),
                        "only an OnDragDetected reply can begin a drag");
        }

        if (reply.detectDrag && reply.handled && event.type == PointerEventType::Down) {
            RecordDragDetect(event, target);
        }

        return Result<void>::Success();
    };

    const uint64 focusBefore = focusVersion_;
    bool handled = false;
    if (captured && allowTouchPan && event.source == PointerSource::Touch &&
        event.type == PointerEventType::Move) {
        for (const auto& candidate : path) {
            const auto reply = candidate->OnTouchPan(event, pressPosition);
            if (!reply.capture) {
                continue;
            }

            auto applied = applyReply(reply, candidate);
            if (!applied) {
                return Result<bool>::Failure(applied.Error());
            }

            auto cancelled = event;
            cancelled.type = PointerEventType::Cancel;
            for (const auto& previous : path) {
                previous->OnPointerReleaseInPath(cancelled);
            }

            handled = true;
            break;
        }
    }

    if (event.type == PointerEventType::Up || event.type == PointerEventType::Cancel) {
        for (usize i = path.Size(); i > 0; --i) {
            path[i - 1]->OnPointerReleaseInPath(event);
        }
    }

    bool previewHandled = false;
    if (event.type == PointerEventType::Down) {
        for (usize i = captured ? 1 : path.Size(); i > 0; --i) {
            const PointerReply reply = path[i - 1]->OnPreviewPointerDown(event);
            auto applied = applyReply(reply, path[i - 1]);
            if (!applied) {
                return Result<bool>::Failure(applied.Error());
            }

            if (reply.handled) {
                handled = true;
                previewHandled = true;
                break;
            }
        }
    }

    if (!handled) {
        for (usize i = 0; i < path.Size(); ++i) {
            const PointerReply reply = path[i]->OnPointerEvent(event);
            auto applied = applyReply(reply, path[i]);
            if (!applied) {
                return Result<bool>::Failure(applied.Error());
            }

            if (reply.handled) {
                handled = true;
                break;
            }

            // capture된 휠은 소유자 경로를 bubble하고, 나머지는 소유자에게 직접 전달한다.
            if (captured && event.type != PointerEventType::Wheel) {
                break;
            }
        }
    }

    // 손가락의 누름은 처리기 다음에 들어온다(UE SlateApplication.cpp 5466–5481행 — 20.18절).
    // 들어옴이 메뉴를 바꾸는 요소가 있어 순서가 뒤집히면 같은 누름이 방금 연 메뉴를 닫는다.
    if (event.source == PointerSource::Touch && event.type == PointerEventType::Down &&
        !previewHandled && !IsDragging(event.userId)) {
        auto entered = EnterTouchHover(event, path.View(), root);
        if (!entered) {
            return Result<bool>::Failure(entered.Error());
        }
    }

    // 이벤트 처리 중 focus가 바뀌지 않았다면 경로에서 가장 안쪽의 focus 가능 Element를 고른다.
    if (event.type == PointerEventType::Down && focusVersion_ == focusBefore) {
        bool chosen = false;
        for (usize i = 0; i < path.Size(); ++i) {
            if (path[i]->SupportsKeyboardFocus() && IsFocusablePath(path[i].Get())) {
                auto focused = SetFocus(event.userId, path[i], FocusCause::Pointer);
                if (!focused) {
                    return Result<bool>::Failure(focused.Error());
                }

                chosen = true;
                break;
            }
        }

        // 빈 곳을 눌러도 초점은 두되 마우스 사용으로 바뀌었으니 외곽선은 끈다(UE는 창이 초점을
        // 가져가 외곽선이 사라진다 — SWindow.cpp 1783행. Rocks는 편집 중인 값의 확정을 피하려고
        // 초점은 유지한다 — 47.6절 차이 테이블).
        // 초점 요소를 다시 정하지 않고(누름 중 떨어져 나갔거나 초점을 못 받게 됐을 수 있다) 원인을
        // Pointer로 바꾸고 외곽선만 끈다 — 외형 정리라 실패할 길이 없다.
        if (!chosen) {
            bool held = false;
            for (auto& entry : focus_) {
                if (entry.userId != event.userId) {
                    continue;
                }

                held = true;
                entry.cause = FocusCause::Pointer;
                entry.outlineSuspended = false;
                if (entry.outline) {
                    entry.outline = false;
                    if (auto current = entry.target.Lock()) {
                        current->SetFocusOutlineVisible(false);
                    }
                }

                break;
            }

            // 요소 초점이 없으면 창이 초점을 가진다(UE와 같다 — 20.7절). scope 라우팅(화면·팝업)은
            // 창 초점을 만들지 않는다 — 범위의 주인이 초점을 정한다(20.8절). 쥔 초점은 이 누름이
            // 닫는 메뉴 안이거나 만료됐을 수 있다 — 누름 관찰자 뒤에 다시 본다(위
            // ROCKS_ON_SCOPE_EXIT).
            if (held) {
                emptyPressKeptFocus = true;
            } else if (!scope) {
                GrantWindowFocus(event.userId);
            }
        }
    }

    if ((event.type == PointerEventType::Up && releaseOnUp && !keptOnUp) ||
        event.type == PointerEventType::Cancel) {
        ReleaseCapture(event.source, event.userId, event.pointerId);
    }

    return Result<bool>::Success(handled);
}

bool Application::IsFocusablePath(const Element* element) const noexcept {
    return root_ && element && element->IsInputPathActive(*root_, false);
}

bool Application::IsFocusHeldPath(const Element* element) const noexcept {
    return root_ && element && element->IsInputPathActive(*root_, false, false);
}

void Application::SyncDisabledHolder(Focus& focus, Element& target) noexcept {
    // 비활성 보유자는 외곽선을 그리지 않는다(20.5절). 다시 활성이 되면 그 원인대로 켠다.
    // 활성 변화는 사용자마다 한 번 알린다 — 보유자가 문자 입력 같은 활성 동안의 일을 멈추고
    // 다시 잇는다(EditableText의 IME). 호출자가 focusChanging_을 켜 두어 알림 안의 SetFocus는
    // Busy로 거절된다.
    const bool enabled = IsFocusablePath(&target);
    if (!enabled) {
        if (focus.outline) {
            focus.outline = false;
            focus.outlineSuspended = true;
            target.SetFocusOutlineVisible(false);
        }

        if (!focus.holderDisabled) {
            focus.holderDisabled = true;
            target.OnFocusHolderEnabledChanged(focus.userId, false);
        }

        return;
    }

    if (focus.outlineSuspended) {
        focus.outlineSuspended = false;
        focus.outline = true;
        target.SetFocusOutlineVisible(true);
    }

    if (focus.holderDisabled) {
        focus.holderDisabled = false;
        target.OnFocusHolderEnabledChanged(focus.userId, true);
    }
}

Result<void> Application::BuildPath(Element* target, const SharedPtr<Element>& root,
                                    Array<SharedPtr<Element>>& path) const noexcept {
    for (Element* current = target; current != nullptr; current = current->Parent()) {
        Element* parent = current->Parent();
        if (current != root.Get() && parent == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        SharedPtr<Element> keep = current == root.Get() ? root : parent->FindChild(current);
        if (!keep) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto added = path.TryPushBack(keep);
        if (!added) {
            return added;
        }

        if (current == root.Get()) {
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

bool Application::HasFocus(const Element& target) const noexcept {
    for (const auto& entry : focus_) {
        if (entry.target.Lock().Get() == &target) {
            return true;
        }
    }

    return false;
}

bool Application::IsFocusWithin(const Element& target) const noexcept {
    for (const auto& entry : focus_) {
        const auto holder = entry.target.Lock();
        if (holder && holder->IsWithin(target)) {
            return true;
        }
    }

    return false;
}

Result<void> Application::BuildFocusPath(uint32 user, Element& holder,
                                         Array<WeakPtr<Element>>& path) noexcept {
    Array<SharedPtr<Element>> nodes(allocator_);
    if (auto built = BuildPath(&holder, root_, nodes); !built) {
        return built;
    }

    if (auto reserved = path.TryReserve(nodes.Size()); !reserved) {
        return reserved;
    }

    for (const SharedPtr<Element>& node : nodes) {
        (void)path.TryPushBack(WeakPtr<Element>(node));
    }

    for (const FocusPath& entry : focusPaths_) {
        if (entry.user == user) {
            return Result<void>::Success();
        }
    }

    return focusPaths_.TryPushBack(FocusPath{user, Array<WeakPtr<Element>>(allocator_)});
}

void Application::SwitchFocusPath(uint32 user, Array<WeakPtr<Element>>&& next) noexcept {
    usize index = 0;
    while (index < focusPaths_.Size() && focusPaths_[index].user != user) {
        ++index;
    }

    // 자리가 없으면 초점을 받은 적이 없는 사용자다(BuildFocusPath가 자리를 잡는다).
    if (index == focusPaths_.Size()) {
        return;
    }

    // 알림 안의 초점 변경은 Busy이거나 미뤄지므로 도는 동안 기록이 바뀌지 않는다.
    const Array<WeakPtr<Element>> previous = Move(focusPaths_[index].path);
    focusPaths_[index].path = Move(next);
    const Array<WeakPtr<Element>>& current = focusPaths_[index].path;
    usize exits = previous.Size();
    usize enters = current.Size();
    while (exits != 0 && enters != 0) {
        const SharedPtr<Element> shared = previous[exits - 1].Lock();
        if (!shared || shared != current[enters - 1].Lock()) {
            break;
        }

        --exits;
        --enters;
    }

    for (usize i = 0; i < exits; ++i) {
        if (const SharedPtr<Element> node = previous[i].Lock()) {
            node->OnFocusWithinChanged(user, false);
        }
    }

    for (usize i = 0; i < enters; ++i) {
        if (const SharedPtr<Element> node = current[i].Lock()) {
            node->OnFocusWithinChanged(user, true);
        }
    }

    const SharedPtr<Element> focused = current.IsEmpty() ? SharedPtr<Element>{} : current[0].Lock();
    for (usize i = current.Size(); focused && i != 0; --i) {
        if (const SharedPtr<Element> node = current[i - 1].Lock()) {
            node->OnFocusMovedWithin(user, *focused);
        }
    }
}

void Application::SyncFocusPath(uint32 user, Element& holder) noexcept {
    for (const FocusPath& entry : focusPaths_) {
        if (entry.user != user) {
            continue;
        }

        const Element* node = &holder;
        usize matched = 0;
        while (node && matched < entry.path.Size() && entry.path[matched].Lock().Get() == node) {
            ++matched;
            node = node == root_.Get() ? nullptr : node->Parent();
        }

        if (!node && matched == entry.path.Size()) {
            return;
        }

        break;
    }

    Array<WeakPtr<Element>> path(allocator_);
    if (auto built = BuildFocusPath(user, holder, path); !built) {
        // 기록이 옛 경로로 남아 다음 정리 때 다시 맞춘다.
        Log::Warning(LogUiApplication, "A focus path could not be rebuilt: {Error}",
                     ErrorCodeName(built.Error()));
        return;
    }

    SwitchFocusPath(user, Move(path));
}

void Application::ClearAllFocus() noexcept {
    if (focusChanging_) {
        return;
    }

    focusChanging_ = true;
    ++focusVersion_;
    windowFocus_.Clear();
    while (focus_.Size() != 0) {
        const uint32 userId = focus_[0].userId;
        SharedPtr<Element> previous = focus_[0].target.Lock();
        const bool outline = focus_[0].outline;
        (void)focus_.TryRemoveAt(0);
        if (previous && outline) {
            previous->SetFocusOutlineVisible(false);
        }

        if (previous) {
            previous->OnFocusLost(userId);
        }

        SwitchFocusPath(userId, Array<WeakPtr<Element>>(allocator_));
    }

    focusChanging_ = false;
    DrainDeferredReleases();
}

void Application::ReleaseInputForSubtree(const Element& subtree) noexcept {
    ReleaseInactiveTargets(&subtree);
}

void Application::ReleaseInactiveTargets(const Element* releasing) noexcept {
    if (cancelling_ || focusChanging_) {
        // 재진입이다 — 버리지 않고 놓을 항목을 지금 골라 두었다가 바깥 정리가 끝날 때 놓는다(RF1).
        // 재진입 아닌 정리처럼 만료·비활성 대상도 함께 놓도록 대상 없는 정리도 예약한다.
        deferredSweep_ = true;
        if (!releasing) {
            return;
        }

        for (const Capture& capture : captures_) {
            const auto target = capture.target.Lock();
            if (target && target->IsWithin(*releasing) &&
                !deferredCaptures_.TryPushBack(
                    {capture.source, capture.userId, capture.pointerId, capture.target})) {
                // 고르지 못하면 다음 대상 없는 정리가 활성 아닌 대상만 잡는다 — 원인을 남긴다.
                Log::Warning(LogUiApplication, "A deferred capture release could not be recorded");
            }
        }

        for (const Focus& focus : focus_) {
            const auto target = focus.target.Lock();
            if (target && target->IsWithin(*releasing) &&
                !deferredFocus_.TryPushBack({focus.userId, focus.target})) {
                Log::Warning(LogUiApplication, "A deferred focus release could not be recorded");
            }
        }

        return;
    }

    // 페이지 교체나 자식 제거 후 다음 입력이 없어도 눌림 상태를 정리한다.
    cancelling_ = true;
    for (usize i = 0; i < captures_.Size();) {
        const auto target = captures_[i].target.Lock();
        if (!target || (releasing && target->IsWithin(*releasing)) ||
            !IsFocusablePath(target.Get())) {
            ReleaseCapture(captures_[i].source, captures_[i].userId, captures_[i].pointerId);
        } else {
            ++i;
        }
    }

    cancelling_ = false;

    focusChanging_ = true;
    for (usize i = 0; i < focus_.Size();) {
        const auto target = focus_[i].target.Lock();
        // 비활성이 된 보유자는 초점을 쥔다(UE와 같다 — 20.5절). capture는 위에서 풀었다.
        if (target && !(releasing && target->IsWithin(*releasing)) &&
            IsFocusHeldPath(target.Get())) {
            SyncDisabledHolder(focus_[i], *target);
            SyncFocusPath(focus_[i].userId, *target);
            ++i;
            continue;
        }

        const uint32 userId = focus_[i].userId;
        const bool outline = focus_[i].outline;
        (void)focus_.TryRemoveAt(i);
        ++focusVersion_;
        if (target && outline) {
            target->SetFocusOutlineVisible(false);
        }

        if (target) {
            target->OnFocusLost(userId);
        }

        // 보유자가 이미 없어졌어도 남은 조상은 알림을 받는다.
        SwitchFocusPath(userId, Array<WeakPtr<Element>>(allocator_));
    }

    focusChanging_ = false;
    DrainDeferredReleases();
}

void Application::DrainDeferredReleases() noexcept {
    if (cancelling_ || focusChanging_) {
        return;
    }

    // 처리 중(콜백) 새로 미룬 것까지 비운다 — 한 번에 꺼내 놓고 다시 본다.
    while (!deferredCaptures_.IsEmpty() || !deferredFocus_.IsEmpty() || deferredSweep_) {
        Array<DeferredCaptureRelease> captures = Move(deferredCaptures_);
        Array<DeferredFocusRelease> focus = Move(deferredFocus_);
        const bool sweep = deferredSweep_;
        deferredCaptures_ = Array<DeferredCaptureRelease>(allocator_);
        deferredFocus_ = Array<DeferredFocusRelease>(allocator_);
        deferredSweep_ = false;
        cancelling_ = true;
        for (const DeferredCaptureRelease& pending : captures) {
            const auto wanted = pending.target.Lock();
            for (const Capture& capture : captures_) {
                if (wanted && capture.source == pending.source &&
                    capture.userId == pending.userId && capture.pointerId == pending.pointerId &&
                    capture.target.Lock().Get() == wanted.Get()) {
                    ReleaseCapture(pending.source, pending.userId, pending.pointerId);
                    break;
                }
            }
        }

        cancelling_ = false;
        focusChanging_ = true;
        for (const DeferredFocusRelease& pending : focus) {
            const auto wanted = pending.target.Lock();
            for (usize i = 0; wanted && i < focus_.Size(); ++i) {
                if (focus_[i].userId != pending.userId ||
                    focus_[i].target.Lock().Get() != wanted.Get()) {
                    continue;
                }

                const bool outline = focus_[i].outline;
                if (auto removed = focus_.TryRemoveAt(i); !removed) {
                    Log::Warning(LogUiApplication, "A deferred focus release failed: {Error}",
                                 ErrorCodeName(removed.Error()));
                    break;
                }

                ++focusVersion_;
                if (outline) {
                    wanted->SetFocusOutlineVisible(false);
                }

                wanted->OnFocusLost(pending.userId);
                SwitchFocusPath(pending.userId, Array<WeakPtr<Element>>(allocator_));
                break;
            }
        }

        focusChanging_ = false;
        if (sweep) {
            ReleaseInactiveTargets(nullptr);
        }
    }
}

void Application::ReleasePointerCaptures(const Element& target,
                                         Optional<PointerSource> source) noexcept {
    // 푸는 동안 capture 목록이 바뀌므로 하나씩 찾아 푼다.
    for (;;) {
        bool found = false;
        for (usize i = 0; i < captures_.Size(); ++i) {
            if (captures_[i].target.Lock().Get() == &target &&
                (!source || captures_[i].source == source.Value())) {
                const Capture& capture = captures_[i];
                ReleaseCapture(capture.source, capture.userId, capture.pointerId);
                found = true;
                break;
            }
        }

        if (!found) {
            return;
        }
    }
}

Result<void> Application::CapturePointer(Element& target, Vec2 at, bool lockCursor,
                                         uint32 userId) noexcept {
    if (cancelling_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const SharedPtr<Element> owned =
        root_.Get() == &target
            ? root_
            : (target.Parent() ? target.Parent()->FindChild(&target) : SharedPtr<Element>{});
    if (!owned || !root_ || !target.IsWithin(*root_)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!IsFocusablePath(&target)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 응답이 잡은 것과 같은 꼴이다. 누른 단추는 모르므로 왼쪽으로 둔다.
    PointerEvent event{PointerEventType::Move, at};
    event.userId = userId;
    if (auto stored = SetCapture(event, owned, false); !stored) {
        return stored;
    }

    // 잡은 순간 밖의 요소가 hover를 잃는다. 잠그면 hover가 멈추므로 잠그기 전에 줄인다.
    auto narrowed =
        IsDragging(userId) ? Result<void>::Success() : NarrowHoverToCaptor(event, *owned, root_);
    // hover 알림이 capture를 풀었으면 잠글 것이 없다(LockCaptureCursor가 그냥 돌아온다).
    if (lockCursor) {
        LockCaptureCursor(event, owned);
    }

    return narrowed;
}

void Application::ReleaseCapture(PointerSource source, uint32 userId, uint32 pointerId) noexcept {
    for (usize i = 0; i < captures_.Size(); ++i) {
        if (captures_[i].source == source && captures_[i].userId == userId &&
            captures_[i].pointerId == pointerId) {
            SharedPtr<Element> target = captures_[i].target.Lock();
            // 잠근 서비스로 커서를 되돌린다(놓을 자리가 없으면 잠금 자리 — 23.5절).
            const SharedPtr<CursorService> cursor = Move(captures_[i].cursor);
            const Vec2 releaseAt = captures_[i].releaseAt.ValueOr(captures_[i].lockPosition);
            (void)captures_.TryRemoveAt(i);
            if (cursor) {
                cursor->UnlockPointer(releaseAt);
            }

            // capture 중 hover는 captor 경로로 줄였으니, 풀린 뒤 프레임의 합성 이동이 커서 아래
            // 경로를 다시 구한다(UE도 다음 합성 이동에서 고친다 — 20.14절).
            if (source == PointerSource::Mouse) {
                for (auto& memory : pointerMemory_) {
                    if (memory.user == userId) {
                        memory.stale = true;
                    }
                }
            }

            if (target) {
                target->OnPointerCaptureLost(source, userId, pointerId);
            }

            return;
        }
    }
}

Result<void> Application::SetCapture(const PointerEvent& event, const SharedPtr<Element>& target,
                                     bool allowTouchPan) noexcept {
    // 다른 요소가 그 포인터 capture를 가져가면 감지를 지운다(터치 팬이 이긴다 — 29.3절). 감지 요소
    // 자신의 capture는 감지를 두고 간다.
    for (usize i = 0; i < dragDetects_.Size();) {
        const DragDetect& detect = dragDetects_[i];
        if (detect.source == event.source && detect.user == event.userId &&
            detect.pointer == event.pointerId && detect.target.Lock().Get() != target.Get()) {
            (void)dragDetects_.TryRemoveAt(i);
        } else {
            ++i;
        }
    }

    for (usize i = 0; i < captures_.Size(); ++i) {
        if (captures_[i].source == event.source && captures_[i].userId == event.userId &&
            captures_[i].pointerId == event.pointerId &&
            captures_[i].target.Lock().Get() == target.Get()) {
            captures_[i].allowTouchPan = allowTouchPan;
            return Result<void>::Success();
        }
    }

    ReleaseCapture(event.source, event.userId, event.pointerId);
    return captures_.TryPushBack({event.source, event.userId, event.pointerId, event.button,
                                  WeakPtr<Element>(target), event.position, allowTouchPan});
}

void Application::LockCaptureCursor(const PointerEvent& event,
                                    const SharedPtr<Element>& target) noexcept {
    if (event.source != PointerSource::Mouse) {
        return;
    }

    for (auto& capture : captures_) {
        if (capture.source != event.source || capture.userId != event.userId ||
            capture.pointerId != event.pointerId || capture.target.Lock().Get() != target.Get()) {
            continue;
        }

        if (capture.cursorLocked) {
            return;
        }

        capture.cursorLocked = true;
        capture.lockPosition = event.position;
        capture.lastPosition = event.position;
        SharedPtr<CursorService> service = host_ ? host_->Cursor() : SharedPtr<CursorService>{};
        if (!service) {
            return;
        }

        // 잠그지 못하면 capture만 한다 — 원인을 남긴다(이동량은 위치 차이다).
        auto locked = service->LockPointer(event.position);
        if (!locked) {
            Log::Warning(LogUiApplication,
                         "Cursor lock failed ({Error}); dragging without hiding the cursor",
                         ErrorCodeName(locked.Error()));
            return;
        }

        capture.cursor = service;
        return;
    }
}

void Application::StoreCursorRelease(const PointerEvent& event, const SharedPtr<Element>& target,
                                     Vec2 at) noexcept {
    for (auto& capture : captures_) {
        if (capture.source == event.source && capture.userId == event.userId &&
            capture.pointerId == event.pointerId && capture.target.Lock().Get() == target.Get()) {
            capture.releaseAt = at;
            return;
        }
    }
}

Result<bool> Application::MoveFocus(uint32 userId, bool forward, bool wrap,
                                    FocusCause cause) noexcept {
    return MoveFocusWithin(userId, root_, forward, wrap, cause);
}

Result<bool> Application::MoveFocusWithin(uint32 userId, const SharedPtr<Element>& root,
                                          bool forward, bool wrap, FocusCause cause) noexcept {
    return root
               ? NavigateInternal(userId, forward ? FocusDirection::Next : FocusDirection::Previous,
                                  root, wrap, cause)
               : Result<bool>::Success(false);
}

Result<void> Application::CollectFocusTargets(const SharedPtr<Element>& element,
                                              Array<SharedPtr<Element>>& targets) const noexcept {
    // 누를 수 없는 요소는 탐색 대상도 아니다(UE 탐색은 hit grid 기반). HitTestInvisible은 하위까지,
    // SelfHitTestInvisible은 자기만 빠진다 — 툴팁 층이 Tab 순서에 끼지 않는다.
    const Visibility visibility = element->GetVisibility();
    if (!element->IsEnabled() || visibility == Visibility::Collapsed ||
        visibility == Visibility::Hidden || visibility == Visibility::HitTestInvisible) {
        return Result<void>::Success();
    }

    if (element->SupportsKeyboardFocus() && element->IsTabStop() &&
        visibility != Visibility::SelfHitTestInvisible) {
        auto added = targets.TryPushBack(element);
        if (!added) {
            return added;
        }
    }

    for (const auto& child : element->ActiveChildren()) {
        auto collected = CollectFocusTargets(child, targets);
        if (!collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
