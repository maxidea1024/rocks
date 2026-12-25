#include <ToolElements/Controls/SearchableComboBox.h>

#include "../Filtering/FilterText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/ToolElementsLog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

// 공백으로 나눈 낱말이 모두 name에 들어 있는가다(UE SSearchableComboBox::RefreshOptions —
// ParseIntoArrayWS 뒤 낱말마다 Contains, ASCII 대소문자 무시 — 공백은 필터 식과 같은 판정으로 전각
// 공백·NBSP도 나눈다). 빈 검색은 모두 맞는다.
bool MatchesComboSearch(StringView name, StringView query) noexcept {
    usize at = 0;
    while (at < query.ByteCount()) {
        if (const usize space = detail::FilterSpaceLength(query, at); space > 0) {
            at += space;
            continue;
        }

        const usize start = at;
        while (at < query.ByteCount() && detail::FilterSpaceLength(query, at) == 0) {
            ++at;
        }

        if (!name.Contains(StringView(query.Data() + start, at - start))) {
            return false;
        }
    }

    return true;
}

} // namespace

SearchableComboBox::SearchableComboBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                       Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      options_(allocator), filter_(allocator) {
}

Result<void> SearchableComboBox::Construct(Args&& args) noexcept {
    if (combo_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!math::IsFinite(args.fontSize) || args.fontSize < 0 || args.selected < -1 ||
        (args.selected >= 0 && static_cast<usize>(args.selected) >= args.options.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = args.fontSize > 0 ? args.fontSize : NormalFontSize;
    auto copied = CopyOptions(args.options);
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    auto combo = SharedPtr<ComboBox>::TryMake(allocator_, allocator_);
    if (!combo) {
        return Result<void>::Failure(combo.Error());
    }

    options_ = Move(copied.Value());
    opening_ = Move(args.onOpening);
    emptyText_ = Move(args.emptyText);
    combo_ = combo.Value();
    auto built = combo_->Construct(
        {.count = options_.Size(),
         .selected = args.selected,
         .makeOption = ComboBox::MakeOption::CreateLambda(
             [this](usize index, bool) noexcept { return MakeOption(index); }),
         .makeHeader =
             ComboBox::MakeHeader::CreateLambda([this]() noexcept { return MakeHeader(); }),
         .onSelectionChanged = Move(args.onSelectionChanged),
         // 펼칠 때마다 바깥이 항목을 다시 둘 기회를 주고 검색 글자를 비운다(UE
         // SSearchableComboBox OnMenuOpenChanged).
         .onOpening = Delegate<void()>::CreateLambda([this]() noexcept {
             opening_.ExecuteIfBound();
             ApplyFilter({});
         }),
         .makeEmpty =
             ComboBox::MakeEmpty::CreateLambda([this]() noexcept { return MakeEmpty(); })});
    if (!built) {
        return built;
    }

    combo_->SetOptionFilter(Delegate<bool(usize)>::CreateLambda([this](usize index) noexcept {
        return index < options_.Size() &&
               MatchesComboSearch(options_[index].View(), filter_.View());
    }));
    return TryAddChild(combo_);
}

Result<void> SearchableComboBox::SetOptions(Span<const StringView> options,
                                            int32 selected) noexcept {
    if (!combo_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (selected < -1 || (selected >= 0 && static_cast<usize>(selected) >= options.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto copied = CopyOptions(options);
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    // 표시 칸이 새 항목으로 지어지도록 항목을 먼저 바꾼다(실패하면 되돌린다).
    Array<String> previous = Move(options_);
    options_ = Move(copied.Value());
    auto refreshed = combo_->Refresh(options_.Size(), selected);
    if (!refreshed) {
        options_ = Move(previous);
    }

    return refreshed;
}

ComboBox* SearchableComboBox::Combo() const noexcept {
    return combo_.Get();
}

usize SearchableComboBox::OptionCount() const noexcept {
    return options_.Size();
}

StringView SearchableComboBox::OptionAt(usize index) const noexcept {
    return index < options_.Size() ? options_[index].View() : StringView{};
}

Result<Array<String>> SearchableComboBox::CopyOptions(Span<const StringView> options) noexcept {
    Array<String> copies(allocator_);
    if (auto reserved = copies.TryReserve(options.Size()); !reserved) {
        return Result<Array<String>>::Failure(reserved.Error());
    }

    for (const StringView option : options) {
        String copy(allocator_);
        if (auto assigned = copy.TryAssign(option); !assigned) {
            return Result<Array<String>>::Failure(assigned.Error());
        }

        // 예약한 만큼이라 실패하지 않는다.
        (void)copies.TryPushBack(Move(copy));
    }

    return Result<Array<String>>::Success(Move(copies));
}

SearchBox* SearchableComboBox::Search() const noexcept {
    return search_.Lock().Get();
}

StringView SearchableComboBox::FilterText() const noexcept {
    return filter_.View();
}

Result<SharedPtr<Element>> SearchableComboBox::MakeOption(usize index) noexcept {
    if (index >= options_.Size()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
    }

    // 항목은 값이지만 묶는다 — 목록 행(트리 안)이라 글꼴 언어가 바뀌면 스스로 다시
    // 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4). Text 할당 실패는 InvalidArgument로 온다.
    return MakeLabel(Text::FromValue(options_[index].View()));
}

Result<SharedPtr<Element>> SearchableComboBox::MakeEmpty() noexcept {
    return emptyText_.IsEmpty() ? Result<SharedPtr<Element>>::Success({}) : MakeLabel(emptyText_);
}

Result<void> SearchableComboBox::SetEmptyText(const Text& text) noexcept {
    if (!combo_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (text.IsIdentical(emptyText_)) {
        return Result<void>::Success();
    }

    Text previous = Move(emptyText_);
    emptyText_ = text.Clone();
    if (combo_->SelectedIndex() >= 0) {
        return Result<void>::Success();
    }

    auto shown = combo_->RefreshDisplay();
    if (!shown) {
        emptyText_ = Move(previous);
    }

    return shown;
}

Result<SharedPtr<Element>> SearchableComboBox::MakeLabel(const Text& text) noexcept {
    auto label = MakePlainLabel(allocator_, shaper_, text, fontSize_);
    if (!label) {
        return Result<SharedPtr<Element>>::Failure(label.Error());
    }

    // 칸보다 긴 고른 값이 화살표를 덮지 않게 끝을 줄인다.
    if (auto ellipsis = EnableEllipsis(*label.Value(), allocator_, shaper_, fontSize_); !ellipsis) {
        return Result<SharedPtr<Element>>::Failure(ellipsis.Error());
    }

    return Result<SharedPtr<Element>>::Success(label.Value());
}

Result<SharedPtr<Element>> SearchableComboBox::MakeHeader() noexcept {
    auto search = SharedPtr<SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!search) {
        return Result<SharedPtr<Element>>::Failure(search.Error());
    }

    // 바로 거른다(늦추지 않는다 — 목록이 글자를 따라온다).
    auto ready =
        search.Value()->Initialize({.fontSize = fontSize_,
                                    .delayChanges = false,
                                    .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                        [this](StringView text) noexcept { ApplyFilter(text); })});
    if (!ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    // ↑↓·Enter는 목록으로, Escape는 닫기다(UE OnKeyDownHandler — 편집기보다 먼저).
    search.Value()->Box()->Editor().SetOnKeyPreview(
        Delegate<KeyReply(const KeyEvent&)>::CreateLambda([this](const KeyEvent& key) noexcept {
            const input::InputEvent& event = key.input;
            if (event.type != input::InputEventType::KeyDown || !combo_) {
                return KeyReply::Unhandled();
            }

            if (event.key == input::Key::Up || event.key == input::Key::Down) {
                combo_->MoveHighlight(event.key == input::Key::Up ? -1 : 1);
                return KeyReply::Handled();
            }

            if (event.key == input::Key::Enter) {
                if (auto chosen = combo_->SelectHighlighted(SelectionCause::Key); !chosen) {
                    Log::Debug(LogToolElements,
                               "The searchable combo box has no visible option to choose");
                }

                return KeyReply::Handled();
            }

            if (event.key == input::Key::Escape) {
                combo_->Close();
                return KeyReply::Handled();
            }

            return KeyReply::Unhandled();
        }));
    search_ = WeakPtr<SearchBox>(search.Value());
    return Result<SharedPtr<Element>>::Success(search.Value());
}

void SearchableComboBox::ApplyFilter(StringView text) noexcept {
    if (auto copied = filter_.TryAssign(text); !copied) {
        Log::Warning(LogToolElements, "The searchable combo box could not keep its filter: {Error}",
                     ErrorCodeName(copied.Error()));
        filter_.Clear();
    }

    if (text.IsEmpty()) {
        if (auto search = search_.Lock(); search && !search->GetText().IsEmpty()) {
            if (auto cleared = search->SetText({}); !cleared) {
                Log::Warning(LogToolElements, "The combo search text could not be cleared: {Error}",
                             ErrorCodeName(cleared.Error()));
            }
        }
    }

    // 글자가 있으면 거른 첫 항목을 강조한다(UE: Enter는 FilteredOptionsSource[0]). 비우면(펼침)
    // 선택 항목 강조를 둔다.
    if (combo_) {
        combo_->RefreshOptionFilter(!text.IsEmpty());
    }
}

Vec2 SearchableComboBox::ComputeDesiredSize(float) const noexcept {
    return combo_ ? combo_->GetDesiredSize() : Vec2{};
}

Result<void> SearchableComboBox::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return combo_ ? combo_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks::ui
