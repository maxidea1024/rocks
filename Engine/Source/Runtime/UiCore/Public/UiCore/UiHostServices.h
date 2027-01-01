#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Localization/TextContext.h>
#include <UiCore/AnnouncementService.h>
#include <UiCore/CursorService.h>
#include <UiCore/FrameTime.h>
#include <UiCore/InvalidationReason.h>
#include <UiCore/LinkService.h>
#include <UiCore/ChildWindowService.h>
#include <UiCore/ModalWindowService.h>
#include <UiCore/WindowAttentionService.h>
#include <UiCore/ScreenColorService.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/SystemModalService.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiCore/TextInputService.h>
#include <UiCore/UiClock.h>
#include <UiCore/UiClockSource.h>

namespace rocks::ui {

// UI 에셋 해석기(UiFramework — Docs/Design/UiToolkit 41.16절 2항)다. UiCore는 포인터로만 든다.
class UiAssetResolver;
class ThemeColors;
class Element;

// 창 호스트가 UI에 주는 서비스 묶음이다(Docs/Design/UiToolkit 20.2절). Application마다 하나이고
// Application이 루트(툴팁 임시 호스트 포함)에 단다. Element는 Element::FindUiHostServices로
// 루트까지 올라가 찾는다. 트리에 붙기 전에는 못 찾는다(시각 0, 서비스 없음).
//
// - 팝업 허용 영역(9.1절 UW7d): 창 좌표 지점이 놓인 모니터의 작업 영역을 창 좌표로 준다.
// - 텍스트 입력 서비스(19.2절): 편집 요소가 초점 때 Activate한다.
// - 커서 서비스(23.5절): Application이 끄는 동안 커서를 잠그고 되돌린다.
// - 화면 색 서비스(25.8절): 스포이드가 OS 커서 아래 화소를 읽는다. 없으면 스포이드가 비활성이다.
// - 링크 서비스(27.10절): 리치 텍스트 링크 등이 href를 연다. 없으면 열지 않고 경고 로그다.
// - 프레임 시각(20.3절): Application::BeginFrame이 정한다. 그리기 밖(속성 갱신·배치·입력)에서도
//   같은 값을 읽는다.
//
// 스레드: 게임 lane에서만 쓴다.
class ROCKS_UICORE_API UiHostServices {
public:
    explicit UiHostServices(Allocator& allocator) noexcept;

    using PopupWorkArea = Delegate<bool(Vec2 window, Box2<float>& area)>;

    void SetPopupWorkArea(PopupWorkArea&& provider) noexcept;
    // 공급자가 없거나 모르면 false다.
    bool QueryPopupWorkArea(Vec2 window, Box2<float>& area) const noexcept;

    void SetTextInputService(SharedPtr<TextInputService> service) noexcept;
    const SharedPtr<TextInputService>& TextInput() const noexcept;
    // 텍스트 입력을 독점하는 사용자다(없으면 null — Application::SetTextInputOwner가 정한다).
    void SetTextInputOwner(Optional<uint32> user) noexcept;
    const Optional<uint32>& TextInputOwner() const noexcept;
    // user가 지금 텍스트 입력을 켤 수 있는지다(주인이 없거나 그 사용자가 주인).
    bool AllowsTextInput(uint32 user) const noexcept;

    void SetCursorService(SharedPtr<CursorService> service) noexcept;
    const SharedPtr<CursorService>& Cursor() const noexcept;
    // 있고 없음이 바뀌면 StyleRevision이 오른다(서비스 유무로 활성이 바뀌는 부품이 다시 맞춘다).
    void SetScreenColorService(SharedPtr<ScreenColorService> service) noexcept;
    const SharedPtr<ScreenColorService>& ScreenColor() const noexcept;

    void SetLinkService(SharedPtr<LinkService> service) noexcept;
    const SharedPtr<LinkService>& Link() const noexcept;

    // 화면 판독기 알림 서비스다(53.14.5절 — Application::Announce가 쓴다).
    void SetAnnouncementService(SharedPtr<AnnouncementService> service) noexcept;
    const SharedPtr<AnnouncementService>& Announcements() const noexcept;

    // 창 주의 서비스다(39.1절 — 제목 막대 반짝임·작업 표시줄 주의).
    void SetWindowAttentionService(SharedPtr<WindowAttentionService> service) noexcept;
    const SharedPtr<WindowAttentionService>& WindowAttention() const noexcept;
    // 모달 창 서비스다(41.3절 — 이 창이 owner인 모달 창을 연다).
    void SetModalWindowService(SharedPtr<ModalWindowService> service) noexcept;
    const SharedPtr<ModalWindowService>& ModalWindows() const noexcept;
    // 자식 창 서비스다(33.27절 — 이 창 위에 모달이 아닌 창을 연다).
    void SetChildWindowService(SharedPtr<ChildWindowService> service) noexcept;
    const SharedPtr<ChildWindowService>& ChildWindows() const noexcept;
    // 시스템 모달 서비스다(Docs/Design/RocksStrata 23장 STD59 — 이 창을 owner로 OS 모달 대화상자를
    // 연다).
    void SetSystemModalService(SharedPtr<SystemModalService> service) noexcept;
    const SharedPtr<SystemModalService>& SystemModal() const noexcept;
    // Real이 아닌 시계의
    // 소스다(Docs/Design/UiToolkit/53-Ut6Completion/53.06-Uh2Design.ko.md 53.6.1절 4항 — UI
    // 애니메이션의 게임·컷씬 시계). 빈 포인터면 뗀다. Real은 프레임 시간이라 소스를 받지
    // 않는다(InvalidArgument). 범위 밖 종류도 InvalidArgument다. 없는 소스는 빈 포인터다.
    //
    // 사용 예:
    //   (void)host.SetClockSource(UiClock::Game, gameClock);
    Result<void> SetClockSource(UiClock clock, SharedPtr<UiClockSource> source) noexcept;
    SharedPtr<UiClockSource> ClockSource(UiClock clock) const noexcept;

    void SetFrameTime(const FrameTime& time) noexcept;
    const FrameTime& Time() const noexcept;

    // 창 테마와 그 revision이다(Docs/Design/UiToolkit 45.7절 SH-F1 — Application이 테마를 바꿀
    // 때마다 넣는다). 보관 표면(OffscreenLayer·ShadowBox)이 창과 같은 테마로 자식을 기록할 때
    // Element::FindTheme으로 찾는다. 테마는 이 묶음을 단 Application이 소유하므로 찾은 주소를
    // 오래 들고 있지 않는다(비교용 주소로만 둔다). 테마 값이 바뀌면 revision도 바뀐다. 없으면
    // null이다.
    void SetTheme(const ThemeColors* theme, uint64 revision) noexcept;
    const ThemeColors* Theme() const noexcept;
    uint64 ThemeRevision() const noexcept;

    // UI 에셋 해석기다(41.16절 2·4항 — Application::SetAssetResolver가 넣는다). 소유하지 않는다.
    // 대상이 바뀌면 StyleRevision이 오른다(이미 붙은 Image가 다음 측정의 ApplyStyles에서 lease를
    // 다시 얻는다). 없으면 null이다. Application만 부른다 — 붙은 수(해석기 소멸 Fatal 검사)는
    // Application::SetAssetResolver가 센다. 직접 부르면 그 검사가 빠진다.
    void SetAssetResolver(UiAssetResolver* resolver) noexcept;
    UiAssetResolver* AssetResolver() const noexcept;
    // 해석기 revision이다(41.16절 3항 — Application이 PrepareLayout 앞에서 넣는다). StyleRevision에
    // 더해져 에셋이 Ready·Failed가 되면 전체를 다시 측정한다. 해석기를 바꾸면 0부터 다시 센다(합은
    // 줄지 않는다).
    void SetAssetRevision(uint64 revision) noexcept;

    // 스타일 등록부와 활성 앱 스타일 집합 이름이다(20.11절 — UE FAppStyle). 집합은 찾을 때마다
    // 이름으로 푼다(같은 이름으로 다시 등록한 집합을 본다). 바꾸면 StyleRevision이 오른다. 이름을
    // 담지 못하면(할당 실패) OutOfMemory이고 바꾸지 않는다.
    Result<void> SetStyles(SharedPtr<StyleRegistry> registry, StringView appStyle) noexcept;
    // 활성 집합에서 부모로 올라가며 찾는다. 없으면 nullptr이다(부품은 내장 기본값을 쓴다).
    template <typename T>
    const T* FindStyle(StringView name) const noexcept {
        const StyleSet* set = registry_ ? registry_->FindSetRaw(appStyle_.View()) : nullptr;
        return set ? registry_->FindStyle<T>(*set, name) : nullptr;
    }

    // metric 키의 값이다(Docs/Design/UiToolkit 42.2절 — 부품 ApplyStyles에서 읽는다). 스타일
    // revision이 바뀐 뒤 처음 부를 때 테이블의 모든 키를 한 번 풀어 배열에 두고, 그 뒤로는 배열을
    // 읽는다(문자열 비교·부모 사슬 탐색이 부품마다 일어나지 않는다). 해석 규칙:
    // - 활성 집합(부모 사슬 포함)에 키 이름이 있으면 그 값이다.
    // - 없으면 키의 기본값 식을 활성 집합의 단계 항목("Spacing.*"·"Radius.*")으로 만든
    //   StyleMetrics로 푼다(EditorStyle 키가 없는 CoreStyle 앱도 밀도를 따른다). 단계 항목이 없는
    //   단계는 DefaultStyleMetrics 값이다. 단계 항목으로 만든 단계가 IsValid가 아니면 오류 로그를
    //   남기고 다른 키의 기본값 식을 기본 단계로 푼다. 단계 키 자신("Spacing.Small" 등)은 첫
    //   규칙대로 등록 값 그대로다(앱이 정한 명시 값 — 덮지 않는다).
    // - 등록부가 없으면 DefaultStyleMetrics로 푼 기본값이다.
    // 테이블 밖 키(index가 테이블 크기 이상)는 계약 위반이다(단언, 릴리스는 오류 로그 + 기본 단계
    // 값).
    //
    // 사용 예:
    //   void ApplyStyles(const UiHostServices& host) noexcept override {
    //       SetPadding(host.Metric(MenuLabelContentPaddingMetric));
    //   }
    float Metric(const MetricKey<float>& key) const noexcept;
    Vec4 Metric(const MetricKey<Vec4>& key) const noexcept;

    // 미룬 해체 통지다(Docs/Design/UiToolkit 21.4절). Element·Widget 소멸자는 사용자
    // 코드(OnDestruct· OnDeactivated 등)를 부르지 않고 여기에 넣는다. Application이 프레임 시작과
    // Shutdown에서 돌린다. 항목은 대상 Object를 RootRef로 붙잡아 통지 전에 GC되지 않게 한다. 할당
    // 실패면 OutOfMemory, 대기열이 닫혔으면 Destroyed이고 항목은 버려진다(호출자가 경고를 남긴다).
    Result<void> DeferTeardown(Delegate<void()>&& teardown) noexcept;
    // 대기열을 넣은 순서대로 돌린다. 도는 중 더해진 항목도 같은 호출에서 돈다(상한
    // MaxTeardownRounds 바퀴 — 넘는 항목은 다음 호출로 남는다). 다시 들어오면 0이다. 돈 항목 수다.
    usize RunDeferredTeardown() noexcept;
    usize PendingTeardownCount() const noexcept;
    // 돌리지 않고 버리고 대기열을 닫는다(호스트 소멸 — 소멸자에서 사용자 코드를 부르지 않는다). 그
    // 뒤 DeferTeardown은 Destroyed다. 버린 수다.
    usize DiscardDeferredTeardown() noexcept;

    // 한 번의 RunDeferredTeardown이 도는 바퀴(통지 안에서 다시 넣은 통지) 상한이다.
    static constexpr usize MaxTeardownRounds = 64;

    // 프레임 시작에 할 일이다(Docs/Design/UiToolkit 22.6절). 트리 순회(붙는 통지·측정·배치) 안에서
    // 다른 가지를 바꾸면 순회가 깨지는 일(예: 상자가 트리에 붙을 때 여는 오류 팝업 — 루트 Overlay
    // 자식 목록을 바꾼다)을 순회 밖으로 미룬다. Application이 프레임 시작(해체 대기열 다음)에 넣은
    // 순서대로 돌린다. 도는 중 넣은 항목은 다음 프레임에 돈다. Shutdown·소멸에서는 돌리지 않고
    // 버린다(닫는 앱에서 팝업을 열지 않는다). 항목은 대상을 약하게 잡는다(그 사이 버려진 대상이면
    // 아무 일도 하지 않게). 실패: 빈 delegate InvalidArgument, 할당 실패 OutOfMemory.
    //
    // 사용 예(붙는 통지에서):
    //   (void)host->DeferFrameAction(Delegate<void()>::CreateLambda(
    //       [weak = WeakPtr<Element>(self)]() noexcept { if (auto e = weak.Lock()) { ... } }));
    Result<void> DeferFrameAction(Delegate<void()>&& action) noexcept;
    // 대기열을 지금 돌린다. 다시 들어오면 0이다. 돈 항목 수다.
    usize RunFrameActions() noexcept;
    // 아직 돌지 않은 프레임 동작 수다(유휴 호스트 루프가 쉴 시간을 줄이는 데 쓴다).
    usize PendingFrameActionCount() const noexcept;
    // 돌리지 않고 버린다. 버린 수다. 버림 세대(FrameActionEpoch)가 오른다.
    usize DiscardFrameActions() noexcept;
    // 버림 세대다. 항목을 넣은 쪽이 기억했다가 다르면 그 항목은 버려진 것이다(다시 넣는다
    // — 22.6절).
    uint64 FrameActionEpoch() const noexcept;

    // 배치 전에 할 일이다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md 53.5.2절
    // 8항 — ViewModel 지연·매 프레임 결합). Application이 PrepareLayout 시작(입력 처리 뒤, 묶음
    // 평가·측정 전)에 넣은 순서대로 돌린다. 도는 중 넣은 항목은 같은 배치의 다음 바퀴에 돈다(상한
    // MaxLayoutRounds 바퀴 — 넘는 항목은 다음 배치로 남고 Warning이다). 그래서 매 프레임 다시 넣을
    // 일은 여기 말고 DeferFrameAction을 거쳐 넣는다. Shutdown·소멸에서는 돌리지 않고 버린다. 항목은
    // 대상을 약하게 잡는다. 실패: 빈 delegate InvalidArgument, 할당 실패 OutOfMemory.
    //
    // 사용 예(통지에서 배치 전 한 번):
    //   (void)host->DeferUntilLayout(Delegate<void()>::CreateLambda(
    //       [weak = WeakPtr<Element>(self)]() noexcept { if (auto e = weak.Lock()) { ... } }));
    Result<void> DeferUntilLayout(Delegate<void()>&& action) noexcept;
    // 배치를 하나 시작해(LayoutPass가 오른다) 대기열을 돌린다. 다시 들어오면 0이다. 돈 항목 수다.
    usize RunLayoutActions() noexcept;
    // 아직 돌지 않은 배치 전 동작 수다(상한을 넘겨 다음 배치로 남은 항목 포함).
    usize PendingLayoutActionCount() const noexcept;
    // 돌리지 않고 버린다. 버린 수다.
    usize DiscardLayoutActions() noexcept;
    // 시작한 배치 수다(처음 0). 대기열을 쓰는 쪽이 "이 배치에 이미 실행함"을 가린다.
    uint64 LayoutPass() const noexcept;

    // 한 번의 RunLayoutActions가 도는 바퀴(도는 중 넣은 항목) 상한이다.
    static constexpr usize MaxLayoutRounds = 64;

    // 이 묶음을 가진 상위 층 객체다(Docs/Design/UiToolkit 22.7a절 — UiFramework Application이
    // 자기를 달고 Application::Find가 찾는다). UiCore는 형식을 모르므로 마커 kind(형식마다 하나인
    // 주소)가 같을 때만 돌려준다. 소유자가 사라지기 전에 SetOwner(nullptr, nullptr)로 뗀다.
    void SetOwner(const void* kind, void* owner) noexcept;
    void* FindOwner(const void* kind) const noexcept;

    // Element::WatchHostAttachment를 부른 요소가 이 호스트의 트리에 붙을 때 받는다(20.3절 —
    // Application이 그 요소의 타이머를 이어받는다). 트리를 바꾸는 도중에 부르므로 트리를 고치면 안
    // 된다. 빈 delegate로 뗀다.
    void SetAttachmentHandler(Delegate<void(const Element&)>&& handler) noexcept;
    // Element만 부른다.
    void NotifyAttached(const Element& element) const noexcept;

    // 스타일이 바뀐 횟수다(등록부·집합 값·활성 집합). 0이 아니고 늘어나기만 한다(처음 측정에서 한
    // 번 적용하게, 등록부를 바꿔도 줄지 않게).
    uint64 StyleRevision() const noexcept;

    // 입력 경로 revision이다(Docs/Design/UiToolkit 36.10절 DT2). 이 호스트 아래 요소의
    // 보이기·활성이 바뀌거나 자식이 붙고 떨어지면 Element가 올린다. Application이 끄는 동안 바뀜을
    // 보고 드롭 후보와 끌기 경로를 다시 판정한다. 카운터만 올리므로(통지 목록 없음) const다.
    void NoteInputPathChanged() const noexcept;
    uint64 InputPathRevision() const noexcept;

    // 이 호스트 아래 요소의 무효화를 이유별로 센다(Docs/Design/UiToolkit 53.10.4절 — UI 통계).
    // Element가 부른다. 카운터만 올리므로 const다.
    void NoteInvalidation(InvalidationReason reason) const noexcept;
    const InvalidationCounts& Invalidations() const noexcept;

    // 이 호스트 아래 문구를 풀 해석 문맥이다(Docs/Design/Localization 9.2a절 — Application이 공급자
    // 에서 프레임마다 받아 넣는다). 문맥이 바뀌면 Element::Prepass가 ApplyTextContext를 부른다.
    // 무효 문맥으로 비운다(공급자 없음).
    void SetTextContext(TextContextSnapshot context) noexcept;
    const TextContextSnapshot& TextContext() const noexcept;
    // 지금 문맥의 revision이다(없으면 0 — Localization 8.3절의 프로세스 전역 값).
    uint64 TextRevision() const noexcept;
    // 이 호스트 아래 요소가 문구를 다시 적용하게 한다(Docs/Design/Localization 9.3절 LZ3f1 — 문맥은
    // 그대로이고 글꼴 언어가 바뀐 때, UE 언어 변경의 InvalidateAllWidgets). 다음 측정에서 모든
    // 요소가 ApplyTextContext를 다시 받는다.
    void InvalidateTextShaping() noexcept;
    // 문구 적용 마커다. SetTextContext와 InvalidateTextShaping이 프로세스 전역 계수에서 새 값을
    // 받는다(다른 호스트로 옮긴 요소도 다시 적용하게 — 호스트마다 다르다). 문맥을 건 적 없는
    // 호스트는 0이다. Element가 마지막으로 적용한 값과 비교한다.
    uint64 TextEpoch() const noexcept;

private:
    // 테이블의 모든 metric 키를 지금 스타일로 푼다(metricRevision_이 StyleRevision과 다를 때).
    void ResolveMetrics() const noexcept;
    template <typename T>
    T ResolveMetric(const MetricKey<T>& key, const StyleMetrics& steps) const noexcept;

    PopupWorkArea popupWorkArea_;
    SharedPtr<TextInputService> textInput_;
    Optional<uint32> textInputOwner_;
    SharedPtr<CursorService> cursor_;
    SharedPtr<ScreenColorService> screenColor_;
    SharedPtr<LinkService> link_;
    SharedPtr<AnnouncementService> announcements_;
    SharedPtr<WindowAttentionService> attention_;
    SharedPtr<ModalWindowService> modalWindows_;
    SharedPtr<ChildWindowService> childWindows_;
    SharedPtr<SystemModalService> systemModal_;
    SharedPtr<UiClockSource> clocks_[UiClockCount];
    FrameTime time_{};
    const ThemeColors* theme_ = nullptr;
    uint64 themeRevision_ = 0;
    UiAssetResolver* assetResolver_ = nullptr;
    uint64 assetRevision_ = 0;
    SharedPtr<StyleRegistry> registry_;
    String appStyle_;
    Array<Delegate<void()>> teardown_;
    Array<Delegate<void()>> frameActions_;
    Array<Delegate<void()>> layoutActions_;
    const void* ownerKind_ = nullptr;
    void* owner_ = nullptr;
    Delegate<void(const Element&)> attached_;
    bool runningTeardown_ = false;
    // 호스트가 부서졌다. Element가 묶음을 더 오래 쥘 수 있어 남는 상태다.
    bool teardownClosed_ = false;
    bool runningFrameActions_ = false;
    uint64 frameActionEpoch_ = 0;
    bool runningLayoutActions_ = false;
    uint64 layoutPass_ = 0;
    uint64 styleChanges_ = 1;
    mutable uint64 inputPathRevision_ = 0;
    mutable InvalidationCounts invalidations_{};
    // 푼 metric 값과 그때의 StyleRevision이다(0이면 아직 풀지 않음 — StyleRevision은 1부터).
    mutable uint64 metricRevision_ = 0;
    mutable float floatMetrics_[FloatMetricKeyCount] = {};
    mutable Vec4 marginMetrics_[MarginMetricKeyCount] = {};
    TextContextSnapshot textContext_;
    uint64 textEpoch_ = 0;
};

} // namespace rocks::ui
