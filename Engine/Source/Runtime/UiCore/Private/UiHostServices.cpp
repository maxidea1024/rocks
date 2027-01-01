#include <UiCore/UiHostServices.h>

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Atomics.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiStyleMetrics{"UiCore.StyleMetrics"};
constexpr LogCategory LogUiLayoutActions{"UiCore.LayoutActions"};

// 다음 문구 적용 마커다(프로세스 전역 — 0은 문맥을 건 적 없는 호스트라 1부터 준다).
uint64 nextUiTextEpoch = 1;

uint64 TakeUiTextEpoch() noexcept {
    return platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&nextUiTextEpoch, 1);
}

// 테이블 밖 키를 알린다(계약 위반 — Metric 주석).
void ReportUnknownMetricKey(StringView name, usize index, usize count) noexcept {
    ROCKS_ASSERT(index < count);
    Log::Error(LogUiStyleMetrics,
               "The metric key {Name} has index {Index} outside the key table of {Count} keys",
               name, index, count);
}

} // namespace

UiHostServices::UiHostServices(Allocator& allocator) noexcept
    : appStyle_(allocator), teardown_(allocator), frameActions_(allocator),
      layoutActions_(allocator) {
}

Result<void> UiHostServices::DeferTeardown(Delegate<void()>&& teardown) noexcept {
    if (!teardown.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 부서진 호스트의 대기열은 다시 돌지 않는다. 받으면 통지를 조용히 잃는다.
    if (teardownClosed_) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    return teardown_.TryPushBack(Move(teardown));
}

usize UiHostServices::RunDeferredTeardown() noexcept {
    if (runningTeardown_) {
        return 0;
    }

    runningTeardown_ = true;
    usize ran = 0;
    for (usize round = 0; round < MaxTeardownRounds && !teardown_.IsEmpty(); ++round) {
        // 통지가 새 항목을 넣을 수 있으므로 이번 바퀴의 목록을 떼어 돌린다.
        // 옮긴 뒤 teardown_은 같은 allocator의 빈 배열이다.
        Array<Delegate<void()>> batch = Move(teardown_);
        for (auto& item : batch) {
            item.ExecuteIfBound();
            ++ran;
        }
    }

    runningTeardown_ = false;
    return ran;
}

usize UiHostServices::PendingTeardownCount() const noexcept {
    return teardown_.Size();
}

usize UiHostServices::DiscardDeferredTeardown() noexcept {
    const usize count = teardown_.Size();
    teardown_.Clear();
    teardownClosed_ = true;
    return count;
}

Result<void> UiHostServices::DeferFrameAction(Delegate<void()>&& action) noexcept {
    if (!action.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return frameActions_.TryPushBack(Move(action));
}

usize UiHostServices::RunFrameActions() noexcept {
    if (runningFrameActions_) {
        return 0;
    }

    runningFrameActions_ = true;
    // 도는 중 넣은 항목은 다음 프레임 몫이다 — 이번 목록을 떼어 돌린다(옮긴 뒤 frameActions_은 같은
    // allocator의 빈 배열이다).
    Array<Delegate<void()>> batch = Move(frameActions_);
    for (auto& item : batch) {
        item.ExecuteIfBound();
    }

    runningFrameActions_ = false;
    return batch.Size();
}

usize UiHostServices::PendingFrameActionCount() const noexcept {
    return frameActions_.Size();
}

usize UiHostServices::DiscardFrameActions() noexcept {
    const usize count = frameActions_.Size();
    frameActions_.Clear();
    ++frameActionEpoch_;
    return count;
}

uint64 UiHostServices::FrameActionEpoch() const noexcept {
    return frameActionEpoch_;
}

Result<void> UiHostServices::DeferUntilLayout(Delegate<void()>&& action) noexcept {
    if (!action.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return layoutActions_.TryPushBack(Move(action));
}

usize UiHostServices::RunLayoutActions() noexcept {
    if (runningLayoutActions_) {
        return 0;
    }

    runningLayoutActions_ = true;
    ++layoutPass_;
    usize ran = 0;
    // 바퀴마다 지금 목록을 떼어 돈다. 도는 중 넣은 항목은 다음 바퀴(같은 배치)다 — UE 지연 결합이
    // 같은 프레임에 이어 도는 규칙(53.5.2절 8항).
    for (usize round = 0; round < MaxLayoutRounds && !layoutActions_.IsEmpty(); ++round) {
        Array<Delegate<void()>> batch = Move(layoutActions_);
        for (auto& item : batch) {
            item.ExecuteIfBound();
        }

        ran += batch.Size();
    }

    if (!layoutActions_.IsEmpty()) {
        Log::Warning(LogUiLayoutActions,
                     "{Count} layout actions were still queued after {Rounds} rounds; they run "
                     "before the next layout",
                     layoutActions_.Size(), MaxLayoutRounds);
    }

    runningLayoutActions_ = false;
    return ran;
}

usize UiHostServices::PendingLayoutActionCount() const noexcept {
    return layoutActions_.Size();
}

usize UiHostServices::DiscardLayoutActions() noexcept {
    const usize count = layoutActions_.Size();
    layoutActions_.Clear();
    return count;
}

uint64 UiHostServices::LayoutPass() const noexcept {
    return layoutPass_;
}

void UiHostServices::SetOwner(const void* kind, void* owner) noexcept {
    ownerKind_ = owner ? kind : nullptr;
    owner_ = kind ? owner : nullptr;
}

void* UiHostServices::FindOwner(const void* kind) const noexcept {
    return kind && kind == ownerKind_ ? owner_ : nullptr;
}

void UiHostServices::SetAttachmentHandler(Delegate<void(const Element&)>&& handler) noexcept {
    attached_ = Move(handler);
}

void UiHostServices::NotifyAttached(const Element& element) const noexcept {
    attached_.ExecuteIfBound(element);
}

void UiHostServices::SetPopupWorkArea(PopupWorkArea&& provider) noexcept {
    popupWorkArea_ = Move(provider);
}

bool UiHostServices::QueryPopupWorkArea(Vec2 window, Box2<float>& area) const noexcept {
    return popupWorkArea_.IsBound() && popupWorkArea_.Execute(window, area);
}

void UiHostServices::SetTextInputService(SharedPtr<TextInputService> service) noexcept {
    textInput_ = Move(service);
}

const SharedPtr<TextInputService>& UiHostServices::TextInput() const noexcept {
    return textInput_;
}

void UiHostServices::SetTextInputOwner(Optional<uint32> user) noexcept {
    textInputOwner_ = user;
}

const Optional<uint32>& UiHostServices::TextInputOwner() const noexcept {
    return textInputOwner_;
}

bool UiHostServices::AllowsTextInput(uint32 user) const noexcept {
    return !textInputOwner_ || *textInputOwner_ == user;
}

void UiHostServices::SetCursorService(SharedPtr<CursorService> service) noexcept {
    cursor_ = Move(service);
}

const SharedPtr<CursorService>& UiHostServices::Cursor() const noexcept {
    return cursor_;
}

void UiHostServices::SetScreenColorService(SharedPtr<ScreenColorService> service) noexcept {
    // 있고 없음이 바뀌면 스타일 revision을 올린다 — 스포이드 버튼처럼 서비스 유무로 활성이 바뀌는
    // 부품이 다음 측정에서 ApplyStyles로 다시 맞춘다(25.8절).
    const bool had = static_cast<bool>(screenColor_);
    screenColor_ = Move(service);
    if (had != static_cast<bool>(screenColor_)) {
        ++styleChanges_;
    }
}

const SharedPtr<ScreenColorService>& UiHostServices::ScreenColor() const noexcept {
    return screenColor_;
}

void UiHostServices::SetLinkService(SharedPtr<LinkService> service) noexcept {
    link_ = Move(service);
}

const SharedPtr<LinkService>& UiHostServices::Link() const noexcept {
    return link_;
}

void UiHostServices::SetAnnouncementService(SharedPtr<AnnouncementService> service) noexcept {
    announcements_ = Move(service);
}

const SharedPtr<AnnouncementService>& UiHostServices::Announcements() const noexcept {
    return announcements_;
}

void UiHostServices::SetWindowAttentionService(SharedPtr<WindowAttentionService> service) noexcept {
    attention_ = Move(service);
}

const SharedPtr<WindowAttentionService>& UiHostServices::WindowAttention() const noexcept {
    return attention_;
}

void UiHostServices::SetModalWindowService(SharedPtr<ModalWindowService> service) noexcept {
    modalWindows_ = Move(service);
}

const SharedPtr<ModalWindowService>& UiHostServices::ModalWindows() const noexcept {
    return modalWindows_;
}

void UiHostServices::SetChildWindowService(SharedPtr<ChildWindowService> service) noexcept {
    childWindows_ = Move(service);
}

const SharedPtr<ChildWindowService>& UiHostServices::ChildWindows() const noexcept {
    return childWindows_;
}

void UiHostServices::SetSystemModalService(SharedPtr<SystemModalService> service) noexcept {
    systemModal_ = Move(service);
}

const SharedPtr<SystemModalService>& UiHostServices::SystemModal() const noexcept {
    return systemModal_;
}

Result<void> UiHostServices::SetClockSource(UiClock clock,
                                            SharedPtr<UiClockSource> source) noexcept {
    if (clock == UiClock::Real || static_cast<uint8>(clock) >= UiClockCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    clocks_[static_cast<uint8>(clock)] = Move(source);
    return Result<void>::Success();
}

SharedPtr<UiClockSource> UiHostServices::ClockSource(UiClock clock) const noexcept {
    return static_cast<uint8>(clock) < UiClockCount ? clocks_[static_cast<uint8>(clock)]
                                                    : SharedPtr<UiClockSource>{};
}

void UiHostServices::SetFrameTime(const FrameTime& time) noexcept {
    time_ = time;
}

const FrameTime& UiHostServices::Time() const noexcept {
    return time_;
}

void UiHostServices::SetTheme(const ThemeColors* theme, uint64 revision) noexcept {
    theme_ = theme;
    themeRevision_ = revision;
}

const ThemeColors* UiHostServices::Theme() const noexcept {
    return theme_;
}

uint64 UiHostServices::ThemeRevision() const noexcept {
    return themeRevision_;
}

void UiHostServices::SetAssetResolver(UiAssetResolver* resolver) noexcept {
    if (assetResolver_ == resolver) {
        return;
    }

    // 빠지는 해석기의 revision을 접어 넣어 합이 줄지 않게 한다.
    styleChanges_ += 1 + assetRevision_;
    assetRevision_ = 0;
    assetResolver_ = resolver;
}

UiAssetResolver* UiHostServices::AssetResolver() const noexcept {
    return assetResolver_;
}

void UiHostServices::SetAssetRevision(uint64 revision) noexcept {
    // 해석기 revision은 줄지 않는다(UiAssetResolver 계약). 줄어든 값이 와도 합은 줄이지 않는다.
    if (revision < assetRevision_) {
        styleChanges_ += 1 + assetRevision_;
    }

    assetRevision_ = revision;
}

Result<void> UiHostServices::SetStyles(SharedPtr<StyleRegistry> registry,
                                       StringView appStyle) noexcept {
    if (auto assigned = appStyle_.TryAssign(appStyle); !assigned) {
        return assigned;
    }

    // 빠지는 등록부의 revision을 접어 넣어 합이 줄지 않게 한다.
    styleChanges_ += 1 + (registry_ ? registry_->Revision() : 0);
    registry_ = Move(registry);
    return Result<void>::Success();
}

void UiHostServices::NoteInputPathChanged() const noexcept {
    ++inputPathRevision_;
}

uint64 UiHostServices::InputPathRevision() const noexcept {
    return inputPathRevision_;
}

void UiHostServices::NoteInvalidation(InvalidationReason reason) const noexcept {
    ++invalidations_.values[static_cast<usize>(reason)];
}

const InvalidationCounts& UiHostServices::Invalidations() const noexcept {
    return invalidations_;
}

uint64 UiHostServices::StyleRevision() const noexcept {
    return styleChanges_ + assetRevision_ + (registry_ ? registry_->Revision() : 0);
}

template <typename T>
T UiHostServices::ResolveMetric(const MetricKey<T>& key, const StyleMetrics& steps) const noexcept {
    if (const T* found = FindStyle<T>(key.name)) {
        return *found;
    }

    return key.defaultValue(steps);
}

void UiHostServices::ResolveMetrics() const noexcept {
    // 단계: 활성 집합의 단계 항목, 없으면 기본 단계 값이다.
    StyleMetrics steps = DefaultStyleMetrics();
    for (usize step = 0; step < StyleMetricStepCount; ++step) {
        if (const float* found = FindStyle<float>(FloatMetricKeyTable[step]->name)) {
            SetStyleMetricStep(steps, step, *found);
        }
    }

    if (!steps.IsValid()) {
        Log::Error(LogUiStyleMetrics,
                   "The style set {Set} has spacing or radius steps that are negative, not "
                   "finite or decreasing; metric defaults use the default steps",
                   appStyle_.View());
        steps = DefaultStyleMetrics();
    }

    for (usize i = 0; i < FloatMetricKeyCount; ++i) {
        floatMetrics_[i] = ResolveMetric(*FloatMetricKeyTable[i], steps);
    }

    for (usize i = 0; i < MarginMetricKeyCount; ++i) {
        marginMetrics_[i] = ResolveMetric(*MarginMetricKeyTable[i], steps);
    }

    metricRevision_ = StyleRevision();
}

float UiHostServices::Metric(const MetricKey<float>& key) const noexcept {
    if (key.index >= FloatMetricKeyCount) {
        ReportUnknownMetricKey(key.name, key.index, FloatMetricKeyCount);
        return key.defaultValue ? key.defaultValue(DefaultStyleMetrics()) : 0.0f;
    }

    if (metricRevision_ != StyleRevision()) {
        ResolveMetrics();
    }

    return floatMetrics_[key.index];
}

Vec4 UiHostServices::Metric(const MetricKey<Vec4>& key) const noexcept {
    if (key.index >= MarginMetricKeyCount) {
        ReportUnknownMetricKey(key.name, key.index, MarginMetricKeyCount);
        return key.defaultValue ? key.defaultValue(DefaultStyleMetrics()) : Vec4{};
    }

    if (metricRevision_ != StyleRevision()) {
        ResolveMetrics();
    }

    return marginMetrics_[key.index];
}

void UiHostServices::SetTextContext(TextContextSnapshot context) noexcept {
    textContext_ = Move(context);
    textEpoch_ = TakeUiTextEpoch();
}

void UiHostServices::InvalidateTextShaping() noexcept {
    textEpoch_ = TakeUiTextEpoch();
}

uint64 UiHostServices::TextEpoch() const noexcept {
    return textEpoch_;
}

const TextContextSnapshot& UiHostServices::TextContext() const noexcept {
    return textContext_;
}

uint64 UiHostServices::TextRevision() const noexcept {
    return textContext_.Revision();
}

} // namespace rocks::ui
