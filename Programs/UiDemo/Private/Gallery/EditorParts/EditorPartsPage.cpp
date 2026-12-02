#include "EditorPartsPage.h"

#include <UiWindowHost/Text/FontTextShaper.h>

#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui::gallery {

namespace {

// 툴바 견본 아이콘이다(엔진 Common 아이콘).
constexpr VectorImageKey SaveIcon = VectorImageKey::FromPath("Common/Save");
constexpr VectorImageKey UndoIcon = VectorImageKey::FromPath("Common/Undo");
constexpr VectorImageKey RedoIcon = VectorImageKey::FromPath("Common/Redo");
constexpr VectorImageKey GridIcon = VectorImageKey::FromPath("Common/Filter");
constexpr VectorImageKey PlayIcon = VectorImageKey::FromPath("Common/Play");
constexpr VectorImageKey OptionsIcon = VectorImageKey::FromPath("Common/Settings");
// 검색 위젯 칸 크기다(견본 — 입력 상자 모양 틀).
constexpr Vec2 SearchSlotSize{96.0f, 22.0f};
constexpr float SearchCornerRadius = 4.0f;

Result<void> DefineCommands(EditorPartsData& data, Allocator& allocator) noexcept {
    const KeyChord ctrlS{.key = input::Key::S, .control = true};
    const KeyChord ctrlZ{.key = input::Key::Z, .control = true};
    const KeyChord ctrlY{.key = input::Key::Y, .control = true};
    const KeyChord ctrlG{.key = input::Key::G, .control = true};
    auto added =
        data.definitions.Add(EditorPartsSaveId, "Save", "Save the current level", {ctrlS, {}});
    if (added) {
        added =
            data.definitions.Add(EditorPartsUndoId, "Undo", "Undo the last action", {ctrlZ, {}});
    }

    if (added) {
        added = data.definitions.Add(EditorPartsRedoId, "Redo", "Redo the last undone action",
                                     {ctrlY, {}});
    }

    if (added) {
        added = data.definitions.Add(EditorPartsGridId, "Grid", "Toggle the snapping grid",
                                     {ctrlG, {}});
    }

    if (!added) {
        return added;
    }

    auto commands =
        SharedPtr<CommandList>::TryMake(allocator, allocator, data.definitions, data.bindings);
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    data.commands = commands.Value();
    EditorPartsData* state = &data;
    auto mapped = data.commands->Map(
        EditorPartsSaveId,
        {.execute = Delegate<void()>::CreateLambda([state]() noexcept { ++state->saves; }),
         .canExecute =
             Delegate<bool()>::CreateLambda([state]() noexcept { return state->canSave; })});
    if (mapped) {
        mapped = data.commands->Map(
            EditorPartsUndoId,
            {.execute = Delegate<void()>::CreateLambda([state]() noexcept { ++state->undos; })});
    }

    if (mapped) {
        mapped = data.commands->Map(
            EditorPartsRedoId,
            {.execute = Delegate<void()>::CreateLambda([state]() noexcept { ++state->redos; })});
    }

    if (mapped) {
        mapped = data.commands->Map(EditorPartsGridId,
                                    {.execute = Delegate<void()>::CreateLambda(
                                         [state]() noexcept { state->grid = !state->grid; }),
                                     .isChecked = Delegate<bool()>::CreateLambda(
                                         [state]() noexcept { return state->grid; })});
    }

    return mapped;
}

Result<SharedPtr<Element>> MakeSearchSlot(Allocator& allocator, TextShaper& shaper) noexcept {
    auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto label = MakePlainLabel(allocator, shaper, "Search", NormalFontSize);
    if (!frame || !label) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    auto set = frame.Value()->SetStyleBrush(StyleBrush::RoundedBox(
        ThemeSlot::Input, SearchCornerRadius, ThemeSlot::InputOutline, 1.0f));
    if (set) {
        set = frame.Value()->SetPadding({6.0f, 2.0f, 6.0f, 2.0f});
    }

    if (set) {
        set = frame.Value()->TryAddChild(label.Value());
    }

    if (!set) {
        return Result<SharedPtr<Element>>::Failure(set.Error());
    }

    label.Value()->SetColor(LabelColor);
    frame.Value()->SetDesiredSize(SearchSlotSize);
    frame.Value()->SetContentAlignment(StackAlignment::Start, StackAlignment::Center);
    return Result<SharedPtr<Element>>::Success(frame.Value());
}

// 같은 블록 구성의 툴바를 짓는다(종류·스타일만 다르다).
Result<SharedPtr<ToolBar>> MakeSampleToolBar(EditorPartsData& data, Allocator& allocator,
                                             const SharedPtr<TextShaper>& shaper,
                                             ToolBarKind kind) noexcept {
    EditorPartsData* state = &data;
    ToolBarBuilder builder(allocator, shaper, data.commands, kind);
    builder.AddCommand(EditorPartsSaveId, MenuCheckKind::None, SaveIcon);
    builder.BeginSection("History");
    builder.AddCommand(EditorPartsUndoId, MenuCheckKind::None, UndoIcon);
    builder.AddCommand(EditorPartsRedoId, MenuCheckKind::None, RedoIcon);
    builder.BeginSection("View");
    builder.AddCommand(EditorPartsGridId, MenuCheckKind::None, GridIcon);
    builder.AddToggle("Play", PlayIcon,
                      Delegate<bool()>::CreateLambda([state]() noexcept { return state->playing; }),
                      Delegate<void(bool)>::CreateLambda(
                          [state](bool value) noexcept { state->playing = value; }),
                      "Start or stop the preview");
    builder.AddComboButton(
        "Options", OptionsIcon, MenuFill::CreateLambda([state](MenuBuilder& menu) noexcept {
            menu.AddEntry("Reset Layout", {.execute = Delegate<void()>::CreateLambda(
                                               [state]() noexcept { ++state->options; })});
            menu.AddEntry("Show Labels", {});
            return Result<void>::Success();
        }),
        "Toolbar options");
    builder.AddSeparator();
    builder.AddWidget(
        "Search", ToolBarWidgetFactory::CreateLambda([shaper](Allocator& widgetAllocator) noexcept {
            return MakeSearchSlot(widgetAllocator, *shaper);
        }),
        true);
    return builder.MakeToolBar();
}

} // namespace

Result<EditorPartsPage> BuildEditorPartsPage(GalleryContext& context) noexcept {
    Allocator& allocator = context.allocator;
    EditorPartsPage page;
    auto grid = UniquePtr<GalleryGrid>::TryMake(allocator, context, 1u);
    auto data = UniquePtr<EditorPartsData>::TryMake(allocator, allocator);
    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    auto narrowBox = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    if (const ErrorCode error = FirstError(grid, data, shaper, narrowBox);
        error != ErrorCode::None) {
        return Result<EditorPartsPage>::Failure(error);
    }

    page.grid = Move(grid.Value());
    page.data = Move(data.Value());
    page.narrowBox = narrowBox.Value();
    const SharedPtr<TextShaper> textShaper = shaper.Value();
    BuildStatus build;
    auto defined = DefineCommands(*page.data, allocator);
    build.Take(defined, "toolbar commands");
    if (build.Ok()) {
        auto toolbar = MakeSampleToolBar(*page.data, allocator, textShaper, ToolBarKind::Normal);
        if (build.Take(toolbar, "toolbar")) {
            page.toolbar = toolbar.Value();
            page.grid->AddRow("Toolbar", "ToolBarBuilder Normal (commands, toggle, combo, widget)",
                              page.toolbar);
        }
    }

    if (build.Ok()) {
        auto slim = MakeSampleToolBar(*page.data, allocator, textShaper, ToolBarKind::Slim);
        if (build.Take(slim, "slim toolbar")) {
            page.slim = slim.Value();
            page.grid->AddRow("Slim Toolbar", "ToolBarBuilder Slim (no keyboard focus)", page.slim);
        }
    }

    if (build.Ok()) {
        auto narrow = MakeSampleToolBar(*page.data, allocator, textShaper, ToolBarKind::Normal);
        if (build.Take(narrow, "narrow toolbar")) {
            page.narrow = narrow.Value();
            auto sized = page.narrowBox->SetWidthOverride(NarrowToolBarWidth);
            if (sized) {
                sized = page.narrowBox->TryAddChild(page.narrow);
            }

            if (build.Take(sized, "narrow toolbar box")) {
                page.grid->AddRow("Narrow Toolbar", "ClippingRow overflow button and menu",
                                  page.narrowBox);
            }
        }
    }

    if (!build.Ok()) {
        return Result<EditorPartsPage>::Failure(build.Error());
    }

    auto root = page.grid->Finish();
    if (!root) {
        return Result<EditorPartsPage>::Failure(root.Error());
    }

    page.root = root.Value();
    return Result<EditorPartsPage>::Success(Move(page));
}

} // namespace rocks::ui::gallery
