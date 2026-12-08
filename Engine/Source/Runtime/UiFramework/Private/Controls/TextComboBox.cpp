#include <UiFramework/Text/PlainLabel.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTextComboBox{"UiFramework.TextComboBox"};

} // namespace

TextComboBox::TextComboBox(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), options_(allocator) {
}

TextComboBox::~TextComboBox() noexcept = default;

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
                 onSelectionChanged_.ExecuteIfBound(
                     index, index >= 0 ? options_[static_cast<usize>(index)].View() : StringView{},
                     cause);
             })});
    if (built) {
        built = TryAddChild(combo.Value());
    }

    if (!built) {
        return built;
    }

    combo_ = combo.Value();
    onSelectionChanged_ = Move(args.onSelectionChanged);
    return Result<void>::Success();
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

    auto label = MakePlainLabel(allocator_, shaper_, BlankIfEmpty(text), fontSize_);
    if (!label) {
        return Result<SharedPtr<Element>>::Failure(label.Error());
    }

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
