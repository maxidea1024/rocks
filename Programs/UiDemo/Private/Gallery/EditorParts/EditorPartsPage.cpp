#include "EditorPartsPage.h"

#include "../../DemoLog.h"

#include <UiWindowHost/Text/FontTextShaper.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Layout/VerticalStack.h>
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

// 명령 표 범주·묶음이다(34.7절 — 범주 머리·묶음 머리 행 견본).
constexpr StringView CommandCategory = "Level Editor";
constexpr StringView FileBundle = "File";
constexpr StringView EditBundle = "Edit";
constexpr StringView ViewBundle = "View";
// 색 속성 견본 색이다(디테일 행 색 막대).
constexpr LinearColor ColorPropertySample{0.2f, 0.55f, 0.9f, 1.0f};

// 편집기의 클립보드는 창 세션의 것이다(변환 Copy·Paste).
Platform EditorPartsPlatform() noexcept {
    return Platform{.readClipboardText = &platform::ReadClipboardText,
                    .writeClipboardText = &platform::WriteClipboardText};
}

// 명령 실행을 상태 글자에 남긴다("Executed: Save (3 commands run)").
void RecordExecution(EditorPartsData& data, StringView command) noexcept {
    ++data.executions;
    if (!data.status || !data.shaper) {
        return;
    }

    auto text =
        TryFormat(data.allocator, "Executed: {} ({} commands run)", command, data.executions);
    auto written = text ? ShapePlainLabel(data.allocator, *data.shaper, *data.status,
                                          text.Value().View(), SmallFontSize)
                        : Result<void>::Failure(text.Error());

    if (!written) {
        Log::Warning(LogUiDemo, "The command status text could not be updated: {Error}",
                     ErrorCodeName(written.Error()));
    }
}

Result<void> DefineCommands(EditorPartsData& data, Allocator& allocator) noexcept {
    const KeyChord ctrlS{.key = input::Key::S, .control = true};
    const KeyChord ctrlZ{.key = input::Key::Z, .control = true};
    const KeyChord ctrlY{.key = input::Key::Y, .control = true};
    const KeyChord ctrlG{.key = input::Key::G, .control = true};
    auto added = data.definitions.Add(EditorPartsSaveId, "Save", "Save the current level",
                                      {ctrlS, {}}, CommandCategory, FileBundle);
    if (added) {
        added = data.definitions.Add(EditorPartsUndoId, "Undo", "Undo the last action", {ctrlZ, {}},
                                     CommandCategory, EditBundle);
    }

    if (added) {
        added = data.definitions.Add(EditorPartsRedoId, "Redo", "Redo the last undone action",
                                     {ctrlY, {}}, CommandCategory, EditBundle);
    }

    if (added) {
        added = data.definitions.Add(EditorPartsGridId, "Grid", "Toggle the snapping grid",
                                     {ctrlG, {}}, CommandCategory, ViewBundle);
    }

    if (added) {
        added = data.bindings.Register(data.definitions);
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
    auto mapped = data.commands->Map(EditorPartsSaveId,
                                     {.execute = Delegate<void()>::CreateLambda([state]() noexcept {
                                          ++state->saves;
                                          RecordExecution(*state, "Save");
                                      }),
                                      .canExecute = Delegate<bool()>::CreateLambda(
                                          [state]() noexcept { return state->canSave; })});
    if (mapped) {
        mapped = data.commands->Map(EditorPartsUndoId,
                                    {.execute = Delegate<void()>::CreateLambda([state]() noexcept {
                                         ++state->undos;
                                         RecordExecution(*state, "Undo");
                                     })});
    }

    if (mapped) {
        mapped = data.commands->Map(EditorPartsRedoId,
                                    {.execute = Delegate<void()>::CreateLambda([state]() noexcept {
                                         ++state->redos;
                                         RecordExecution(*state, "Redo");
                                     })});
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

    // UW4d2 행(34.8절): 회전·변환 입력, 색 속성, 명령 표.
    const Platform platform = EditorPartsPlatform();
    if (build.Ok()) {
        auto rotator =
            SharedPtr<RotatorInputBox>::TryMake(allocator, allocator, textShaper, platform);
        auto made = rotator ? rotator.Value()->Initialize(
                                  NormalFontSize, {.colorAxisLabels = true, .displayToggle = true})
                            : Result<void>::Failure(rotator.Error());
        if (made) {
            made = rotator.Value()->SetRotator(Rotator<double>(0.0, 90.0, 0.0));
        }

        if (build.Take(made, "rotator input")) {
            page.rotator = rotator.Value();
            page.grid->AddRow("Rotator Input", "RotatorInputBox (Roll, Pitch, Yaw in degrees)",
                              page.rotator);
        }
    }

    if (build.Ok()) {
        auto transform =
            SharedPtr<TransformInputBox>::TryMake(allocator, allocator, textShaper, platform);
        auto made = transform ? transform.Value()->Initialize({.fontSize = NormalFontSize})
                              : Result<void>::Failure(transform.Error());
        for (uint32 c = 0; made && c < TransformComponentCount; ++c) {
            made = transform.Value()->SetComponent(TransformRow::Location, c, 0.0);
            if (made) {
                made = transform.Value()->SetComponent(TransformRow::Rotation, c, 0.0);
            }

            if (made) {
                made = transform.Value()->SetComponent(TransformRow::Scale, c, 1.0);
            }
        }

        if (build.Take(made, "transform input")) {
            page.transform = transform.Value();
            page.grid->AddRow("Transform Input",
                              "TransformInputBox (scale lock, reset to default, copy/paste)",
                              page.transform);
        }
    }

    if (build.Ok()) {
        auto color =
            SharedPtr<ColorPickerButton>::TryMake(allocator, allocator, textShaper, platform);
        auto made =
            color ? color.Value()->Initialize(SmallFontSize) : Result<void>::Failure(color.Error());
        if (made) {
            made = color.Value()->SetColor(ColorPropertySample);
            color.Value()->SetThemeStore(context.colorThemes);
        }

        if (build.Take(made, "color property")) {
            page.color = color.Value();
            page.grid->AddRow("Color Property", "ColorPickerButton (detail row color bar)",
                              page.color);
        }
    }

    if (build.Ok()) {
        auto table =
            SharedPtr<CommandBindingTable>::TryMake(allocator, allocator, textShaper, platform);
        auto status = MakePlainLabel(allocator, *textShaper, "Executed: (none)", SmallFontSize);
        auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
        auto column = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
        const CommandSet* sets[] = {&page.data->definitions};
        auto made = table && status && box && column
                        ? table.Value()->Initialize(NormalFontSize, page.data->bindings, sets,
                                                    BindingTableSampleNameWidth)
                        : Result<void>::Failure(ErrorCode::OutOfMemory);
        if (made) {
            made = box.Value()->SetWidthOverride(BindingTableSampleSize.x);
        }

        if (made) {
            made = box.Value()->SetHeightOverride(BindingTableSampleSize.y);
        }

        if (made) {
            made = box.Value()->TryAddChild(table.Value());
        }

        StackPanel::SlotArgs slots[2] = {
            {.align = StackAlignment::Start, .content = box.Value()},
            {.padding = 2.0f, .align = StackAlignment::Start, .content = status.Value()}};
        if (made) {
            made = column.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(slots, 2)});
        }

        if (build.Take(made, "command bindings")) {
            status.Value()->SetColor(LabelColor);
            page.bindingTable = table.Value();
            page.data->status = status.Value();
            page.data->shaper = textShaper;
            page.grid->AddRow("Command Bindings",
                              "CommandBindingTable (search, rebind, conflicts, reset all)",
                              column.Value());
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
