#include "OutputLogFold.h"
#include "OutputLogRowSource.h"

#include <Base/InitializerList.h>
#include <ConsoleUi/ConsoleUiLog.h>
#include <ConsoleUi/OutputLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SegmentOption.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

// 위 줄 단추의 아이콘 크기다(UE "Icons.Filter"·"Icons.Settings" 16 — 여백은 OutputLogStyle).
constexpr Vec2 OutputLogBarIconSize{16, 16};
// 검색 상자가 남는 폭을 나눠 갖는 몫이다(UE 1341행 FillWidth(.65f) — 나머지 두 칸은 1).
constexpr float OutputLogSearchWeight = 0.65f;
// 끝에서 이 픽셀 안이면 끝에 있다고 본다(줄 높이 반올림 여유).
constexpr float OutputLogTailTolerance = 2.0f;
// 줄 키 = 순서 번호 << 이 값 | 메시지 안 줄 번호다(메시지 하나에 이보다 많은 줄은 앞만 보인다 —
// 경고).
constexpr uint32 OutputLogLineKeyBits = 20;
constexpr usize OutputLogMaxLinesPerMessage = usize{1} << OutputLogLineKeyBits;
// 탭 하나를 바꾸는 공백 수다(UE SOutputLog 1560행 — 탭은 공백 넷).
constexpr StringView OutputLogTabSpaces = "    ";
constexpr TextLiteral OutputLogSearchHint = Loc("ConsoleUi.OutputLog.SearchHint", "Search Log");
constexpr TextLiteral OutputLogFiltersLabel = Loc("ConsoleUi.OutputLog.Filters", "Filters");
constexpr TextLiteral OutputLogFiltersToolTip =
    Loc("ConsoleUi.OutputLog.FiltersToolTip", "Add an output log filter.");
constexpr TextLiteral OutputLogSettingsLabel = Loc("ConsoleUi.OutputLog.Settings", "Settings");
// Filters 메뉴 문구다(UE SOutputLog.cpp 1944–2063행).
constexpr TextLiteral OutputLogVerbosityHeading = Loc("ConsoleUi.OutputLog.Verbosity", "Verbosity");
constexpr TextLiteral OutputLogCategoriesHeading =
    Loc("ConsoleUi.OutputLog.Categories", "Categories");
constexpr TextLiteral OutputLogCategoryFiltersLabel =
    Loc("ConsoleUi.OutputLog.CategoryFilters", "Category Filters");
constexpr TextLiteral OutputLogShowAllLabel = Loc("ConsoleUi.OutputLog.ShowAll", "Show All");
// 행 메뉴 문구다(UE "Copy"·"Select All"·"Clear Log" — 1636행).
constexpr TextLiteral OutputLogCopyLabel = ui::CommonText::Copy;
constexpr TextLiteral OutputLogSelectAllLabel = ui::CommonText::SelectAll;
constexpr TextLiteral OutputLogClearLabel = Loc("ConsoleUi.OutputLog.Clear", "Clear Log");
// 줄 높이를 재는 글자다(위·아래로 긴 글자).
constexpr StringView OutputLogProbeText = "Wg[]";

constexpr TextLiteral VerbosityLabels[OutputLogVerbosityCount] = {
    Loc("ConsoleUi.OutputLog.Messages", "Messages"),
    Loc("ConsoleUi.OutputLog.Warnings", "Warnings"), Loc("ConsoleUi.OutputLog.Errors", "Errors")};
// UE 세그먼트 순서(None·Filtered·All)의 글자다.
constexpr TextLiteral FilterNoneLabel = Loc("ConsoleUi.OutputLog.FilterNone", "None");
constexpr TextLiteral FilterFilteredLabel = Loc("ConsoleUi.OutputLog.FilterFiltered", "Filtered");
constexpr TextLiteral FilterAllLabel = Loc("ConsoleUi.OutputLog.FilterAll", "All");

// 세그먼트마다의 툴팁이다(UE SOutputLog 1971–2040행).
struct FilterToolTips {
    TextLiteral none;
    TextLiteral filtered;
    TextLiteral all;
};

constexpr FilterToolTips VerbosityToolTips[OutputLogVerbosityCount] = {
    {Loc("ConsoleUi.OutputLog.NoMessagesToolTip", "No messages will be shown."),
     Loc("ConsoleUi.OutputLog.FilteredMessagesToolTip",
         "Show messages from the enabled categories."),
     Loc("ConsoleUi.OutputLog.AllMessagesToolTip",
         "Show all messages, ignoring whether or not the category is enabled.")},
    {Loc("ConsoleUi.OutputLog.NoWarningsToolTip", "No warnings will be shown."),
     Loc("ConsoleUi.OutputLog.FilteredWarningsToolTip",
         "Show warnings from the enabled categories."),
     Loc("ConsoleUi.OutputLog.AllWarningsToolTip",
         "Show all warnings, ignoring whether or not the category is enabled.")},
    {Loc("ConsoleUi.OutputLog.NoErrorsToolTip", "No errors will be shown."),
     Loc("ConsoleUi.OutputLog.FilteredErrorsToolTip", "Show errors from the enabled categories."),
     Loc("ConsoleUi.OutputLog.AllErrorsToolTip",
         "Show all errors, ignoring whether or not the category is enabled.")},
};
constexpr TextLiteral OutputLogCategoryFiltersToolTip = Loc(
    "ConsoleUi.OutputLog.CategoryFiltersToolTip", "Select the log categories that are displayed.");
constexpr TextLiteral OutputLogShowAllToolTip =
    Loc("ConsoleUi.OutputLog.ShowAllToolTip", "Filter the Output Log to show all categories");
constexpr TextLiteral OutputLogCategoryToolTip = Loc(
    "ConsoleUi.OutputLog.CategoryToolTip", "Filter the Output Log to show category: {Category}");
// 분류 강조 묶음이다(UE SOutputLog::ExtendTextBoxMenu).
constexpr TextLiteral OutputLogCategoryHeading =
    Loc("ConsoleUi.OutputLog.CategoryHeading", "Category {Category}");
constexpr TextLiteral OutputLogHighlightLabel =
    Loc("ConsoleUi.OutputLog.HighlightCategory", "Highlight category {Category}");
constexpr TextLiteral OutputLogHighlightToolTip = Loc(
    "ConsoleUi.OutputLog.HighlightCategoryToolTip", "Highlights all messages for this category");
constexpr TextLiteral OutputLogStopHighlightLabel =
    Loc("ConsoleUi.OutputLog.StopHighlightCategory", "Remove category highlights");
constexpr TextLiteral OutputLogStopHighlightToolTip =
    Loc("ConsoleUi.OutputLog.StopHighlightCategoryToolTip",
        "Stop highlighting all messages for this category");
constexpr TextLiteral OutputLogClearToolTip =
    Loc("ConsoleUi.OutputLog.ClearToolTip", "Clears all log messages");

OutputLogVerbosity VerbosityOf(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Warning:
        return OutputLogVerbosity::Warnings;
    case LogLevel::Error:
    case LogLevel::Fatal:
        return OutputLogVerbosity::Errors;
    case LogLevel::Trace:
    case LogLevel::Debug:
    case LogLevel::Info:
        break;
    }

    return OutputLogVerbosity::Messages;
}

// ASCII 대소문자 무시 사전순 비교다(분류 이름순).
bool LessFolded(StringView a, StringView b) noexcept {
    const usize count = a.ByteCount() < b.ByteCount() ? a.ByteCount() : b.ByteCount();
    for (usize i = 0; i < count; ++i) {
        const char x = FoldAscii(a.Data()[i]);
        const char y = FoldAscii(b.Data()[i]);
        if (x != y) {
            return x < y;
        }
    }

    return a.ByteCount() < b.ByteCount();
}

// UE AppendFormatLogLine의 시각 글자다(Misc/OutputDeviceHelper.cpp 20–45행). 대괄호 안 둘째 칸은
// 프레임 번호의 끝 세 자리다.
void AppendTimestamp(StringBuilder<>& out, const RingLogEntry& entry,
                     OutputLogTimestamps timestamps, uint64 startNanoseconds) noexcept {
    constexpr uint64 FrameDigits = 1000;
    const uint64 frame = entry.frame % FrameDigits;
    if (timestamps == OutputLogTimestamps::None) {
        return;
    }

    if (timestamps == OutputLogTimestamps::SinceStart) {
        constexpr double NanosecondsPerSecond = 1.0e9;
        const double seconds =
            entry.monotonicNanoseconds > startNanoseconds
                ? static_cast<double>(entry.monotonicNanoseconds - startNanoseconds) /
                      NanosecondsPerSecond
                : 0.0;
        (void)out.TryAppendFormat("[{:07.2f}][{:3}]", seconds, frame);
        return;
    }

    // 시각을 모르는 줄에는 붙이지 않는다.
    auto time = entry.utcTicks > 0 ? DateTime::TryFromTicks(entry.utcTicks)
                                   : Result<DateTime>::Failure(ErrorCode::NotFound);
    if (time && timestamps == OutputLogTimestamps::Local) {
        time = time.Value().TryToLocal();
    }

    if (!time) {
        return;
    }

    const DateTime& at = time.Value();
    (void)out.TryAppendFormat("[{:04}.{:02}.{:02}-{:02}.{:02}.{:02}:{:03}][{:3}]", at.Year(),
                              at.Month(), at.Day(), at.Hour(), at.Minute(), at.Second(),
                              at.Millisecond(), frame);
}

} // namespace

OutputLog::OutputLog(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      entries_(allocator), lines_(allocator), visible_(allocator), visibleText_(allocator),
      categories_(allocator), hiddenNames_(allocator), searchText_(allocator),
      highlighted_(allocator), menuCategory_(allocator) {
}

OutputLog::~OutputLog() noexcept = default;

Result<void> OutputLog::Initialize(Args&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.sink || !shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto rows = SharedPtr<OutputLogRowSource>::TryMake(allocator_, *this);
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto body = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto menu = MenuAnchor::MakeContextAnchor(allocator_);
    if (!rows || !stack || !body || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto list = SharedPtr<ListView>::TryMake(allocator_, allocator_, *rows.Value());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    sink_ = args.sink;
    onCommand_ = Move(args.onCommand);
    fillRowMenu_ = Move(args.fillRowMenu);
    fillSettingsMenu_ = Move(args.fillSettingsMenu);
    onFiltersChanged_ = Move(args.onFiltersChanged);
    rows_ = rows.Value();
    stack_ = stack.Value();
    list_ = list.Value();
    body_ = body.Value();
    rowMenu_ = menu.Value();
    rowMenu_->SetMenuFactory(MenuAnchor::MenuFactory::CreateRaw(this, &OutputLog::MakeRowMenu));
    // 글 상자처럼 보인다: 줄 바탕과 올림 바탕이 없고 고른 줄만 칠한다(바탕은 OnPaint가 그린다).
    TableRowStyle lines = DefaultSimpleTableRowStyle();
    lines.evenRowHovered = lines.evenRow;
    lines.oddRowHovered = lines.oddRow;
    lines.selectedText = lines.text;
    list_->SetRowStyle(lines);
    list_->SetSelectionMode(ListSelectionMode::Multi);

    // 실패한 단계를 남긴다(원인을 바로 알 수 있게).
    StringView step = "row height";
    auto built = UpdateRowHeight();
    if (built) {
        step = "list";
        built = body_->Construct({.content = list_, .padding = style_.listPadding});
    }

    if (built) {
        step = "top bar";
        built = BuildTopBar(*stack_, args.barEnd);
    }

    if (built) {
        built = stack_->TryAddSlot(body_, {.rule = StackSizeRule::Fill, .before = style_.barGap});
    }

    if (built) {
        step = "input";
        built = BuildInput(*stack_, args);
    }

    if (built) {
        step = "children";
        built = TryAddChild(stack_);
    }

    if (built) {
        built = TryAddChild(rowMenu_);
    }

    if (!built) {
        Log::Error(LogConsoleUi, "The output log could not build its {Step}: {Error}", step,
                   ErrorCodeName(built.Error()));
        return built;
    }

    initialized_ = true;
    Refresh();
    return Result<void>::Success();
}

Result<void> OutputLog::UpdateRowHeight() noexcept {
    // 행 높이는 스타일 글꼴의 줄 높이다(한 줄 고정 — 37.3절).
    auto probe = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    if (!probe) {
        return Result<void>::Failure(probe.Error());
    }

    const TextShapeRun probeRun[] = {
        {.byteEnd = OutputLogProbeText.ByteCount(), .font = style_.text.font}};
    if (auto shaped = shaper_->ShapeRuns(allocator_, *probe.Value(), OutputLogProbeText, probeRun,
                                         {.defaultFont = style_.text.font});
        !shaped) {
        return shaped;
    }

    const float height = probe.Value()->LineHeight();
    if (!(height > 0)) {
        // 셰이퍼가 줄 높이를 주지 않았다 — 목록 행 높이를 정할 수 없다(조용히 기본값을 쓰지
        // 않는다).
        Log::Error(LogConsoleUi, "The output log font has no line height ({Height})", height);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto set = list_->SetRowHeight(height); !set) {
        return set;
    }

    rowHeight_ = height;
    rowGeneration_ = shaper_->ShapingGeneration();
    return Result<void>::Success();
}

void OutputLog::ApplyTextContext(const UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    if (!initialized_ || shaper_->ShapingGeneration() == rowGeneration_) {
        return;
    }

    // 글꼴 언어가 바뀌었다(9.3절 LZ3f4) — 줄 높이가 달라질 수 있으므로 다시 재고, 보이는 행을 다시
    // 묶어 새 글리프로 셰이핑한다(범위 기준·끝 따라가기는 그대로 — 줄 높이가 커져도 끝에 붙어
    // 있던 로그는 끝을 보인다). 재기가 실패하면 옛 높이로 두고 세대도 그대로라 다음 문구 적용 때
    // 다시 시도한다(행은 그래도 새 글리프로 다시 셰이핑한다).
    const Optional<uint64> anchor = list_->RangeAnchorKey();
    if (auto measured = UpdateRowHeight(); !measured) {
        Log::Warning(LogConsoleUi,
                     "The output log row height could not be measured in the new font language: "
                     "{Error}",
                     ErrorCodeName(measured.Error()));
    }

    RefreshRows(anchor);
}

Result<SharedPtr<ComboButton>>
OutputLog::MakeBarButton(const VectorImageKey& icon, const Text& text,
                         Result<SharedPtr<Element>> (OutputLog::*makeMenu)() noexcept,
                         SharedPtr<Element>& label) noexcept {
    using ButtonResult = Result<SharedPtr<ComboButton>>;
    auto button = SharedPtr<ComboButton>::TryMake(allocator_, allocator_);
    auto content = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto image = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto made = MakePlainLabel(allocator_, shaper_, text, NormalFontSize);
    if (!button || !content || !image || !made) {
        return ButtonResult::Failure(!made ? made.Error() : ErrorCode::OutOfMemory);
    }

    image.Value()->SetDesiredSize(OutputLogBarIconSize);
    image.Value()->SetVisibility(Visibility::HitTestInvisible);
    made.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = image.Value()->SetStyleBrush(
        StyleBrush::Svg(icon, OutputLogBarIconSize, ThemeSlot::Foreground));
    if (built) {
        built = content.Value()->TryAddSlot(image.Value(), {.alignment = StackAlignment::Center});
    }

    if (built) {
        built = content.Value()->TryAddSlot(
            made.Value(), {.before = style_.filterLabelGap, .alignment = StackAlignment::Center});
    }

    if (built) {
        built = button.Value()->Construct(
            {.content = content.Value(),
             .makeMenu = MenuAnchor::MenuFactory::CreateRaw(this, makeMenu)});
    }

    if (built) {
        built =
            button.Value()->SetThemeComboStyle(SimpleComboBoxStyleName, DefaultSimpleComboBoxStyle);
    }

    if (!built) {
        return ButtonResult::Failure(built.Error());
    }

    label = made.Value();
    return button;
}

Result<void> OutputLog::BuildTopBar(VerticalStack& stack,
                                    const SharedPtr<Element>& barEnd) noexcept {
    auto bar = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto search = SharedPtr<SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto gap = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!bar || !search || !gap) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto filters = MakeBarButton(icons::Filter, OutputLogFiltersLabel, &OutputLog::MakeFiltersMenu,
                                 filterLabel_);
    if (!filters) {
        return Result<void>::Failure(filters.Error());
    }

    search_ = search.Value();
    filters_ = filters.Value();
    OutputLog* self = this;
    auto built = search_->Initialize(
        {.hint = OutputLogSearchHint,
         .onTextChanged =
             Delegate<void(StringView)>::CreateLambda([self](StringView text) noexcept {
                 if (auto set = self->SetSearchText(text); !set) {
                     Log::Warning(LogConsoleUi, "The output log search could not apply: {Error}",
                                  ErrorCodeName(set.Error()));
                 }
             })});
    if (built) {
        built = SetTextToolTip(*filters_, allocator_, shaper_, OutputLogFiltersToolTip);
    }

    // 남는 폭은 UE 칸 비율로 나눈다(1336–1427행): 검색 상자 0.65, 빈칸(UE 줄 수 한도 글) 1,
    // 서랍의 Dock in Layout 단추 1(오른쪽 정렬).
    if (built) {
        built = bar.Value()->TryAddSlot(search_, {.rule = StackSizeRule::Fill,
                                                  .weight = OutputLogSearchWeight,
                                                  .alignment = StackAlignment::Center});
    }

    if (built) {
        built = bar.Value()->TryAddSlot(
            filters_, {.before = style_.barGap, .alignment = StackAlignment::Center});
    }

    gap.Value()->SetVisibility(Visibility::HitTestInvisible);
    if (built) {
        built = bar.Value()->TryAddSlot(
            gap.Value(), {.rule = StackSizeRule::Fill, .weight = barEnd ? 1.0f : 2.0f});
    }

    if (built && barEnd) {
        built = bar.Value()->TryAddSlot(barEnd, {.rule = StackSizeRule::Fill,
                                                 .before = style_.barGap,
                                                 .after = style_.barGap,
                                                 .alignment = StackAlignment::Center,
                                                 .mainAlignment = StackAlignment::End});
    }

    if (built && fillSettingsMenu_.IsBound()) {
        auto settings = MakeBarButton(icons::Settings, OutputLogSettingsLabel,
                                      &OutputLog::MakeSettingsMenu, settingsLabel_);
        built = settings ? bar.Value()->TryAddSlot(settings.Value(),
                                                   {.alignment = StackAlignment::Center})
                         : Result<void>::Failure(settings.Error());
        if (built) {
            settings_ = settings.Value();
        }
    }

    if (built) {
        built = stack.TryAddSlot(bar.Value(), {.before = style_.barGap});
    }

    if (built) {
        barEnd_ = barEnd;
        bar_ = bar.Value();
    }

    return built;
}

Result<void> OutputLog::BuildInput(VerticalStack& stack, Args& args) noexcept {
    if (!onCommand_.IsBound()) {
        return Result<void>::Success();
    }

    auto input = SharedPtr<SuggestionTextBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!input) {
        return Result<void>::Failure(input.Error());
    }

    OutputLog* self = this;
    auto built = input.Value()->Initialize(
        {.listPlacement = args.suggestionPlacement,
         .onShowingSuggestions = Move(args.onSuggestions),
         .onShowingHistory = Move(args.onHistory),
         .onTextCommitted = SuggestionTextBox::CommitHandler::CreateLambda(
             [self](StringView text, TextCommitReason reason) noexcept {
                 if (reason != TextCommitReason::Enter || text.TrimAscii().IsEmpty()) {
                     return;
                 }

                 // 비우기 전에 복사한다(콜백이 받는 글자는 상자 버퍼다).
                 String command(self->allocator_);
                 if (auto copied = command.TryAssign(text); !copied) {
                     Log::Warning(LogConsoleUi, "The console command could not be copied: {Error}",
                                  ErrorCodeName(copied.Error()));
                     return;
                 }

                 if (auto cleared = self->input_->SetText(""); !cleared) {
                     Log::Warning(LogConsoleUi, "The console input could not be cleared: {Error}",
                                  ErrorCodeName(cleared.Error()));
                 }

                 self->onCommand_.ExecuteIfBound(command.View());
                 self->Refresh();
             })});
    if (built) {
        built = input.Value()->Box()->Editor().SetHintText(args.commandHint);
    }

    // 로그 줄과 같은 글꼴이다(UE SConsoleInputBox — "Log.Normal").
    if (built) {
        built = input.Value()->Box()->Editor().SetFont(style_.text.font);
    }

    if (built && !args.commandStart) {
        built = stack.TryAddSlot(input.Value(), {});
    } else if (built) {
        auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
        built =
            row ? row.Value()->TryAddSlot(args.commandStart, {.alignment = StackAlignment::Center})
                : Result<void>::Failure(row.Error());
        if (built) {
            built = row.Value()->TryAddSlot(input.Value(), {.rule = StackSizeRule::Fill,
                                                            .before = style_.barGap,
                                                            .alignment = StackAlignment::Center});
        }

        if (built) {
            built = stack.TryAddSlot(row.Value(), {});
        }

        if (built) {
            inputRow_ = row.Value();
        }
    }

    if (built) {
        input_ = input.Value();
    }

    return built;
}

void OutputLog::Refresh() noexcept {
    if (!initialized_) {
        return;
    }

    const usize before = entries_.Size();
    auto read = sink_->ReadSince(lastSequence_, clearEpoch_, entries_);
    if (!read) {
        // ReadSince는 실패하면 entries_를 바꾸지 않는다 — 옛 줄 그대로 두고 다음에 다시 읽는다.
        Log::Warning(LogConsoleUi, "The output log could not read its sink: {Error}",
                     ErrorCodeName(read.Error()));
        return;
    }

    const RingLogReadSince& delta = read.Value();
    if (!entries_.IsEmpty()) {
        lastSequence_ = entries_[entries_.Size() - 1].sequence;
    }

    if (delta.reset) {
        // sink가 Clear됐거나 처음 읽었다 — entries_는 sink의 모든 항목이다.
        entryOrigin_ = 0;
        entryFront_ = 0;
        if (auto rebuilt = RebuildLines(); !rebuilt) {
            // 줄 자리가 새 항목을 가리키지 않게 비우고 다음 읽기에서 다시 짓게 한다.
            Log::Warning(LogConsoleUi, "The output log lines could not be rebuilt: {Error}",
                         ErrorCodeName(rebuilt.Error()));
            ResetLines();
            clearEpoch_ = 0;
            return;
        }

        Refilter(false);
        return;
    }

    const usize dropped = entryFront_;
    DropFront(delta.oldestSequence);
    if (delta.added == 0 && entryFront_ == dropped) {
        return;
    }

    if (auto appended = AppendLines(before); !appended) {
        Log::Warning(LogConsoleUi, "The output log lines could not be appended: {Error}",
                     ErrorCodeName(appended.Error()));
        ResetLines();
        clearEpoch_ = 0;
        return;
    }

    CompactFront(false);
    RefreshRows({}, true);
}

void OutputLog::ResetLines() noexcept {
    lines_.Clear();
    lineOrigin_ = 0;
    lineFront_ = 0;
    visible_.Clear();
    visibleText_.Clear();
    visibleFront_ = 0;
    if (list_) {
        list_->Refresh();
    }
}

Result<void> OutputLog::AddCategory(StringView name) noexcept {
    // 이름순 자리에 넣는다(UE KeyStableSort — Category Filters 메뉴 순서).
    usize at = 0;
    while (at < categories_.Size() && LessFolded(categories_[at].name.View(), name)) {
        ++at;
    }

    Category category(allocator_);
    if (auto named = category.name.TryAssign(name); !named) {
        return named;
    }

    for (const String& hidden : hiddenNames_) {
        category.enabled = category.enabled && hidden.View() != name;
    }

    return categories_.TryInsert(Move(category), at);
}

Result<void> OutputLog::SplitEntry(usize entryIndex, Array<Line>& out, uint64& truncated) noexcept {
    const RingLogEntry& entry = entries_[entryIndex];
    const uint64 number = entryOrigin_ + entryIndex;
    if (!FindCategory(entry.category.View())) {
        if (auto added = AddCategory(entry.category.View()); !added) {
            return added;
        }
    }

    // 잃은 항목은 고정 문구 한 줄이다(37.2절).
    if (entry.lost) {
        return out.TryPushBack({entry.sequence << OutputLogLineKeyBits, number, 0, 0, true});
    }

    // 줄마다 행이다. 빈 줄은 건너뛰고 첫 비지 않은 줄에 분류를 붙인다. CR·LF·CRLF가 줄바꿈이다
    // (UE SOutputLog.cpp 1543–1575행 — CalculateLineRangesFromString).
    const StringView message = entry.message.View();
    const usize size = message.ByteCount();
    usize begin = 0;
    usize index = 0;
    bool first = true;
    while (begin <= size) {
        usize end = begin;
        while (end < size && message.Data()[end] != '\n' && message.Data()[end] != '\r') {
            ++end;
        }

        if (end > begin) {
            if (index == OutputLogMaxLinesPerMessage) {
                truncated = entry.sequence > truncated ? entry.sequence : truncated;
                break;
            }

            const uint64 key = (entry.sequence << OutputLogLineKeyBits) | index;
            if (auto added = out.TryPushBack({key, number, begin, end - begin, first}); !added) {
                return added;
            }

            first = false;
            ++index;
        }

        if (end >= size) {
            break;
        }

        // CRLF는 줄바꿈 하나다.
        begin = message.Data()[end] == '\r' && end + 1 < size && message.Data()[end + 1] == '\n'
                    ? end + 2
                    : end + 1;
    }

    return Result<void>::Success();
}

Result<void> OutputLog::RebuildLines() noexcept {
    // 앞 버림을 당겨 entries_가 모두 살아 있게 한 뒤 다 만들고서만 바꾼다(실패하면 앞 줄 그대로).
    CompactFront(true);
    Array<Line> lines(allocator_);
    uint64 truncated = 0;
    for (usize e = 0; e < entries_.Size(); ++e) {
        if (entries_[e].sequence <= clearedThrough_) {
            continue;
        }

        if (auto split = SplitEntry(e, lines, truncated); !split) {
            return split;
        }
    }

    ReportTruncation(truncated);

    lines_ = Move(lines);
    lineOrigin_ = 0;
    lineFront_ = 0;
    return Result<void>::Success();
}

Result<void> OutputLog::AppendLines(usize from) noexcept {
    const usize linesBefore = lines_.Size();
    uint64 truncated = 0;
    for (usize e = from; e < entries_.Size(); ++e) {
        if (entries_[e].sequence <= clearedThrough_) {
            continue;
        }

        if (auto split = SplitEntry(e, lines_, truncated); !split) {
            (void)lines_.TryResize(linesBefore);
            return split;
        }
    }

    ReportTruncation(truncated);

    // 새 줄만 거른다(새 분류는 켜진 채라 앞 줄의 거르기는 그대로다 — UE SubmitPendingMessages).
    String text(allocator_);
    usize failures = 0;
    ErrorCode lastFailure = ErrorCode::None;
    for (usize i = linesBefore; i < lines_.Size(); ++i) {
        AppendVisible(lineOrigin_ + i, text, failures, lastFailure);
    }

    if (failures > 0) {
        Log::Warning(LogConsoleUi, "{Count} output log lines could not be shown: {Error}", failures,
                     ErrorCodeName(lastFailure));
    }

    return Result<void>::Success();
}

void OutputLog::ReportTruncation(uint64 truncated) noexcept {
    // 알린 항목은 다시 짓기에서 또 알리지 않는다(경고가 같은 sink로 돌아와 다시 짓기를 부르는
    // 되먹임을 막는다 — Strata는 이 sink가 도구 로그에 붙어 있다).
    if (truncated <= truncationReported_) {
        return;
    }

    truncationReported_ = truncated;
    Log::Warning(LogConsoleUi,
                 "An output log message has more than {Count} lines; the rest is not shown",
                 OutputLogMaxLinesPerMessage);
}

void OutputLog::DropFront(uint64 oldestSequence) noexcept {
    // 뺀 항목의 글자는 바로 놓는다(당기기 전까지 자리만 남는다).
    while (entryFront_ < entries_.Size() && entries_[entryFront_].sequence < oldestSequence) {
        entries_[entryFront_] = RingLogEntry(allocator_);
        ++entryFront_;
    }

    const uint64 firstEntry = entryOrigin_ + entryFront_;
    while (lineFront_ < lines_.Size() && lines_[lineFront_].entry < firstEntry) {
        ++lineFront_;
    }

    const uint64 firstLine = lineOrigin_ + lineFront_;
    while (visibleFront_ < visible_.Size() && visible_[visibleFront_] < firstLine) {
        visibleText_[visibleFront_] = String(allocator_);
        ++visibleFront_;
    }
}

void OutputLog::CompactFront(bool force) noexcept {
    // 자리가 있는 배열에서 앞을 빼는 것이라 실패하지 않는다.
    if (entryFront_ > 0 && (force || entryFront_ >= entries_.Size() - entryFront_)) {
        (void)entries_.TryRemoveAt(0, entryFront_);
        entryOrigin_ += entryFront_;
        entryFront_ = 0;
    }

    if (lineFront_ > 0 && (force || lineFront_ >= lines_.Size() - lineFront_)) {
        (void)lines_.TryRemoveAt(0, lineFront_);
        lineOrigin_ += lineFront_;
        lineFront_ = 0;
    }

    if (visibleFront_ > 0 && (force || visibleFront_ >= visible_.Size() - visibleFront_)) {
        (void)visible_.TryRemoveAt(0, visibleFront_);
        (void)visibleText_.TryRemoveAt(0, visibleFront_);
        visibleFront_ = 0;
    }
}

const RingLogEntry& OutputLog::EntryOf(const Line& line) const noexcept {
    return entries_[static_cast<usize>(line.entry - entryOrigin_)];
}

const OutputLog::Line& OutputLog::LineAt(uint64 number) const noexcept {
    return lines_[static_cast<usize>(number - lineOrigin_)];
}

uint64 OutputLog::VisibleLineKey(usize index) const noexcept {
    return LineAt(visible_[visibleFront_ + index]).key;
}

bool OutputLog::Passes(const Line& line) const noexcept {
    const RingLogEntry& entry = EntryOf(line);
    switch (levelFilters_[static_cast<usize>(VerbosityOf(entry.level))]) {
    case OutputLogLevelFilter::None:
        return false;
    case OutputLogLevelFilter::Filtered: {
        const Category* category = FindCategory(entry.category.View());
        if (category && !category->enabled) {
            return false;
        }

        break;
    }
    case OutputLogLevelFilter::All:
        break;
    }

    return true;
}

Result<void> OutputLog::LineText(const Line& line, String& out) const noexcept {
    const RingLogEntry& entry = EntryOf(line);
    out.Clear();
    StringBuilder<> builder(allocator_);
    if (line.first) {
        AppendTimestamp(builder, entry, timestamps_, sink_->CreatedNanoseconds());
        // UE FOutputDeviceHelper::AppendFormatLogLine(68–95행)과 같은 차례다.
        if (!entry.category.IsEmpty()) {
            builder.Append(entry.category.View()).Append(": ");
        }

        if (entry.level != LogLevel::Info) {
            builder.Append(LogLevelName(entry.level)).Append(": ");
        }
    }

    if (entry.lost) {
        if (auto built = builder.TryAppend(OutputLogLostMessage); !built) {
            return built;
        }

        return out.TryAssign(builder.View());
    }

    // 탭은 공백 넷이다(UE와 같다 — 고정폭 글꼴에서 줄이 맞는다). 탭 사이의 구간을 통째로 붙인다
    // (byte 하나씩 붙이면 여러 byte 글자가 잘못된 UTF-8로 거절된다).
    const StringView text = entry.message.View().SliceBytes(line.offset, line.length);
    usize start = 0;
    for (usize i = 0; i < text.ByteCount(); ++i) {
        if (text.Data()[i] != '\t') {
            continue;
        }

        builder.Append(text.SliceBytes(start, i - start)).Append(OutputLogTabSpaces);
        start = i + 1;
    }

    builder.Append(text.SliceBytes(start, text.ByteCount() - start));
    if (auto status = builder.Status(); !status) {
        return status;
    }

    return out.TryAssign(builder.View());
}

void OutputLog::AppendVisible(uint64 lineNumber, String& scratch, usize& failures,
                              ErrorCode& lastFailure) noexcept {
    const Line& line = LineAt(lineNumber);
    if (!Passes(line)) {
        return;
    }

    auto made = LineText(line, scratch);
    if (made && FindFolded(scratch.View(), searchText_.View()) == StringView::NotFound) {
        return;
    }

    String copy(allocator_);
    if (made) {
        made = copy.TryAssign(scratch.View());
    }

    if (made) {
        made = visible_.TryPushBack(lineNumber);
    }

    if (made) {
        made = visibleText_.TryPushBack(Move(copy));
        if (!made) {
            // 짝이 맞게 방금 넣은 자리를 되돌린다(자리가 있으니 실패하지 않는다).
            (void)visible_.TryPopBack();
        }
    }

    if (!made) {
        ++failures;
        lastFailure = made.Error();
    }
}

void OutputLog::Refilter(bool forceTail) noexcept {
    if (!initialized_) {
        return;
    }

    // 범위 선택 기준은 다시 채운 뒤에도 같은 줄로 둔다(줄 키는 순서 번호라 안정적이다).
    const Optional<uint64> anchor = list_->RangeAnchorKey();
    CompactFront(true);
    visible_.Clear();
    visibleText_.Clear();
    String text(allocator_);
    usize failures = 0;
    ErrorCode lastFailure = ErrorCode::None;
    for (usize i = 0; i < lines_.Size(); ++i) {
        AppendVisible(lineOrigin_ + i, text, failures, lastFailure);
    }

    // 실패는 모아 한 번만 남긴다(같은 sink로 돌아와 다시 실패하는 되먹임을 줄인다).
    if (failures > 0) {
        Log::Warning(LogConsoleUi, "{Count} output log lines could not be shown: {Error}", failures,
                     ErrorCodeName(lastFailure));
    }

    // 거르기를 바꿨거나 사용자가 위로 스크롤하지 않았으면 끝으로 간다(UE RequestForceScroll·
    // bIsUserScrolled).
    if (forceTail) {
        followTail_ = true;
    }

    RefreshRows(anchor);
}

void OutputLog::RefreshRows(Optional<uint64> anchor, bool keepRows) noexcept {
    if (keepRows) {
        list_->RefreshItems();
    } else {
        list_->Refresh();
    }

    // RefreshItems는 범위 기준을 키로 이어 간다 — 다시 채울 때만 되살린다.
    if (anchor && !keepRows) {
        if (auto kept = list_->SetRangeAnchorKey(*anchor); !kept) {
            // 그 줄이 거르기로 빠졌다 — 다음 Shift+누름은 새 기준에서 시작한다(UE와 같다).
            Log::Debug(LogConsoleUi, "The output log range anchor was filtered out: {Error}",
                       ErrorCodeName(kept.Error()));
        }
    }

    if (followTail_) {
        if (auto scrolled = list_->ScrollToEnd(); !scrolled) {
            Log::Warning(LogConsoleUi, "The output log could not follow its tail: {Error}",
                         ErrorCodeName(scrolled.Error()));
        } else {
            tailRequested_ = true;
        }
    }

    InvalidateLayout();
}

void OutputLog::SetLevelFilter(OutputLogVerbosity verbosity, OutputLogLevelFilter filter) noexcept {
    OutputLogLevelFilter& slot = levelFilters_[static_cast<usize>(verbosity)];
    if (slot != filter) {
        slot = filter;
        Refilter(true);
    }
}

OutputLogLevelFilter OutputLog::LevelFilter(OutputLogVerbosity verbosity) const noexcept {
    return levelFilters_[static_cast<usize>(verbosity)];
}

OutputLog::Category* OutputLog::FindCategory(StringView name) noexcept {
    for (Category& category : categories_) {
        if (category.name.View() == name) {
            return &category;
        }
    }

    return nullptr;
}

const OutputLog::Category* OutputLog::FindCategory(StringView name) const noexcept {
    for (const Category& category : categories_) {
        if (category.name.View() == name) {
            return &category;
        }
    }

    return nullptr;
}

void OutputLog::SetCategoryEnabled(StringView category, bool enabled) noexcept {
    Category* found = FindCategory(category);
    if (found && found->enabled != enabled) {
        found->enabled = enabled;
        Refilter(true);
    }
}

bool OutputLog::IsCategoryEnabled(StringView category) const noexcept {
    const Category* found = FindCategory(category);
    return found && found->enabled;
}

usize OutputLog::CategoryCount() const noexcept {
    return categories_.Size();
}

StringView OutputLog::CategoryName(usize index) const noexcept {
    return index < categories_.Size() ? categories_[index].name.View() : StringView{};
}

bool OutputLog::AreAllCategoriesShown() const noexcept {
    for (const Category& category : categories_) {
        if (!category.enabled) {
            return false;
        }
    }

    return true;
}

void OutputLog::ToggleShowAllCategories() noexcept {
    // UE CategoriesShowAll_Execute: 모두 켜져 있으면 모두 끄고, 아니면 모두 켠다.
    const bool enable = !AreAllCategoriesShown();
    for (Category& category : categories_) {
        category.enabled = enable;
    }

    Refilter(true);
}

void OutputLog::NotifyFiltersChanged() noexcept {
    onFiltersChanged_.ExecuteIfBound(*this);
}

Result<void> OutputLog::HideCategories(Span<const String> names) noexcept {
    bool changed = false;
    for (const String& name : names) {
        if (Category* seen = FindCategory(name.View())) {
            changed = changed || seen->enabled;
            seen->enabled = false;
            continue;
        }

        String copy(allocator_);
        auto kept = copy.TryAssign(name.View());
        if (kept) {
            kept = hiddenNames_.TryPushBack(Move(copy));
        }

        if (!kept) {
            return kept;
        }
    }

    if (changed) {
        Refilter(true);
    }

    return Result<void>::Success();
}

Result<void> OutputLog::HiddenCategories(Array<String>& out) const noexcept {
    const auto add = [&out](StringView name) noexcept {
        String copy(out.GetAllocator());
        auto added = copy.TryAssign(name);
        return added ? out.TryPushBack(Move(copy)) : Move(added);
    };
    for (const Category& category : categories_) {
        if (!category.enabled) {
            if (auto added = add(category.name.View()); !added) {
                return added;
            }
        }
    }

    for (const String& name : hiddenNames_) {
        if (FindCategory(name.View()) == nullptr) {
            if (auto added = add(name.View()); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void OutputLog::SetTimestamps(OutputLogTimestamps timestamps) noexcept {
    if (timestamps_ != timestamps) {
        timestamps_ = timestamps;
        if (initialized_) {
            Refilter(true);
        }
    }
}

OutputLogTimestamps OutputLog::Timestamps() const noexcept {
    return timestamps_;
}

Result<void> OutputLog::SetSearchText(StringView text) noexcept {
    if (searchText_.View() == text) {
        return Result<void>::Success();
    }

    if (auto assigned = searchText_.TryAssign(text); !assigned) {
        return assigned;
    }

    Refilter(true);
    return Result<void>::Success();
}

Result<void> OutputLog::CopyFiltersFrom(const OutputLog& source) noexcept {
    if (&source == this) {
        return Result<void>::Success();
    }

    for (const Category& category : source.categories_) {
        if (FindCategory(category.name.View()) == nullptr) {
            if (auto added = AddCategory(category.name.View()); !added) {
                return added;
            }
        }

        FindCategory(category.name.View())->enabled = category.enabled;
    }

    for (usize verbosity = 0; verbosity < OutputLogVerbosityCount; ++verbosity) {
        levelFilters_[verbosity] = source.levelFilters_[verbosity];
    }

    Result<void> copied = searchText_.TryAssign(source.searchText_.View());
    if (copied && search_) {
        copied = search_->SetText(searchText_.View());
    }

    Refilter(true);
    return copied;
}

void OutputLog::ClearLog() noexcept {
    // 이 보기만 비운다(UE OnClearLog — 그 위젯의 줄만). 지금까지 받은 마지막 순서 번호가
    // 기준선이다.
    for (const RingLogEntry& entry : entries_) {
        clearedThrough_ = entry.sequence > clearedThrough_ ? entry.sequence : clearedThrough_;
    }

    if (auto rebuilt = RebuildLines(); !rebuilt) {
        Log::Warning(LogConsoleUi, "The output log could not be cleared: {Error}",
                     ErrorCodeName(rebuilt.Error()));
        ResetLines();
        return;
    }

    Refilter(true);
}

void OutputLog::SelectAllLines() noexcept {
    if (auto selected = list_->SelectAll(); !selected) {
        Log::Warning(LogConsoleUi, "The output log lines could not be selected: {Error}",
                     ErrorCodeName(selected.Error()));
    }
}

Result<void> OutputLog::SelectedText(String& out) const noexcept {
    out.Clear();
    StringBuilder<> builder(allocator_);
    bool any = false;
    for (usize i = 0; i < VisibleLineCount(); ++i) {
        if (!list_->IsSelected(VisibleLineKey(i))) {
            continue;
        }

        if (any) {
            if (auto added = builder.TryAppend("\n"); !added) {
                return added;
            }
        }

        if (auto added = builder.TryAppend(VisibleLineText(i)); !added) {
            return added;
        }

        any = true;
    }

    return out.TryAssign(builder.View());
}

void OutputLog::CopySelection() noexcept {
    String text(allocator_);
    if (auto made = SelectedText(text); !made) {
        Log::Warning(LogConsoleUi, "The output log selection could not be copied: {Error}",
                     ErrorCodeName(made.Error()));
        return;
    }

    if (text.IsEmpty()) {
        return;
    }

    if (!platform_.writeClipboardText) {
        Log::Warning(LogConsoleUi, "The output log has no clipboard to copy to");
        return;
    }

    if (auto written = platform_.writeClipboardText(text.View()); !written) {
        Log::Warning(LogConsoleUi, "The output log could not write the clipboard: {Error}",
                     ErrorCodeName(written.Error()));
    }
}

usize OutputLog::VisibleLineCount() const noexcept {
    return visible_.Size() - visibleFront_;
}

StringView OutputLog::VisibleLineText(usize index) const noexcept {
    return index < VisibleLineCount() ? visibleText_[visibleFront_ + index].View() : StringView{};
}

LogLevel OutputLog::VisibleLineLevel(usize index) const noexcept {
    return index < VisibleLineCount() ? EntryOf(LineAt(visible_[visibleFront_ + index])).level
                                      : LogLevel::Info;
}

bool OutputLog::IsFollowingTail() const noexcept {
    return followTail_;
}

float OutputLog::RowHeight() const noexcept {
    return rowHeight_;
}

ListView* OutputLog::List() const noexcept {
    return list_.Get();
}

SearchBox* OutputLog::Search() const noexcept {
    return search_.Get();
}

MenuAnchor* OutputLog::FiltersButton() const noexcept {
    return filters_.Get();
}

MenuAnchor* OutputLog::SettingsButton() const noexcept {
    return settings_.Get();
}

MenuAnchor* OutputLog::RowMenu() const noexcept {
    return rowMenu_.Get();
}

SuggestionTextBox* OutputLog::Input() const noexcept {
    return input_.Get();
}

const OutputLogStyle& OutputLog::GetStyle() const noexcept {
    return style_;
}

void OutputLog::ApplyOutputStyle(const OutputLogStyle& style) noexcept {
    if (style_ == style) {
        return;
    }

    // 스타일은 통째로 바뀐다 — 여백·글꼴 중 하나라도 실패하면 옛 스타일로 돌린다(다음 revision에
    // 다시 시도). 여백을 먼저 넣고, 글꼴 행 높이가 실패하면 옛 여백을 다시 넣는다.
    if (initialized_) {
        if (auto spaced = ApplySpacing(style); !spaced) {
            Log::Warning(LogConsoleUi, "The output log style spacing could not be applied: {Error}",
                         ErrorCodeName(spaced.Error()));
            if (auto restored = ApplySpacing(style_); !restored) {
                Log::Warning(LogConsoleUi, "The output log spacing could not be restored: {Error}",
                             ErrorCodeName(restored.Error()));
            }

            return;
        }
    }

    const Optional<uint64> anchor = list_ ? list_->RangeAnchorKey() : Optional<uint64>{};
    const OutputLogStyle previous = style_;
    style_ = style;
    if (initialized_ && !(previous.text.font == style.text.font)) {
        if (auto measured = UpdateRowHeight(); !measured) {
            Log::Warning(LogConsoleUi, "The output log style could not be applied: {Error}",
                         ErrorCodeName(measured.Error()));
            style_ = previous;
            if (auto restored = ApplySpacing(previous); !restored) {
                Log::Warning(LogConsoleUi, "The output log spacing could not be restored: {Error}",
                             ErrorCodeName(restored.Error()));
            }

            return;
        }

        // 입력 글자도 줄 글자와 같은 글꼴이다. 못 바꾸면 앞 글꼴이 남는다.
        if (input_) {
            if (auto set = input_->Box()->Editor().SetFont(style.text.font); !set) {
                Log::Warning(LogConsoleUi, "The console input font could not be changed: {Error}",
                             ErrorCodeName(set.Error()));
            }
        }
    }

    if (list_) {
        RefreshRows(anchor);
    }

    InvalidateLayout();
}

Result<void> OutputLog::ApplySpacing(const OutputLogStyle& style) noexcept {
    if (!stack_ || !body_ || !bar_ || !filters_ || !filterLabel_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 바깥 여백은 측정·배치가 바로 쓴다 — 칸 간격과 같은 규칙으로 거른다.
    if (!math::IsFinite(style.outerPadding) || style.outerPadding < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto setLabelGap = [&style](Element& label) noexcept {
        return StaticElementCast<StackPanel>(label.Parent())
            ->SetSlotBefore(label, style.filterLabelGap);
    };
    auto applied = stack_->SetSlotBefore(*bar_, style.barGap);
    if (applied) {
        applied = stack_->SetSlotBefore(*body_, style.barGap);
    }

    if (applied) {
        applied = body_->SetPadding(style.listPadding);
    }

    if (applied) {
        applied = StaticElementCast<StackPanel>(*bar_).SetSlotBefore(*filters_, style.barGap);
    }

    if (applied && barEnd_) {
        applied = StaticElementCast<StackPanel>(*bar_).SetSlotBefore(*barEnd_, style.barGap);
    }

    if (applied) {
        applied = setLabelGap(*filterLabel_);
    }

    if (applied && settingsLabel_) {
        applied = setLabelGap(*settingsLabel_);
    }

    if (applied && inputRow_) {
        applied = StaticElementCast<StackPanel>(*inputRow_).SetSlotBefore(*input_, style.barGap);
    }

    return applied;
}

void OutputLog::SetStyle(const OutputLogStyle& style) noexcept {
    styleExplicit_ = true;
    ApplyOutputStyle(style);
}

void OutputLog::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (styleExplicit_) {
        return;
    }

    // 활성 집합에 키가 없으면 내장 기본값이다(20.11절).
    const OutputLogStyle* style = host.FindStyle<OutputLogStyle>("OutputLog");
    ApplyOutputStyle(style ? *style : DefaultOutputLogStyle());
}

Result<SharedPtr<Element>> OutputLog::MakeFiltersMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *filters_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    OutputLog* self = this;
    MenuBuilder menu(context.Value(), filters_.Get());
    // Verbosity: 묶음마다 None·Filtered·All 세그먼트 줄이다(UE SOutputLog.cpp 1944–2040행).
    menu.BeginSection(OutputLogVerbosityHeading);
    for (usize v = 0; v < OutputLogVerbosityCount; ++v) {
        const auto verbosity = static_cast<OutputLogVerbosity>(v);
        auto segments = SharedPtr<SegmentedControl>::TryMake(allocator_, allocator_, shaper_);
        if (!segments) {
            return Result<SharedPtr<Element>>::Failure(segments.Error());
        }

        const FilterToolTips& toolTips = VerbosityToolTips[v];
        // Initialize가 복제한다.
        const SegmentOption filterOptions[] = {
            {.value = static_cast<uint64>(OutputLogLevelFilter::None),
             .text = FilterNoneLabel,
             .toolTip = toolTips.none},
            {.value = static_cast<uint64>(OutputLogLevelFilter::Filtered),
             .text = FilterFilteredLabel,
             .toolTip = toolTips.filtered},
            {.value = static_cast<uint64>(OutputLogLevelFilter::All),
             .text = FilterAllLabel,
             .toolTip = toolTips.all}};
        const uint64 current = static_cast<uint64>(LevelFilter(verbosity));
        if (auto ready = segments.Value()->Initialize(
                {.options = filterOptions, .initial = Span<const uint64>(&current, 1)});
            !ready) {
            return Result<SharedPtr<Element>>::Failure(ready.Error());
        }

        segments.Value()->SetOnValueChanged(
            SegmentedControl::ValueHandler::CreateLambda([self, verbosity](uint64 value) noexcept {
                self->SetLevelFilter(verbosity, static_cast<OutputLogLevelFilter>(value));
                self->NotifyFiltersChanged();
            }));
        menu.AddWidget(VerbosityLabels[v], segments.Value());
    }

    // Categories: "Category Filters" 하위 메뉴 — Show All 토글과 이름순 분류 체크(2051–2150행).
    menu.BeginSection(OutputLogCategoriesHeading);
    menu.AddSubMenu(
        OutputLogCategoryFiltersLabel, MenuFill::CreateLambda([self](MenuBuilder& sub) noexcept {
            sub.AddEntry(OutputLogShowAllLabel,
                         {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                              self->ToggleShowAllCategories();
                              self->NotifyFiltersChanged();
                          }),
                          .isChecked = Delegate<bool()>::CreateLambda(
                              [self]() noexcept { return self->AreAllCategoriesShown(); }),
                          .check = MenuCheckKind::Check,
                          .toolTip = OutputLogShowAllToolTip});
            sub.AddSeparator();
            for (usize c = 0; c < self->categories_.Size(); ++c) {
                // 분류는 지우지 않고 이름순 자리에만 더해진다 — 메뉴가 열린 동안 번호가 밀릴 수
                // 있어 이름으로 다시 찾는다.
                const StringView name = self->categories_[c].name.View();
                String captured(self->allocator_);
                if (!captured.TryAssign(name)) {
                    Log::Warning(LogConsoleUi, "An output log category entry could not be built");
                    break;
                }

                auto shared = SharedPtr<String>::TryMake(self->allocator_, Move(captured));
                if (!shared) {
                    Log::Warning(LogConsoleUi, "An output log category entry could not be built");
                    break;
                }

                const SharedPtr<String> key = shared.Value();
                // 분류 이름은 식별자다(UE도 FName 그대로) — 실행 중 값으로 묶는다.
                sub.AddEntry(Text::FromValue(name),
                             {.execute = Delegate<void()>::CreateLambda([self, key]() noexcept {
                                  self->SetCategoryEnabled(key->View(),
                                                           !self->IsCategoryEnabled(key->View()));
                                  self->NotifyFiltersChanged();
                              }),
                              .isChecked = Delegate<bool()>::CreateLambda([self, key]() noexcept {
                                  return self->IsCategoryEnabled(key->View());
                              }),
                              .check = MenuCheckKind::Check,
                              .toolTip = OutputLogCategoryToolTip.Format(
                                  {{"Category", Text::FromValue(name)}})});
            }

            return Result<void>::Success();
        }),
        {.toolTip = OutputLogCategoryFiltersToolTip});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                 : Result<SharedPtr<Element>>::Failure(panel.Error());
}

Result<SharedPtr<Element>> OutputLog::MakeSettingsMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *settings_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    MenuBuilder menu(context.Value(), settings_.Get());
    if (auto filled = fillSettingsMenu_.Execute(menu, *this); !filled) {
        return Result<SharedPtr<Element>>::Failure(filled.Error());
    }

    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                 : Result<SharedPtr<Element>>::Failure(panel.Error());
}

bool OutputLog::HasSelection() const noexcept {
    return list_ && !list_->SelectedKeys().IsEmpty();
}

Result<SharedPtr<Element>> OutputLog::MakeRowMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *rowMenu_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    OutputLog* self = this;
    MenuBuilder menu(context.Value(), rowMenu_.Get());
    menu.BeginSection();
    menu.AddEntry(
        OutputLogCopyLabel,
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->CopySelection(); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->HasSelection(); })});
    menu.AddEntry(OutputLogSelectAllLabel, {.execute = Delegate<void()>::CreateLambda(
                                                [self]() noexcept { self->SelectAllLines(); })});
    menu.BeginSection();
    menu.AddEntry(OutputLogClearLabel, {.execute = Delegate<void()>::CreateLambda(
                                            [self]() noexcept { self->ClearLog(); }),
                                        .toolTip = OutputLogClearToolTip});
    if (fillRowMenu_.IsBound()) {
        if (auto filled = fillRowMenu_.Execute(menu, *this); !filled) {
            Log::Warning(LogConsoleUi, "The output log menu could not be extended: {Error}",
                         ErrorCodeName(filled.Error()));
        }
    }

    AddCategoryEntries(menu);
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                 : Result<SharedPtr<Element>>::Failure(panel.Error());
}

void OutputLog::AddCategoryEntries(MenuBuilder& menu) noexcept {
    const StringView category = menuCategory_.View();
    if (category.IsEmpty()) {
        return;
    }

    OutputLog* self = this;
    const bool on = highlighted_.View() == category;
    menu.BeginSection(
        Text::Format(OutputLogCategoryHeading, {{"Category", Text::FromValue(category)}}));
    menu.AddEntry(
        on ? Text(OutputLogStopHighlightLabel)
           : Text::Format(OutputLogHighlightLabel, {{"Category", Text::FromValue(category)}}),
        {.execute = Delegate<void()>::CreateLambda([self, on]() noexcept {
             if (auto set = self->HighlightCategory(on ? StringView() : self->menuCategory_.View());
                 !set) {
                 Log::Warning(LogConsoleUi,
                              "The output log category could not be highlighted: {Error}",
                              ErrorCodeName(set.Error()));
             }
         }),
         .toolTip = on ? OutputLogStopHighlightToolTip : OutputLogHighlightToolTip});
}

Result<void> OutputLog::PickMenuCategory(Vec2 position) noexcept {
    menuCategory_.Clear();
    for (usize row = 0; row < list_->RowCount(); ++row) {
        const Element* element = list_->ChildAt(row);
        if (element != nullptr && element->GetGeometry().Contains(position)) {
            const usize index = list_->ItemAtRow(row).listIndex;
            return index < VisibleLineCount() ? menuCategory_.TryAssign(VisibleLineCategory(index))
                                              : Result<void>::Success();
        }
    }

    return Result<void>::Success();
}

StringView OutputLog::VisibleLineCategory(usize index) const noexcept {
    const Line& line = LineAt(visible_[visibleFront_ + index]);
    return line.first ? EntryOf(line).category.View() : StringView();
}

Result<void> OutputLog::HighlightCategory(StringView category) noexcept {
    if (highlighted_.View() == category) {
        return Result<void>::Success();
    }

    if (auto set = highlighted_.TryAssign(category); !set) {
        return set;
    }

    if (initialized_) {
        RefreshRows(list_->RangeAnchorKey());
    }

    return Result<void>::Success();
}

StringView OutputLog::HighlightedCategory() const noexcept {
    return highlighted_.View();
}

KeyReply OutputLog::OnKeyEvent(const KeyEvent& key) noexcept {
    const input::InputEvent& event = key.input;
    const bool command = (key.chord.control || key.chord.super) && !key.chord.alt;
    if (event.type == input::InputEventType::KeyDown && command && event.key == input::Key::C) {
        CopySelection();
        return KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

PointerReply OutputLog::OnPointerEvent(const PointerEvent& event) noexcept {
    // 목록 위 오른쪽 누름을 놓으면 행 메뉴다(UE 출력 상자 문맥 메뉴 — ListView는 왼쪽 누름만
    // 받는다).
    if (event.type == PointerEventType::Up && event.button == input::MouseButton::Right && list_ &&
        list_->GetGeometry().Contains(event.position)) {
        AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            if (auto picked = PickMenuCategory(event.position); !picked) {
                Log::Warning(LogConsoleUi,
                             "The output log menu could not read the category of its line: {Error}",
                             ErrorCodeName(picked.Error()));
            }

            if (auto opened = rowMenu_->OpenAt(inverse.Apply(event.position), event.userId,
                                               FocusCause::Pointer);
                !opened) {
                Log::Warning(LogConsoleUi, "The output log menu could not open: {Error}",
                             ErrorCodeName(opened.Error()));
            }

            return {.handled = true};
        }
    }

    return Element::OnPointerEvent(event);
}

void OutputLog::OnUiHostServicesChanged() noexcept {
    timer_.Reset();
    Element::OnUiHostServicesChanged();
    Application* app = Application::Find(*this);
    SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!app || self.Get() != this) {
        return;
    }

    auto timer = app->StartTimer(self, OutputLogRefreshSeconds,
                                 Delegate<void()>::CreateLambda([this]() noexcept { Refresh(); }));
    if (!timer) {
        Log::Warning(LogConsoleUi, "The output log refresh timer could not start: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    timer_ = Move(timer.Value());
}

void OutputLog::UpdateFollowTail() noexcept {
    // 스크롤 막대는 목록 막대다(38장 — 끌기·손잡이는 목록이 맞춘다). 따라가기는 사용자 스크롤로만
    // 바뀐다(UE bIsUserScrolled — 창 크기만 바뀌면 그대로다). 우리가 끝으로 보낸 이동은 사용자
    // 스크롤이 아니다.
    const double current = list_->ScrollOffset();
    if (tailRequested_) {
        tailRequested_ = false;
    } else if (current != lastOffset_) {
        followTail_ = current >= list_->MaxScrollOffset() - OutputLogTailTolerance;
    }

    lastOffset_ = current;
}

Vec2 OutputLog::ComputeDesiredSize(float) const noexcept {
    if (!stack_) {
        return {};
    }

    const Vec2 inner = stack_->GetDesiredSize();
    return {inner.x + style_.outerPadding * 2, inner.y + style_.outerPadding * 2};
}

Result<void> OutputLog::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    const float outer = style_.outerPadding;
    const Vec2 inner{math::Max(0.0f, geometry.size.x - outer * 2),
                     math::Max(0.0f, geometry.size.y - outer * 2)};
    auto arranged =
        stack_->ArrangeIfNeeded(geometry.MakeChild(inner, {1, 0, 0, 1, outer, outer}, {}, {}));
    if (arranged) {
        arranged = rowMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {}, {}, {}));
    }

    if (arranged) {
        UpdateFollowTail();
    }

    return arranged;
}

Result<void> OutputLog::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 목록 바탕이다(UE "Log.TextBox" — 둥근 상자에 Recessed).
    if (!body_) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(body_->GetGeometry(),
                            style_.background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::ui
