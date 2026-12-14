#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/OutputLogStyle.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SuggestionTextBox.h>

namespace rocks::ui {

class ListView;
class MenuAnchor;
class OutputLogRowSource;
class SearchBox;
class TextShaper;
class UiTimer;
class VerticalStack;

// Output Log가 sink를 다시 읽는 간격(초)이다(UE SOutputLog도 Tick에서 모아 갱신한다 — 37.3절).
inline constexpr double OutputLogRefreshSeconds = 0.2;
// 콘솔 입력 상자의 기본 힌트다(UE SConsoleInputBox "Enter Console Command" — 창 언어를 따른다).
inline constexpr TextLiteral OutputLogCommandHint =
    Loc("ToolElements.OutputLog.CommandHint", "Enter Console Command");
// 글자 복사가 실패해 잃은 항목의 줄 글자다(RingLogEntry::lost — 37.2절). 로그 줄 내용(데이터)이라
// 번역하지 않는다.
inline constexpr StringView OutputLogLostMessage = "<message lost: out of memory>";

// Output Log 수준 묶음이다(UE Verbosity 메뉴 — Messages는 Trace·Debug·Info, Warnings는 Warning,
// Errors는 Error·Fatal).
enum class OutputLogVerbosity : uint8 {
    Messages,
    Warnings,
    Errors
};
inline constexpr usize OutputLogVerbosityCount = static_cast<usize>(OutputLogVerbosity::Errors) + 1;

// 수준 묶음별 거르기다(UE SOutputLog.cpp 1944–2040행 None·Filtered·All).
enum class OutputLogLevelFilter : uint8 {
    // 분류와 무관하게 보인다.
    All,
    // 켠 분류의 것만 보인다(기본).
    Filtered,
    // 숨긴다.
    None
};

// 엔진 Output Log다(Docs/Design/UiToolkit 37.3절 — UE SOutputLog).
// - 위 줄: 검색 "Search Log"·Filters 메뉴(Verbosity — 묶음마다 None·Filtered·All 세그먼트,
//   Category Filters — Show All 토글과 이름순 분류 체크).
// - 가상 줄 목록: Mono 9, 경고·오류 색, 여러 개 고르기, Ctrl+C·행 메뉴 Copy·Select All·Clear Log.
// - 아래 콘솔 입력: onCommand가 있을 때, 제안·이력은 SuggestionTextBox.
// sink를 OutputLogRefreshSeconds마다 다시 읽고(판이 바뀌었을 때만), 사용자가 위로 스크롤하지
// 않았으면 끝을 따라간다(UE bIsUserScrolled). 거르기·검색을 바꾸면 끝으로 간다(UE
// RequestForceScroll). 명령 해석은 앱 몫이다.
//
// 사용 예:
//   auto log = SharedPtr<OutputLog>::TryMake(allocator, allocator, shaper, platform);
//   if (!log) { return log.Error(); }
//   auto ready = log.Value()->Initialize(
//       {.sink = ringSink, .onCommand = Delegate<void(StringView)>::CreateLambda(Execute)});
//   if (!ready) { return ready; }
class ROCKS_TOOLELEMENTS_API OutputLog final : public Element {
    ROCKS_UI_ELEMENT(OutputLog, Element)

public:
    struct Args {
        // 읽을 고리 sink다(필수). 이 부품보다 오래 산다(공유로 쥔다).
        SharedPtr<RingLogSink> sink{};
        // 입력 한 줄이 확정됐다(없으면 입력 줄이 없다).
        Delegate<void(StringView)> onCommand{};
        SuggestionTextBox::SuggestionFactory onSuggestions{};
        SuggestionTextBox::HistoryFactory onHistory{};
        // 입력 줄 힌트다(빈 Text면 힌트 없음).
        Text commandHint = OutputLogCommandHint;
    };

    OutputLog(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~OutputLog() noexcept override;

    // 한 번만 부른다(AlreadyExists). sink·shaper가 없으면 InvalidArgument, 셰이퍼가 Mono 글꼴의 줄
    // 높이를 주지 않으면 InvalidArgument, 할당·셰이핑 실패는 그 오류다.
    Result<void> Initialize(Args&& args) noexcept;
    // sink를 지금 다시 읽는다(타이머가 부른다 — 시험은 직접). 판이 같으면 아무것도 하지 않는다.
    // 읽기에 실패하면 경고하고 줄을 비운다(옛 줄로 남지 않는다).
    void Refresh() noexcept;
    // 거르기다(바뀌면 보이는 줄을 다시 고르고 끝으로 간다). Initialize 전에도 값은 둔다.
    void SetLevelFilter(OutputLogVerbosity verbosity, OutputLogLevelFilter filter) noexcept;
    OutputLogLevelFilter LevelFilter(OutputLogVerbosity verbosity) const noexcept;
    // 분류를 켜고 끈다(본 적 없는 분류는 아무것도 하지 않는다). 분류는 이름순이다.
    void SetCategoryEnabled(StringView category, bool enabled) noexcept;
    bool IsCategoryEnabled(StringView category) const noexcept;
    usize CategoryCount() const noexcept;
    StringView CategoryName(usize index) const noexcept;
    // UE "Show All": 모두 켜져 있으면 모두 끄고, 아니면 모두 켠다. AreAllCategoriesShown은 그
    // 체크다.
    void ToggleShowAllCategories() noexcept;
    bool AreAllCategoriesShown() const noexcept;
    // 검색 글자다(ASCII 대소문자 무시 부분 문자열 — 검색 상자와 같다).
    Result<void> SetSearchText(StringView text) noexcept;
    // 이 보기만 비운다(행 메뉴 Clear Log — UE OnClearLog처럼 sink는 그대로, 같은 sink를 보는 다른
    // 보기는 그대로다). 그 뒤 오는 기록만 보인다.
    void ClearLog() noexcept;
    // 보이는 모든 줄을 고른다(행 메뉴 Select All).
    void SelectAllLines() noexcept;
    // 고른 줄을 보이는 순서로 줄바꿈으로 이어 out에 쓴다(Ctrl+C·Copy가 클립보드에 넣는 글자).
    Result<void> SelectedText(String& out) const noexcept;
    // 고른 줄을 클립보드에 넣는다(고른 줄이 없으면 아무것도 하지 않는다 — 클립보드가 없으면 경고).
    void CopySelection() noexcept;
    // 보이는 줄이다(시험·접근성).
    usize VisibleLineCount() const noexcept;
    StringView VisibleLineText(usize index) const noexcept;
    LogLevel VisibleLineLevel(usize index) const noexcept;
    // 지금 끝을 따라가는지다(사용자가 위로 스크롤하면 멈추고 끝으로 오면 다시 따라간다).
    bool IsFollowingTail() const noexcept;
    // 목록 행 높이다(Mono 글꼴 줄 높이 — 스타일 글꼴이 바뀌면 다시 잰다).
    float RowHeight() const noexcept;
    ListView* List() const noexcept;
    SearchBox* Search() const noexcept;
    MenuAnchor* FiltersButton() const noexcept;
    MenuAnchor* RowMenu() const noexcept;
    // 입력 줄이다(onCommand가 없으면 nullptr).
    SuggestionTextBox* Input() const noexcept;
    const OutputLogStyle& GetStyle() const noexcept;
    // 명시 스타일이다(앱 스타일 "OutputLog"보다 앞선다). 글꼴이 바뀌면 행 높이를 다시 재고 행을
    // 다시 셰이핑한다(실패는 경고 — 앞 스타일로 남는다).
    void SetStyle(const OutputLogStyle& style) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    // 글꼴 언어가 바뀌었으면(셰이퍼 세대) 행 높이를 새 글꼴로 다시 재고 보이는 행을 다시
    // 셰이핑한다(행은 묶지 않은 값 레이블이다 — Docs/Design/Localization 9.3절 LZ3f4).
    void ApplyTextContext(const UiHostServices& host) noexcept override;
    // 붙은 창의 Application에서 다시 읽기 타이머를 시작한다(창이 바뀌면 다시).
    void OnUiHostServicesChanged() noexcept override;

private:
    friend class OutputLogRowSource;

    // 메시지 한 줄이다(entry의 message 안 [offset, offset+length) — 탭은 행 글자에서 공백으로).
    struct Line {
        uint64 key = 0;
        usize entry = 0;
        usize offset = 0;
        usize length = 0;
        bool first = true;
    };
    struct Category {
        explicit Category(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        bool enabled = true;
    };

    Result<void> BuildTopBar(VerticalStack& stack) noexcept;
    Result<void> BuildInput(VerticalStack& stack, Args& args) noexcept;
    Result<SharedPtr<Element>> MakeFiltersMenu() noexcept;
    Result<SharedPtr<Element>> MakeRowMenu() noexcept;
    // 지금 스타일 글꼴로 행 높이를 재고 목록에 준다.
    Result<void> UpdateRowHeight() noexcept;
    // 스타일을 바꾸고(글꼴이 바뀌면 행 높이를 다시 잰다) 행을 다시 셰이핑한다.
    void ApplyOutputStyle(const OutputLogStyle& style) noexcept;
    // 스타일 여백을 칸 앞 간격에 다시 넣는다(만든 뒤 — 바깥 여백은 배치가 읽는다).
    Result<void> ApplySpacing(const OutputLogStyle& style) noexcept;
    // sink 항목을 줄로 나누고 새 분류를 더한다(다 만든 뒤에만 바꾼다).
    Result<void> RebuildLines() noexcept;
    // 줄·보이는 줄을 비운다(읽기 실패 — 옛 줄 자리가 새 항목을 가리키지 않게).
    void ResetLines() noexcept;
    // 거르기·검색으로 보이는 줄을 다시 고르고 목록을 갱신한다. forceTail이면 끝으로 간다.
    void Refilter(bool forceTail) noexcept;
    // 목록 행을 다시 묶는다(보이는 줄·스타일·글꼴 언어가 바뀐 뒤). 목록 Refresh가 지운 범위
    // 기준(anchor — 갱신 전에 읽은 값)을 되살리고, 끝을 따라가는 중이면 끝으로 간다.
    void RefreshRows(Optional<uint64> anchor) noexcept;
    bool Passes(const Line& line) const noexcept;
    // 줄의 행 글자를 out에 쓴다("[분류] " + 첫 줄, 이어지는 줄은 그대로, 탭은 공백 넷).
    Result<void> LineText(const Line& line, String& out) const noexcept;
    Category* FindCategory(StringView name) noexcept;
    const Category* FindCategory(StringView name) const noexcept;
    // 분류를 이름순 자리에 더한다.
    Result<void> AddCategory(StringView name) noexcept;
    // 배치 뒤 목록 위치로 끝 따라가기를 정한다(사용자 스크롤만 바꾼다).
    void UpdateFollowTail() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    SharedPtr<RingLogSink> sink_;
    Delegate<void(StringView)> onCommand_;
    SharedPtr<OutputLogRowSource> rows_;
    SharedPtr<VerticalStack> stack_;
    SharedPtr<SearchBox> search_;
    SharedPtr<MenuAnchor> filters_;
    // 위 줄(검색·Filters)과 Filters 단추 안 줄·글자다(간격을 다시 넣는다).
    SharedPtr<Element> bar_;
    SharedPtr<Element> filterContent_;
    SharedPtr<Element> filterLabel_;
    SharedPtr<ListView> list_;
    SharedPtr<Element> body_;
    SharedPtr<SuggestionTextBox> input_;
    SharedPtr<MenuAnchor> rowMenu_;
    SharedPtr<UiTimer> timer_;
    Array<RingLogEntry> entries_;
    Array<Line> lines_;
    // 보이는 줄(lines_ 자리)과 그 행 글자다.
    Array<uint32> visible_;
    Array<String> visibleText_;
    Array<Category> categories_;
    String searchText_;
    OutputLogLevelFilter levelFilters_[OutputLogVerbosityCount] = {OutputLogLevelFilter::Filtered,
                                                                   OutputLogLevelFilter::Filtered,
                                                                   OutputLogLevelFilter::Filtered};
    OutputLogStyle style_{};
    bool styleExplicit_ = false;
    uint64 revision_ = 0;
    // 이 보기에서 지운 마지막 순서 번호다(ClearLog — 이하 항목은 보이지 않는다).
    uint64 clearedThrough_ = 0;
    float rowHeight_ = 0;
    // 행 높이를 잰 셰이퍼 세대다(TextShaper::ShapingGeneration — 다르면 글꼴 언어가 바뀐 것이다).
    uint64 rowGeneration_ = 0;
    // 사용자 스크롤 판정이다: 마지막으로 본 목록 위치와, 우리가 끝으로 보낸 뒤 아직 배치되지
    // 않았는지.
    double lastOffset_ = 0;
    bool tailRequested_ = false;
    bool followTail_ = true;
    bool initialized_ = false;
};

} // namespace rocks::ui
