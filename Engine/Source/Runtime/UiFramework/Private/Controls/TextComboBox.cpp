#include <UiFramework/Text/PlainLabel.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTextComboBox{"UiFramework.TextComboBox"};

} // namespace

TextComboBox::TextComboBox(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), options_(allocator) {
}

TextComboBox::~TextComboBox() noexcept {
    // 안쪽 콤보가 이 콤보보다 오래 살아도 해제된 this를 부르지 않게 모델 콜백을 푼다(31장 공통
    // 규칙 — 콜백 안전).
    if (combo_) {
        combo_->DisconnectModel();
    }
}

Result<void> TextComboBox::Initialize(Args&& args) noexcept {
    if (combo_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || args.selected < -1 ||
        (args.selected >= 0 && static_cast<usize>(args.selected) >= args.options.Size()) ||
        !math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = args.fontSize > 0 ? args.fontSize : NormalFontSize;
    labelFor_ = Move(args.labelFor);
    toolTipFor_ = Move(args.toolTipFor);
    emptyText_ = Move(args.emptyText);
    Array<String> copied(allocator_);
    for (StringView option : args.options) {
        String text(allocator_);
        auto stored = text.TryAssign(option);
        if (stored) {
            stored = copied.TryPushBack(Move(text));
        }

        if (!stored) {
            return stored;
        }
    }

    auto combo = SharedPtr<ComboBox>::TryMake(allocator_, allocator_);
    if (!combo) {
        return Result<void>::Failure(combo.Error());
    }

    options_ = Move(copied);
    auto built = combo.Value()->Construct(
        {.count = options_.Size(),
         .selected = args.selected,
         .makeOption = ComboBox::MakeOption::CreateLambda(
             [this](usize index, bool) noexcept { return MakeOption(index); }),
         .onSelectionChanged = Delegate<void(int32, SelectionCause)>::CreateLambda(
             [this](int32 index, SelectionCause cause) noexcept {
                 // 머리 툴팁을 먼저 맞춘 뒤 알린다(31장 공통 규칙 — 상태 먼저).
                 RefreshHeaderToolTip();
                 onSelectionChanged_.ExecuteIfBound(
                     index, index >= 0 ? options_[static_cast<usize>(index)].View() : StringView{},
                     cause);
             }),
         .decorateRow = toolTipFor_.IsBound() ? ComboBox::DecorateRow::CreateLambda(
                                                    [this](usize index, Element& row) noexcept {
                                                        return DecorateRow(index, row);
                                                    })
                                              : ComboBox::DecorateRow{},
         .makeEmpty =
             ComboBox::MakeEmpty::CreateLambda([this]() noexcept { return MakeEmpty(); })});
    if (built) {
        built = TryAddChild(combo.Value());
    }

    if (!built) {
        return built;
    }

    combo_ = combo.Value();
    onSelectionChanged_ = Move(args.onSelectionChanged);
    // 처음 고른 값도 머리 툴팁을 단다(Construct는 고름 사건을 보내지 않는다).
    RefreshHeaderToolTip();
    return Result<void>::Success();
}

Text TextComboBox::ToolTipFor(usize index) const noexcept {
    if (!toolTipFor_.IsBound() || index >= options_.Size()) {
        return Text();
    }

    // 기본 생성 Text(무효)와 빈 원문은 둘 다 툴팁 없음이다 — "없음"을 돌려주는 정상 값이라 경고하지
    // 않는다(31.7절 개정 3, labelFor와 다르다).
    return toolTipFor_.Execute(index);
}

Result<void> TextComboBox::DecorateRow(usize index, Element& row) noexcept {
    return SetTextToolTip(row, allocator_, shaper_, ToolTipFor(index));
}

void TextComboBox::RefreshHeaderToolTip() noexcept {
    if (!toolTipFor_.IsBound() || !combo_) {
        return;
    }

    // 머리 툴팁은 안쪽 ComboBox에 단다(UE SEnumComboBox가 안쪽 SComboButton에 ToolTipText를 단다) —
    // 가장 깊은 주인이 이기므로 호출자가 TextComboBox에 단 툴팁을 덮지 않는다.
    const int32 selected = SelectedIndex();
    Text text = selected >= 0 ? ToolTipFor(static_cast<usize>(selected)) : Text();
    if (text.IsIdentical(headerToolTip_)) {
        return;
    }

    if (auto set = SetTextToolTip(*combo_, allocator_, shaper_, text); !set) {
        // 고름은 이미 바뀌었으므로 호출을 실패시키지 않는다. 앞 선택지의 문구가 남지 않게 뗀다.
        Log::Error(LogTextComboBox,
                   "Could not set the tooltip of the selected combo option {Index}: {Error}",
                   selected, ErrorCodeName(set.Error()));
        (void)combo_->SetToolTipFactory({});
        headerToolTip_.Reset();
        return;
    }

    headerToolTip_ = Move(text);
}

Result<SharedPtr<Element>> TextComboBox::MakeOption(usize index) noexcept {
    if (index >= options_.Size()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
    }

    Text text;
    if (labelFor_) {
        text = labelFor_.Execute(index);
        if (!text.IsValid()) {
            Log::Warning(LogTextComboBox, "The label for combo option {Index} is not a valid text",
                         index);
            return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
        }
    } else {
        text = Text::FromValue(options_[index].View());
        if (!text.IsValid()) {
            return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return MakeLabel(text);
}

Result<SharedPtr<Element>> TextComboBox::MakeEmpty() noexcept {
    return emptyText_.IsEmpty() ? Result<SharedPtr<Element>>::Success({}) : MakeLabel(emptyText_);
}

Result<void> TextComboBox::SetEmptyText(const Text& text) noexcept {
    if (!combo_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (text.IsIdentical(emptyText_)) {
        return Result<void>::Success();
    }

    Text previous = Move(emptyText_);
    emptyText_ = text.Clone();
    if (SelectedIndex() >= 0) {
        return Result<void>::Success();
    }

    auto shown = combo_->RefreshDisplay();
    if (!shown) {
        emptyText_ = Move(previous);
    }

    return shown;
}

Result<SharedPtr<Element>> TextComboBox::MakeLabel(const Text& text) noexcept {
    auto label = MakePlainLabel(allocator_, shaper_, BlankIfEmpty(text), fontSize_);
    if (!label) {
        return Result<SharedPtr<Element>>::Failure(label.Error());
    }

    // 칸보다 긴 고른 값이 화살표를 덮지 않게 끝을 줄인다(전체 글은 머리 툴팁 —
    // RefreshHeaderToolTip).
    auto marker = MakeEllipsisMarker(allocator_, shaper_, fontSize_);
    if (!marker) {
        return Result<SharedPtr<Element>>::Failure(marker.Error());
    }

    label.Value()->SetEllipsisMarker(marker.Value());
    label.Value()->SetOverflow(TextOverflow::End);
    label.Value()->SetClipping(ElementClipping::OnDemand);
    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    return Result<SharedPtr<Element>>::Success(label.Value());
}

Result<void> TextComboBox::SetOptions(Span<const StringView> options) noexcept {
    if (!combo_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<String> copied(allocator_);
    for (StringView option : options) {
        String text(allocator_);
        auto stored = text.TryAssign(option);
        if (stored) {
            stored = copied.TryPushBack(Move(text));
        }

        if (!stored) {
            return stored;
        }
    }

    // 고른 글자가 새 목록에 있으면 그 자리로 옮긴다(UE STextComboBox RefreshOptions — 같은 항목
    // 유지).
    int32 selected = -1;
    const StringView current = SelectedText();
    for (usize i = 0; !current.IsEmpty() && i < copied.Size(); ++i) {
        if (copied[i].View() == current) {
            selected = static_cast<int32>(i);
            break;
        }
    }

    options_ = Move(copied);
    combo_->UpdateOptions(options_.Size(), selected);
    // 고름이 다른 자리로 옮겨도 ComboBox는 알리지 않고, 같은 번호라도 문구가 바뀌었을 수 있으므로
    // 머리 툴팁을 늘 다시 맞춘다.
    RefreshHeaderToolTip();
    return Result<void>::Success();
}

Result<void> TextComboBox::Select(int32 index, SelectionCause cause) noexcept {
    if (!combo_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return combo_->Select(index, cause);
}

int32 TextComboBox::SelectedIndex() const noexcept {
    return combo_ ? combo_->SelectedIndex() : -1;
}

StringView TextComboBox::SelectedText() const noexcept {
    const int32 index = SelectedIndex();
    return index >= 0 && static_cast<usize>(index) < options_.Size()
               ? options_[static_cast<usize>(index)].View()
               : StringView{};
}

usize TextComboBox::OptionCount() const noexcept {
    return options_.Size();
}

StringView TextComboBox::OptionAt(usize index) const noexcept {
    return index < options_.Size() ? options_[index].View() : StringView{};
}

ComboBox* TextComboBox::Combo() const noexcept {
    return combo_.Get();
}

Vec2 TextComboBox::ComputeDesiredSize(float) const noexcept {
    return combo_ ? combo_->SlotDesiredSize() : Vec2{};
}

Result<void> TextComboBox::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return combo_ ? combo_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks::ui
