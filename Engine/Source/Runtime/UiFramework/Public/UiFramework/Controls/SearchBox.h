#pragma once

#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/SearchBoxStyle.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SearchResultInfo.h>
#include <UiFramework/Controls/TextCommitReason.h>

namespace rocks::ui {

class ActivityIndicator;
class Button;
class EditableTextBox;
class Image;
class TextLabel;
class TextShaper;
class UiTimer;

// 검색 상자 값이다(UE SSearchBox·"SearchBox" 스타일 — Docs/Design/UiToolkit 26.6절): 아이콘 14,
// 늦춘 바뀜 알림 0.25초. 아이콘 칸 여백은 SearchBoxStyle.imagePadding, 결과 칸 여백은 테마 키
// ("SearchBox.ResultTextPadding"·"SearchBox.ResultButtonPadding" — 42장)다.
inline constexpr float SearchBoxIconSize = 14.0f;
inline constexpr double SearchBoxChangeDelaySeconds = 0.25;
// 글자 칸 오른쪽 끝의 빈칸이다 — 양 끝이 둥근 상자라 글자가 둥근 곳에 닿지 않게 한다(UE SSearchBox의
// SSpacer 7).
inline constexpr float SearchBoxTrailingSpace = 7.0f;
// 찾는 중 표시의 반지름과 오른쪽 여백이다(UE SCircularThrobber Radius 9, Padding (0, 0, 2, 0)).
inline constexpr float SearchBoxBusyRadius = 9.0f;
inline constexpr float SearchBoxBusyTrailingSpace = 2.0f;
inline constexpr TextLiteral SearchBoxDefaultHint = Loc("UiFramework.SearchBox.Hint", "Search");

// 모든 패널의 검색 칸이다(Docs/Design/UiToolkit 26.6절 — UE SSearchBox). 한 줄 편집 상자 왼쪽에
// 돋보기(글자가 비었을 때)와 지우기 X 버튼(글자가 있을 때 — 누르면 비우고 바뀜·확정을 알린다)을
// 둔다(X는 비우고 바뀜만 바로 알린 뒤 초점을 상자로 — UE OnClearSearch). X는 초점을 받으므로
// 누르면 상자가 초점을 잃어 그때까지 친 글자가 먼저 확정된다(UE IsFocusable(true)). 초점이
// 있는 동안 글자 바뀜 알림을 0.25초 늦추고(UE DelayChangeNotificationsWhileTyping),
// 확정이 오면 대기 중인 바뀜을 먼저 알린다. 초점 받을 때 전체 선택, Esc는 되돌림이다. 검색 결과
// 정보가 있으면 "n / m"과 이전·다음 화살표를 보인다(UE SearchResultData — 콜백 인자는 다음이면 참).
// 스타일 키 "SearchBox"(SearchBoxStyle — 편집 상자 외곽선 Secondary·Hover·Primary, 아이콘 칸 여백).
//
// 사용 예(Outliner):
//   auto search = SharedPtr<SearchBox>::TryMake(allocator, allocator, shaper, platform);
//   (void)search.Value()->Initialize({.hint = Loc("Outliner.Search", "Search..."), .fontSize = 13,
//       .onTextChanged = Delegate<void(StringView)>::CreateLambda(
//           [&](StringView text) noexcept { outliner.SetFilter(text); })});
class ROCKS_UIFRAMEWORK_API SearchBox final : public Element {
    ROCKS_UI_ELEMENT(SearchBox, Element)

public:
    struct Args {
        // 비우면 힌트가 없다.
        Text hint = SearchBoxDefaultHint;
        StringView text{};
        // 0이면 NormalFontSize다.
        float fontSize = 0;
        bool delayChanges = true;
        double delaySeconds = SearchBoxChangeDelaySeconds;
        Delegate<void(StringView)> onTextChanged{};
        Delegate<void(StringView, TextCommitReason)> onTextCommitted{};
        // 검색 결과 이동(이전 = 거짓, 다음 = 참)이다.
        Delegate<void(bool)> onSearch{};
    };

    SearchBox(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~SearchBox() noexcept override;

    // 상자·아이콘·버튼을 만든다. 한 번만 부른다(AlreadyExists). 글꼴 크기가 양의 유한수가 아니거나
    // 늦춤이 음수·비유한이면 InvalidArgument다.
    Result<void> Initialize(Args&& args) noexcept;
    // 이 칸만의 모양이다. 정하면 테마의 "SearchBox" 스타일을 따르지 않는다. Initialize 뒤에 부른다
    // (NotReady). 쓸 수 없는 값이면 InvalidArgument이고 앞 모양이 남는다. Box의 SetStyle은 아이콘
    // 칸의 여백을 덮으므로 쓰지 않는다.
    //
    // 사용 예(알약 모양):
    //   SearchBoxStyle style = search->GetStyle();
    //   style.textBox.normal = StyleBrush::Pill(ThemeSlot::Input);
    //   style.imagePadding.x = 10;
    //   (void)search->SetStyle(style);
    Result<void> SetStyle(const SearchBoxStyle& style) noexcept;
    const SearchBoxStyle& GetStyle() const noexcept;
    EditableTextBox* Box() const noexcept;
    StringView GetText() const noexcept;
    // 글자를 바꾼다(알리지 않는다 — 앱이 넣는 값). 글자가 달라지면 아직 알리지 않은 바뀜은
    // 버린다.
    Result<void> SetText(StringView text) noexcept;
    // X 버튼과 같다: 비우고 바뀜을 바로 알린 뒤 user의 초점을 상자로 돌린다(확정은 아니다 — UE
    // OnClearSearch). X 버튼은 누른 사용자다(Button::ActivatingUser). 초점을 옮기지 못하면 경고
    // 로그다.
    void Clear(uint32 user) noexcept;
    // Initialize로 받은 알림을 모두 끊는다. 알림을 받는 쪽이 이 칸보다 먼저 사라질 때 부른다.
    void ResetCallbacks() noexcept;
    // 오래 걸리는 검색이 도는 동안 켠다 — 맨 왼쪽에 도는 점을 보인다(UE SSearchBox IsSearching).
    // 기본은 끔이다. Initialize 전이면 하는 일이 없다.
    //
    // 사용 예:
    //   search->SetSearching(true);    // 검색 작업을 시작할 때
    //   search->SetSearching(false);   // 결과가 모두 왔을 때
    void SetSearching(bool searching) noexcept;
    bool IsSearching() const noexcept;
    // 검색 결과 정보다(없으면 "n / m"·화살표를 숨긴다).
    void SetSearchResult(Optional<SearchResultInfo> result) noexcept;
    // 시험: 대기 중인 늦춘 알림이 있는지, X 버튼, 결과 이동 버튼(다음이면 참).
    bool HasPendingChange() const noexcept;
    Button* ClearButton() const noexcept;
    Button* ResultButton(bool next) const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    // 받은 초점은 안쪽 상자로 넘긴다(UE SSearchBox — 상자가 다시 편집기로 넘긴다, 22.2절).
    SharedPtr<Element> FocusDelegate() const noexcept override;
    // EditableTextBox와 같이 안쪽 편집기와 접근성 노드 하나가 된다.
    AccessibleRole GetAccessibleRole() const noexcept override;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    Result<void> ApplyBoxStyle() noexcept;
    // 고칠 곳이 없는 자리(테마·결과 표시)에서 부른다. 실패는 경고 로그다.
    void RefreshBoxStyle() noexcept;
    void HandleChanged(StringView text) noexcept;
    void HandleCommitted(StringView text, TextCommitReason reason) noexcept;
    void FlushPending() noexcept;
    void RefreshIcons() noexcept;
    Result<SharedPtr<Button>> MakeIconButton(VectorImageKey icon, const ButtonStyle& style,
                                             bool focusable) noexcept;
    Result<void> MakeBusyIndicator() noexcept;
    // 찾는 중 표시가 차지하는 폭이다(숨었으면 0).
    float BusyWidth() const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    float fontSize_ = 0;
    bool initialized_ = false;
    bool delayChanges_ = true;
    double delaySeconds_ = SearchBoxChangeDelaySeconds;
    SearchBoxStyle style_;
    bool styleExplicit_ = false;
    // 왼쪽 칸 테마 값(결과 글자·결과 단추 내용 여백)이다.
    Vec4 resultTextPadding_ = DefaultMetricValue(SearchBoxResultTextPaddingMetric);
    float resultButtonPadding_ = DefaultMetricValue(SearchBoxResultButtonPaddingMetric);
    SharedPtr<EditableTextBox> box_;
    SharedPtr<Image> glass_;
    SharedPtr<ActivityIndicator> busy_;
    SharedPtr<Button> clear_;
    SharedPtr<TextLabel> resultLabel_;
    SharedPtr<Button> previous_;
    SharedPtr<Button> next_;
    Optional<SearchResultInfo> result_{};
    SharedPtr<UiTimer> timer_;
    String pending_;
    bool hasPending_ = false;
    Delegate<void(StringView)> changed_;
    Delegate<void(StringView, TextCommitReason)> committed_;
    Delegate<void(bool)> search_;
};

} // namespace rocks::ui
