#include "EditorPartsPage.h"

#include "../../DemoLog.h"

#include <UiWindowHost/Text/FontTextShaper.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/CommonText.h>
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
// 툴바 검색 칸 폭이다(실제 SearchBox — 32.2절).
constexpr float SearchSlotWidth = 160.0f;

// 명령 표 범주·묶음이다(34.7절 — 범주 머리·묶음 머리 행 견본).
constexpr TextLiteral CommandCategory = Loc("UiDemo.EditorParts.LevelEditor", "Level Editor");
constexpr TextLiteral FileBundle = Loc("UiDemo.EditorParts.FileBundle", "File");
constexpr TextLiteral EditBundle = Loc("UiDemo.EditorParts.EditBundle", "Edit");
constexpr TextLiteral ViewBundle = Loc("UiDemo.EditorParts.ViewBundle", "View");
// 색 속성 견본 색이다(디테일 행 색 막대).
constexpr LinearColor ColorPropertySample{0.2f, 0.55f, 0.9f, 1.0f};

// 디테일 패널 견본 위 조작 줄의 간격이다.
constexpr float DetailsControlGap = 12.0f;
constexpr float DetailsControlsBottom = 4.0f;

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
    auto written = text ? BindPlainLabel(*data.status, data.shaper,
                                         Text::FromValue(text.Value().View()), SmallFontSize)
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
    auto added =
        data.definitions.Add(EditorPartsSaveId, ui::CommonText::Save,
                             Loc("UiDemo.EditorParts.SaveToolTip", "Save the current level"),
                             {ctrlS, {}}, CommandCategory, FileBundle);
    if (added) {
        added = data.definitions.Add(EditorPartsUndoId, ui::CommonText::Undo,
                                     Loc("UiDemo.EditorParts.UndoToolTip", "Undo the last action"),
                                     {ctrlZ, {}}, CommandCategory, EditBundle);
    }

    if (added) {
        added = data.definitions.Add(
            EditorPartsRedoId, ui::CommonText::Redo,
            Loc("UiDemo.EditorParts.RedoToolTip", "Redo the last undone action"), {ctrlY, {}},
            CommandCategory, EditBundle);
    }

    if (added) {
        added =
            data.definitions.Add(EditorPartsGridId, Loc("UiDemo.EditorParts.Grid", "Grid"),
                                 Loc("UiDemo.EditorParts.GridToolTip", "Toggle the snapping grid"),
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

// 툴바 위젯 칸의 검색 상자다(실제 입력 — 돋보기·X·힌트 "Search...", 고정 폭).
Result<SharedPtr<Element>> MakeSearchSlot(Allocator& allocator,
                                          const SharedPtr<TextShaper>& shaper) noexcept {
    auto search =
        SharedPtr<SearchBox>::TryMake(allocator, allocator, shaper, EditorPartsPlatform());
    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    if (!search || !box) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    auto set = search.Value()->Initialize({.fontSize = NormalFontSize});
    if (set) {
        set = box.Value()->SetWidthOverride(SearchSlotWidth);
    }

    if (set) {
        set = box.Value()->TryAddChild(search.Value());
    }

    if (!set) {
        return Result<SharedPtr<Element>>::Failure(set.Error());
    }

    return Result<SharedPtr<Element>>::Success(box.Value());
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
    builder.AddToggle(Loc("UiDemo.EditorParts.Play", "Play"), PlayIcon,
                      Delegate<bool()>::CreateLambda([state]() noexcept { return state->playing; }),
                      Delegate<void(bool)>::CreateLambda(
                          [state](bool value) noexcept { state->playing = value; }),
                      Loc("UiDemo.EditorParts.PlayToolTip", "Start or stop the preview"));
    builder.AddComboButton(Loc("UiDemo.EditorParts.Options", "Options"), OptionsIcon,
                           MenuFill::CreateLambda([state](MenuBuilder& menu) noexcept {
                               menu.AddEntry(Loc("UiDemo.EditorParts.ResetLayout", "Reset Layout"),
                                             {.execute = Delegate<void()>::CreateLambda(
                                                  [state]() noexcept { ++state->options; })});
                               menu.AddEntry(Loc("UiDemo.EditorParts.ShowLabels", "Show Labels"),
                                             {});
                               return Result<void>::Success();
                           }),
                           Loc("UiDemo.EditorParts.OptionsToolTip", "Toolbar options"));
    builder.AddSeparator();
    builder.AddWidget(
        Loc("UiDemo.EditorParts.Search", "Search"),
        ToolBarWidgetFactory::CreateLambda([shaper](Allocator& widgetAllocator) noexcept {
            return MakeSearchSlot(widgetAllocator, shaper);
        }),
        true);
    return builder.MakeToolBar();
}

// 디테일 패널 행이다: [여러 대상 흉내 체크 상자, Go to error 단추] 아래 고정 크기 격자.
Result<void> BuildDetailsPanel(GalleryContext& context, EditorPartsPage& page,
                               const SharedPtr<TextShaper>& shaper, Platform platform) noexcept {
    Allocator& allocator = context.allocator;
    auto details = UniquePtr<DetailsPanelSample>::TryMake(allocator, allocator, shaper, platform);
    auto grid = SharedPtr<PropertyGrid>::TryMake(allocator, allocator, shaper, platform);
    auto multiple = SharedPtr<CheckBox>::TryMake(allocator, allocator);
    auto multipleLabel = MakeText(context, "Multiple objects");
    auto goToError = MakeTextButton(context, "Go to error");
    auto controls = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    if (const ErrorCode error =
            FirstError(details, grid, multiple, multipleLabel, goToError, controls, column);
        error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    page.details = Move(details.Value());
    page.detailsGrid = grid.Value();
    page.detailsMultiple = multiple.Value();
    page.detailsGoToError = goToError.Value();
    DetailsPanelSample* sample = page.details.Get();
    auto made = sample->Initialize();
    if (made) {
        made = page.detailsMultiple->TryAddChild(multipleLabel.Value());
    }

    if (made) {
        made = page.detailsGrid->Initialize({.source = sample, .viewId = "GalleryDetails"});
    }

    if (!made) {
        return made;
    }

    sample->SetGrid(page.detailsGrid.Get());
    PropertyGrid* gridPointer = page.detailsGrid.Get();
    page.detailsMultiple->SetOnChanged(
        Delegate<void(CheckState)>::CreateLambda([sample](CheckState state) noexcept {
            if (auto set = sample->SetMultiple(state == CheckState::Checked); !set) {
                Log::Warning(LogUiDemo, "The details sample could not switch objects: {Error}",
                             ErrorCodeName(set.Error()));
            }
        }));
    page.detailsGoToError->SetOnClicked(Delegate<void()>::CreateLambda([gridPointer]() noexcept {
        if (auto shown = gridPointer->HighlightItem(DetailsErrorKey); !shown) {
            Log::Warning(LogUiDemo, "The details sample could not show the error row: {Error}",
                         ErrorCodeName(shown.Error()));
        }
    }));
    made =
        controls.Value()->TryAddSlot(page.detailsMultiple, {.alignment = StackAlignment::Center});
    if (made) {
        made = controls.Value()->TryAddSlot(
            page.detailsGoToError,
            {.before = DetailsControlGap, .alignment = StackAlignment::Center});
    }

    auto sized = made ? Sized(context, page.detailsGrid, DetailsPanelSampleSize)
                      : Result<SharedPtr<Element>>::Failure(made.Error());
    if (!sized) {
        return Result<void>::Failure(sized.Error());
    }

    made = column.Value()->TryAddSlot(
        controls.Value(), {.after = DetailsControlsBottom, .alignment = StackAlignment::Start});
    if (made) {
        made = column.Value()->TryAddSlot(sized.Value(), {.alignment = StackAlignment::Start});
    }

    if (made) {
        page.grid->AddRow("Details Panel",
                          "PropertyGrid (categories, advanced, arrays, search, view options)",
                          column.Value());
    }

    return made;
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
        auto status = MakePlainLabel(allocator, textShaper,
                                     Loc("Gallery.EditorParts.ExecutedNone", "Executed: (none)"),
                                     SmallFontSize);
        auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
        auto column = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
        const CommandSet* sets[] = {&page.data->definitions};
        auto made = table && status && box && column
                        ? table.Value()->Initialize(NormalFontSize, page.data->bindings, sets,
                                                    BindingTableSampleNameWidth)
                        : Result<void>::Failure(ErrorCode::OutOfMemory);
        // 묶음은 접힌 채 시작한다(UE AddGroup) — 견본은 File·Edit을 펴고 View는 접힌 채 둬 두
        // 모양을 함께 보인다(34.7절 "행 모양").
        const TextLiteral openBundles[] = {FileBundle, EditBundle};
        for (const TextLiteral& bundle : openBundles) {
            if (made) {
                made = table.Value()->SetBundleExpanded(CommandCategory, bundle, true);
            }
        }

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

    // UW4u-a1 행(41.1절): 거르기.
    if (build.Ok()) {
        auto filtering = UniquePtr<FilteringSample>::TryMake(allocator, allocator, textShaper);
        auto made = filtering ? filtering.Value()->Build(*page.grid, platform)
                              : Result<void>::Failure(filtering.Error());
        if (build.Take(made, "filtering")) {
            page.filtering = Move(filtering.Value());
        }
    }

    // UW4u-a2 행(41.2절): 알림.
    if (build.Ok()) {
        auto notifications =
            UniquePtr<NotificationsSample>::TryMake(allocator, context, textShaper);
        auto made = notifications ? notifications.Value()->Build(*page.grid)
                                  : Result<void>::Failure(notifications.Error());
        if (build.Take(made, "notifications")) {
            page.notifications = Move(notifications.Value());
        }
    }

    // UW4u-a3b 행(41.3절): 대화상자.
    if (build.Ok()) {
        auto dialogs = UniquePtr<DialogsSample>::TryMake(allocator, context, textShaper, platform);
        auto made =
            dialogs ? dialogs.Value()->Build(*page.grid) : Result<void>::Failure(dialogs.Error());
        if (build.Take(made, "dialogs")) {
            page.dialogs = Move(dialogs.Value());
        }
    }

    // UW4d3 행(35.7절): 디테일 패널.
    if (build.Ok()) {
        auto details = BuildDetailsPanel(context, page, textShaper, platform);
        build.Take(details, "details panel");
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
