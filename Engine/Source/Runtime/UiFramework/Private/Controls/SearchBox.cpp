#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/ActivityIndicator.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogSearchBox{"UiFramework.SearchBox"};
constexpr TextLiteral SearchBoxBusyToolTip = Loc("UiFramework.SearchBox.Searching", "Searching...");
// 왼쪽 칸 여백이다: 결과 글자 여백(UE 왼쪽 정렬 SearchResultPadding (5, 0, 2, 0) — SSearchBox.cpp
// 62행), 위·아래 단추 내용 좌우 여백(UE ContentPadding (5, 0) — 85·109행), 단추 칸·아이콘 칸 둘레
// 여백(UE ImagePadding (4, 0, 0, 0) — 80·103·138행). 앞 둘은 테마 키, 뒤는 SearchBoxStyle 칸이다
// (Docs/Design/UiToolkit 42장).
struct SearchLeftPadding {
    Vec4 image{};
    Vec4 resultText{};
    float resultButton = 0.0f;
};

// 상자 왼쪽 칸 배치다(UE "SearchBox" — 찾는 중 표시 → 결과 글자 → 위 → 아래 → 돋보기·X → 글자
// 칸, 26.6절). x는 상자 왼쪽 끝 기준이고, textStart는 글자 칸 앞까지의 폭이다(상자 글자 여백은 그
// 뒤에 더한다).
struct SearchLeftCells {
    float resultLabel = 0.0f;
    float previous = 0.0f;
    float next = 0.0f;
    float icon = 0.0f;
    float textStart = 0.0f;
};

SearchLeftCells ComputeSearchLeftCells(float busyWidth, bool hasResult, float resultLabelWidth,
                                       const SearchLeftPadding& padding) noexcept {
    SearchLeftCells cells;
    float x = busyWidth;
    if (hasResult) {
        const float buttonCell = padding.resultButton * 2 + SearchBoxIconSize;
        cells.resultLabel = x + padding.resultText.x;
        x = cells.resultLabel + resultLabelWidth + padding.resultText.z;
        cells.previous = x + padding.image.x + padding.resultButton;
        x += padding.image.x + buttonCell + padding.image.z;
        cells.next = x + padding.image.x + padding.resultButton;
        x += padding.image.x + buttonCell + padding.image.z;
    }

    cells.icon = x + padding.image.x;
    cells.textStart = cells.icon + SearchBoxIconSize + padding.image.z;
    return cells;
}

Brush SearchIconBrush(VectorImageKey icon) noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    brush.vectorImage = icon;
    brush.imageSize = {SearchBoxIconSize, SearchBoxIconSize};
    return brush;
}

// 지우기 단추 모양이다(UE "ThinHoverOnlyButton" — 단순 버튼에서 올림·눌림 바탕과 여백을 뺀 것,
// StarshipCoreStyle.cpp 1540–1553행). 색만 바뀐다.
ButtonStyle ClearButtonStyle() noexcept {
    ButtonStyle style = SimpleButtonStyle();
    style.hovered = {};
    style.pressed = {};
    style.normalPadding = {};
    style.pressedPadding = {};
    return style;
}

} // namespace

SearchBox::SearchBox(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      style_(DefaultSearchBoxStyle()), pending_(allocator) {
}

SearchBox::~SearchBox() noexcept = default;

Result<SharedPtr<Button>> SearchBox::MakeIconButton(VectorImageKey icon, const ButtonStyle& style,
                                                    bool focusable) noexcept {
    auto image = SharedPtr<Image>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!image || !button) {
        return Result<SharedPtr<Button>>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = image.Value()->SetBrush(SearchIconBrush(icon));
    if (ready) {
        ready = image.Value()->SetColor(ColorRef{ColorSource::Foreground});
    }

    if (ready) {
        ready = button.Value()->Construct({.content = image.Value(),
                                           .style = style,
                                           .horizontalAlignment = StackAlignment::Center,
                                           .verticalAlignment = StackAlignment::Center,
                                           .focusable = focusable});
    }

    if (ready) {
        ready = TryAddChild(button.Value());
    }

    if (!ready) {
        return Result<SharedPtr<Button>>::Failure(ready.Error());
    }

    return button;
}

Result<void> SearchBox::Initialize(Args&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 글꼴 크기 0은 NormalFontSize다(다른 입력 부품과 같다 — SuggestionTextBox·NoticeBox).
    const float fontSize = args.fontSize == 0 ? NormalFontSize : args.fontSize;
    if (!shaper_ || !math::IsFinite(fontSize) || fontSize <= 0 ||
        !math::IsFinite(args.delaySeconds) || args.delaySeconds < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = fontSize;
    delayChanges_ = args.delayChanges;
    delaySeconds_ = args.delaySeconds;
    changed_ = Move(args.onTextChanged);
    committed_ = Move(args.onTextCommitted);
    search_ = Move(args.onSearch);
    auto box =
        SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_, false);
    auto glass = SharedPtr<Image>::TryMake(allocator_, allocator_);
    auto result = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    if (!box || !glass || !result) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = box.Value()->Initialize(args.text, fontSize_);
    if (ready) {
        ready = box.Value()->Editor().SetHintText(args.hint);
    }

    if (ready) {
        ready = TryAddChild(box.Value());
    }

    if (ready) {
        ready = glass.Value()->SetBrush(SearchIconBrush(icons::Search));
    }

    if (ready) {
        ready = glass.Value()->SetColor(ColorRef{ColorSource::Foreground});
    }

    if (ready) {
        ready = TryAddChild(glass.Value());
    }

    if (ready) {
        ready = TryAddChild(result.Value());
    }

    if (!ready) {
        return ready;
    }

    box_ = box.Value();
    glass_ = glass.Value();
    resultLabel_ = result.Value();
    glass_->SetVisibility(Visibility::HitTestInvisible);
    resultLabel_->SetVisibility(Visibility::Collapsed);
    resultLabel_->SetColor(ColorRef{ColorSource::SubduedForeground});
    if (auto busy = MakeBusyIndicator(); !busy) {
        return busy;
    }

    // 지우기 단추는 초점을 받는다 — 누르면 상자의 글자가 먼저 확정되고, 비운 뒤 초점을 돌려준다(UE
    // SSearchBox). 결과 이동 단추는 바탕이 없고 초점을 받지 않는다(UE "NoBorder").
    auto clear = MakeIconButton(icons::CloseSmall, ClearButtonStyle(), true);
    auto previous = clear ? MakeIconButton(icons::ChevronUp, ButtonStyle{}, false)
                          : Result<SharedPtr<Button>>::Failure(clear.Error());
    auto next = previous ? MakeIconButton(icons::ChevronDown, ButtonStyle{}, false)
                         : Result<SharedPtr<Button>>::Failure(previous.Error());
    if (!next) {
        return Result<void>::Failure(next.Error());
    }

    clear_ = clear.Value();
    previous_ = previous.Value();
    next_ = next.Value();
    clear_->SetOnClicked(
        Delegate<void()>::CreateLambda([this]() noexcept { Clear(clear_->ActivatingUser()); }));
    previous_->SetOnClicked(
        Delegate<void()>::CreateLambda([this]() noexcept { search_.ExecuteIfBound(false); }));
    next_->SetOnClicked(
        Delegate<void()>::CreateLambda([this]() noexcept { search_.ExecuteIfBound(true); }));
    previous_->SetVisibility(Visibility::Collapsed);
    next_->SetVisibility(Visibility::Collapsed);
    EditableText& editor = box_->Editor();
    // 검색 칸은 Esc가 들어온 글자로 되돌린다(UE SSearchBox RevertTextOnEscape).
    editor.SetRevertTextOnEscape(true);
    editor.SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [this](StringView text) noexcept { HandleChanged(text); }));
    editor.SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
        [this](StringView text, TextCommitReason reason) noexcept {
            HandleCommitted(text, reason);
        }));
    initialized_ = true;
    RefreshBoxStyle();
    RefreshIcons();
    return Result<void>::Success();
}

Result<void> SearchBox::MakeBusyIndicator() noexcept {
    auto busy = SharedPtr<ActivityIndicator>::TryMake(allocator_, allocator_, true);
    if (!busy) {
        return Result<void>::Failure(busy.Error());
    }

    auto ready = busy.Value()->SetRadius(SearchBoxBusyRadius);
    if (ready) {
        ready = busy.Value()->SetColor(ColorRef{ColorSource::Foreground});
    }

    if (ready) {
        ready = SetTextToolTip(*busy.Value(), allocator_, shaper_, SearchBoxBusyToolTip);
    }

    if (ready) {
        ready = TryAddChild(busy.Value());
    }

    if (ready) {
        busy_ = Move(busy.Value());
        busy_->SetAnimating(false);
        busy_->SetVisibility(Visibility::Collapsed);
    }

    return ready;
}

void SearchBox::SetSearching(bool searching) noexcept {
    if (!busy_ || searching == IsSearching()) {
        return;
    }

    busy_->SetVisibility(searching ? Visibility::Visible : Visibility::Collapsed);
    busy_->SetAnimating(searching);
    RefreshBoxStyle();
}

bool SearchBox::IsSearching() const noexcept {
    return busy_ && busy_->GetVisibility() == Visibility::Visible;
}

float SearchBox::BusyWidth() const noexcept {
    return IsSearching() ? 2 * SearchBoxBusyRadius + SearchBoxBusyTrailingSpace : 0.0f;
}

SharedPtr<Element> SearchBox::FocusDelegate() const noexcept {
    return box_;
}

EditableTextBox* SearchBox::Box() const noexcept {
    return box_.Get();
}

StringView SearchBox::GetText() const noexcept {
    return box_ ? box_->Editor().GetText() : StringView{};
}

Result<void> SearchBox::SetText(StringView text) noexcept {
    if (!box_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const bool changed = text != GetText();
    auto set = box_->Editor().SetText(text);
    // 바꾼 글 뒤에 앞서 친 글을 알리면 상자와 받는 쪽이 어긋난다.
    if (set && changed) {
        hasPending_ = false;
        timer_.Reset();
    }

    RefreshIcons();
    return set;
}

void SearchBox::Clear(uint32 user) noexcept {
    if (!box_) {
        return;
    }

    // UE OnClearSearch: 비우고 바로 바뀜을 알린 뒤 초점을 상자로 돌린다(확정은 아니다).
    hasPending_ = false;
    timer_.Reset();
    if (auto cleared = box_->Editor().SetText({}); !cleared) {
        Log::Warning(LogSearchBox, "The search text could not be cleared: {Error}",
                     ErrorCodeName(cleared.Error()));
        return;
    }

    RefreshIcons();
    changed_.ExecuteIfBound({});
    Application* app = Application::Find(*this);
    if (!app) {
        Log::Warning(LogSearchBox, "The cleared search box is not attached; focus stays");
        return;
    }

    if (auto focused = app->SetFocus(user, box_->Editor(), FocusCause::Direct); !focused) {
        Log::Warning(LogSearchBox, "The search box could not take focus for user {User}: {Error}",
                     user, ErrorCodeName(focused.Error()));
    }
}

void SearchBox::ResetCallbacks() noexcept {
    changed_ = {};
    committed_ = {};
    search_ = {};
}

void SearchBox::SetSearchResult(Optional<SearchResultInfo> result) noexcept {
    result_ = result;
    if (result && resultLabel_ && shaper_) {
        StringBuilder<> text(allocator_);
        // UE "{0} / {1}" 형식이다.
        auto formatted =
            text.TryAppendFormat("{} / {}", result.Value().current, result.Value().total);
        // 값이지만 묶는다 — 결과 레이블은 트리 안이라 글꼴 언어가 바뀌면 스스로 다시
        // 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4).
        auto applied = formatted ? BindPlainLabel(*resultLabel_, shaper_,
                                                  Text::FromValue(text.View()), fontSize_)
                                 : Result<void>::Failure(formatted.Error());
        if (!applied) {
            Log::Warning(LogSearchBox, "The search result text could not be shown: {Error}",
                         ErrorCodeName(applied.Error()));
        }
    }

    const Visibility shown = result ? Visibility::Visible : Visibility::Collapsed;
    if (resultLabel_) {
        resultLabel_->SetVisibility(result ? Visibility::HitTestInvisible : Visibility::Collapsed);
        previous_->SetVisibility(shown);
        next_->SetVisibility(shown);
    }

    RefreshBoxStyle();
}

bool SearchBox::HasPendingChange() const noexcept {
    return hasPending_;
}

Button* SearchBox::ClearButton() const noexcept {
    return clear_.Get();
}

Button* SearchBox::ResultButton(bool next) const noexcept {
    return next ? next_.Get() : previous_.Get();
}

void SearchBox::HandleChanged(StringView text) noexcept {
    RefreshIcons();
    // 초점이 있는 동안은 늦춘다(UE HandleTextChanged — 초점 없는 바뀜은 바로).
    if (!delayChanges_ || !box_->Editor().IsFocused() || delaySeconds_ <= 0) {
        changed_.ExecuteIfBound(text);
        return;
    }

    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!pending_.TryAssign(text) || !app || !self) {
        // 늦출 수 없으면 바로 알린다(바뀜을 잃지 않는다).
        Log::Warning(LogSearchBox, "A search text change could not be delayed; notifying now");
        hasPending_ = false;
        changed_.ExecuteIfBound(text);
        return;
    }

    hasPending_ = true;
    auto timer = app->StartTimer(
        self, delaySeconds_, Delegate<void()>::CreateLambda([this]() noexcept { FlushPending(); }));
    if (!timer) {
        Log::Warning(LogSearchBox,
                     "The search delay timer could not start ({Error}); notifying now",
                     ErrorCodeName(timer.Error()));
        FlushPending();
        return;
    }

    timer_ = Move(timer.Value());
}

void SearchBox::FlushPending() noexcept {
    if (!hasPending_) {
        return;
    }

    hasPending_ = false;
    timer_.Reset();
    changed_.ExecuteIfBound(pending_.View());
}

void SearchBox::HandleCommitted(StringView text, TextCommitReason reason) noexcept {
    // 대기 중인 바뀜을 먼저 알린다(UE HandleTextCommitted).
    FlushPending();
    committed_.ExecuteIfBound(text, reason);
}

void SearchBox::RefreshIcons() noexcept {
    if (!glass_ || !clear_) {
        return;
    }

    // 비었으면 돋보기, 글자가 있으면 지우기 X다(UE GetSearchGlassVisibility·GetXVisibility).
    const bool empty = GetText().IsEmpty();
    glass_->SetVisibility(empty ? Visibility::HitTestInvisible : Visibility::Collapsed);
    clear_->SetVisibility(empty ? Visibility::Collapsed : Visibility::Visible);
    InvalidateLayout();
}

void SearchBox::ApplyStyles(const UiHostServices& host) noexcept {
    const SearchBoxStyle* style = host.FindStyle<SearchBoxStyle>(SearchBoxStyleName);
    const SearchBoxStyle& themed = style ? *style : DefaultSearchBoxStyle();
    const SearchBoxStyle& next = styleExplicit_ ? style_ : themed;
    const Vec4 resultText = host.Metric(SearchBoxResultTextPaddingMetric);
    const float resultButton = host.Metric(SearchBoxResultButtonPaddingMetric);
    if (!(next == style_) || resultText != resultTextPadding_ ||
        resultButton != resultButtonPadding_) {
        style_ = next;
        resultTextPadding_ = resultText;
        resultButtonPadding_ = resultButton;
        RefreshBoxStyle();
    }
}

Result<void> SearchBox::SetStyle(const SearchBoxStyle& style) noexcept {
    if (!box_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!math::IsFinite(style.imagePadding.x) || style.imagePadding.x < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SearchBoxStyle before = style_;
    style_ = style;
    if (auto applied = ApplyBoxStyle(); !applied) {
        style_ = before;
        return applied;
    }

    styleExplicit_ = true;
    return Result<void>::Success();
}

const SearchBoxStyle& SearchBox::GetStyle() const noexcept {
    return style_;
}

void SearchBox::RefreshBoxStyle() noexcept {
    if (!box_) {
        return;
    }

    if (auto applied = ApplyBoxStyle(); !applied) {
        Log::Warning(LogSearchBox, "The search box style could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> SearchBox::ApplyBoxStyle() noexcept {
    // 왼쪽 칸(결과 표시가 보이면 결과 글자·위·아래 단추, 그 뒤 여백 4 + 아이콘 14)만큼 글자 여백을
    // 넓힌다. 칸은 상자 왼쪽 끝부터이므로 글자는 아이콘 뒤에 상자 글자 여백만큼 떨어진다(UE
    // SSearchBox — 26.6절).
    // 결과 글자는 방금 셰이핑해 배치 전이라 캐시된 원하는 크기가 낡았다 — 직접 잰다(낡은 0이면 글자
    // 칸이 결과 칸 밑으로 들어갔다).
    const bool hasResult = result_ && resultLabel_;
    const SearchLeftCells cells = ComputeSearchLeftCells(
        BusyWidth(), hasResult, hasResult ? resultLabel_->ComputeDesiredSize(1.0f).x : 0.0f,
        {style_.imagePadding, resultTextPadding_, resultButtonPadding_});
    EditableTextBoxStyle style = style_.textBox;
    style.padding.x += cells.textStart;
    style.padding.z += SearchBoxTrailingSpace;

    InvalidateLayout();
    // 지우기 단추는 아이콘 칸 여백까지 누를 수 있다(UE ContentPadding(ImagePadding)).
    if (clear_) {
        if (auto padded = clear_->SetContentPadding(style_.imagePadding); !padded) {
            return padded;
        }
    }

    return box_->SetStyle(style);
}

Vec2 SearchBox::ComputeDesiredSize(float) const noexcept {
    return box_ ? box_->GetDesiredSize() : Vec2{};
}

Result<void> SearchBox::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!box_) {
        return Result<void>::Success();
    }

    const auto place = [&geometry](Element& child, Vec2 at, Vec2 size) noexcept {
        if (child.GetVisibility() == Visibility::Collapsed) {
            return Result<void>::Success();
        }

        return child.ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}));
    };
    Result<void> arranged = place(*box_, {}, geometry.size);
    // 돋보기·X는 같은 자리(결과 칸 뒤 + 4, 세로 가운데 — 글자 여백 앞 칸, 26.6절)다.
    const bool hasResult = result_ && resultLabel_;
    const Vec2 label = hasResult ? resultLabel_->GetDesiredSize() : Vec2{};
    const SearchLeftCells cells =
        ComputeSearchLeftCells(BusyWidth(), hasResult, label.x,
                               {style_.imagePadding, resultTextPadding_, resultButtonPadding_});
    const Vec2 icon{SearchBoxIconSize, SearchBoxIconSize};
    const float top = (geometry.size.y - SearchBoxIconSize) * 0.5f;
    const Vec2 left{cells.icon, top};
    if (arranged) {
        arranged = place(*glass_, left, icon);
    }

    if (arranged) {
        const Vec4& padding = style_.imagePadding;
        arranged = place(*clear_, {left.x - padding.x, left.y - padding.y},
                         {icon.x + padding.x + padding.z, icon.y + padding.y + padding.w});
    }

    if (arranged) {
        constexpr float BusySize = 2 * SearchBoxBusyRadius;
        arranged = place(*busy_, {0.0f, (geometry.size.y - BusySize) * 0.5f}, {BusySize, BusySize});
    }

    // 결과 표시는 왼쪽 앞: "n / m" + 위 + 아래 화살표(UE 왼쪽 정렬).
    if (arranged && hasResult) {
        arranged =
            place(*resultLabel_, {cells.resultLabel, (geometry.size.y - label.y) * 0.5f}, label);
        if (arranged) {
            arranged = place(*previous_, {cells.previous, top}, icon);
        }

        if (arranged) {
            arranged = place(*next_, {cells.next, top}, icon);
        }
    }

    return arranged;
}

AccessibleRole SearchBox::GetAccessibleRole() const noexcept {
    return AccessibleRole::TextEdit;
}

} // namespace rocks::ui
