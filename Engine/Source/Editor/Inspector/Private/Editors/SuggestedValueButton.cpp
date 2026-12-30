#include "SuggestedValueButton.h"

#include "ValueEditorSupport.h"

#include <Core/Move.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>

// 제안 목록이 있는 글 칸이다(Docs/Design/RocksStrata 29장 ST6d11).
namespace rocks::editor {

namespace {

constexpr TextLiteral SuggestionsToolTip =
    Loc("Inspector.Suggestions.ToolTip", "Choose a value that is already in use");
constexpr TextLiteral SuggestionsEmptyText =
    Loc("Inspector.Suggestions.Empty", "No values are in use yet");

// 목록을 짓는 상태다. anchor는 이 상태를 쥔 생성기의 주인이라 생성기가 도는 동안 산다.
struct SuggestionMenu {
    Allocator* allocator = nullptr;
    SharedPtr<ui::TextShaper> shaper;
    FieldHandle handle;
    ui::MenuAnchor* anchor = nullptr;
};

// 펼친 목록 하나의 값이다(항목들이 함께 쥔다).
struct SuggestedValues {
    explicit SuggestedValues(Allocator& allocator, const FieldHandle& row) noexcept
        : handle(row), values(allocator), allocator(allocator) {
    }

    void Submit(usize index) const noexcept {
        FieldValue value(allocator);
        if (auto made = TextToField(handle, values[index].View(), value); !made) {
            WarnHandleError(handle, "keep the chosen value of", made.Error());
            return;
        }

        SubmitValue(handle, value);
    }

    FieldHandle handle;
    Array<String> values;
    Allocator& allocator;
};

Result<SharedPtr<ui::Element>> MakeSuggestionMenu(const SuggestionMenu& state) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto shared =
        SharedPtr<SuggestedValues>::TryMake(*state.allocator, *state.allocator, state.handle);
    auto context =
        ui::MenuContext::ForElement(*state.allocator, *state.anchor, state.shaper, *state.anchor);
    if (!shared || !context) {
        return ElementResult::Failure(!shared ? shared.Error() : context.Error());
    }

    const SharedPtr<SuggestedValues> values = shared.Value();
    if (auto listed = state.handle.Suggestions(values->values); !listed) {
        WarnHandleError(state.handle, "list the values of", listed.Error());
        values->values.Clear();
    }

    ui::MenuBuilder menu(context.Value(), state.anchor);
    for (usize index = 0; index < values->values.Size(); ++index) {
        menu.AddEntry(Text::FromValue(values->values[index].View()),
                      {.execute = Delegate<void()>::CreateLambda(
                           [values, index]() noexcept { values->Submit(index); })});
    }

    if (values->values.IsEmpty()) {
        menu.AddEntry(Text(SuggestionsEmptyText), {.canExecute = Delegate<bool()>::CreateLambda(
                                                       []() noexcept { return false; })});
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(SharedPtr<ui::Element>(panel.Value()))
                 : ElementResult::Failure(panel.Error());
}

Result<SharedPtr<ui::MenuAnchor>> MakeSuggestionButton(const InspectorValueArgs& args) noexcept {
    using AnchorResult = Result<SharedPtr<ui::MenuAnchor>>;
    auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(args.allocator, args.allocator);
    auto image = SharedPtr<ui::Frame>::TryMake(args.allocator, args.allocator);
    if (!anchor || !image) {
        return AnchorResult::Failure(!anchor ? anchor.Error() : image.Error());
    }

    auto made = SharedPtr<SuggestionMenu>::TryMake(args.allocator,
                                                   SuggestionMenu{.allocator = &args.allocator,
                                                                  .shaper = args.ui.shaper,
                                                                  .handle = args.handle,
                                                                  .anchor = anchor.Value().Get()});
    if (!made) {
        return AnchorResult::Failure(made.Error());
    }

    const SharedPtr<SuggestionMenu> state = made.Value();
    image.Value()->SetDesiredSize(InspectorValueIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> built = image.Value()->SetStyleBrush(ui::StyleBrush::Svg(
        ui::icons::ChevronDown, InspectorValueIconSize, ui::ThemeSlot::Foreground));
    if (built) {
        built = anchor.Value()->Construct(
            {.content = image.Value(),
             .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
                 [state]() noexcept { return MakeSuggestionMenu(*state); })});
    }

    if (built) {
        built = anchor.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        built = ui::SetTextToolTip(*anchor.Value(), args.allocator, args.ui.shaper,
                                   Text(SuggestionsToolTip));
    }

    return built ? AnchorResult::Success(anchor.Value()) : AnchorResult::Failure(built.Error());
}

} // namespace

Result<InspectorValueCell> MakeSuggestedValue(const InspectorValueArgs& args,
                                              InspectorValueCell&& inside) noexcept {
    auto button = MakeSuggestionButton(args);
    if (!button) {
        return Result<InspectorValueCell>::Failure(button.Error());
    }

    constexpr InspectorButtonEnabled CanChoose = [](const FieldHandle& handle) noexcept {
        return handle.IsEditable();
    };
    return MakeButtonRow(args, Move(inside), button.Value(), ui::StackAlignment::Center, CanChoose);
}

} // namespace rocks::editor
