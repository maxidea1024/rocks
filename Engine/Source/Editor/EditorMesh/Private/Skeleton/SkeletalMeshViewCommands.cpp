#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshViewCommands.h"

#include "../MeshEditorWindow.h"
#include "BoneDrawSize.h"
#include "SkeletalMeshViewTool.h"
#include "SkeletonViewTexts.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorMesh/BoneDrawMode.h>
#include <EditorMesh/LocalAxesMode.h>
#include <EditorMesh/MeshEditorIds.h>
#include <EditorMesh/SkeletonViewSettings.h>
#include <Input/InputTypes.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/KeyChord.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeletal_mesh_view_commands_file {

namespace {

// UE SAnimationEditorViewport.cpp의 글이다.
constexpr TextLiteral SkeletalMeshHeading =
    Loc("SkeletalMeshEditor.Show.SkeletalMesh", "Skeletal Mesh");
constexpr TextLiteral BonesMenuText = Loc("SkeletalMeshEditor.Show.Bones", "Bones");
constexpr TextLiteral BonesMenuToolTip =
    Loc("SkeletalMeshEditor.Show.BonesToolTip", "Bone Drawing Options");
constexpr TextLiteral ShowHeading = Loc("SkeletalMeshEditor.Show.ShowHeading", "Show");
constexpr TextLiteral BoneDrawingHeading =
    Loc("SkeletalMeshEditor.Show.BoneDrawingHeading", "Bone Drawing");
constexpr TextLiteral LocalAxesHeading =
    Loc("SkeletalMeshEditor.Show.LocalAxesHeading", "Hierarchy Local Axes");
constexpr TextLiteral BoneDrawSizeText =
    Loc("SkeletalMeshEditor.Show.BoneDrawSize", "Bone Draw Size:");
constexpr TextLiteral BoneDrawSizeToolTip =
    Loc("SkeletalMeshEditor.Show.BoneDrawSizeToolTip", "Change bone size in viewport.");

constexpr double BoneDrawSizeSliderMax = 10.0;
constexpr float SpinWidth = 100.0f;

// 놓은 창이거나 도구가 없으면 null이다.
SkeletalMeshViewTool* ToolOf(const WeakPtr<MeshEditorWindow>& weak) noexcept {
    const SharedPtr<MeshEditorWindow> window = weak.Lock();
    return window ? window->SkeletalViewTool() : nullptr;
}

// 창마다의 값은 늘 바꿀 수 있고, 나머지는 사용자 설정에 쓸 수 있을 때만 바꾼다.
enum class Storage : uint8 {
    Window,
    Settings
};

struct Row {
    Guid id;
    TextLiteral label;
    TextLiteral toolTip;
    Storage storage = Storage::Settings;
    void (*execute)(SkeletalMeshViewTool&) noexcept = nullptr;
    bool (*isChecked)(const SkeletalMeshViewTool&) noexcept = nullptr;
};

template <BoneDrawMode Mode>
void SetDrawMode(SkeletalMeshViewTool& tool) noexcept {
    tool.SetBoneDrawMode(Mode);
}

template <BoneDrawMode Mode>
bool HasDrawMode(const SkeletalMeshViewTool& tool) noexcept {
    return tool.Options().boneDrawMode == Mode;
}

template <LocalAxesMode Mode>
void SetAxesMode(SkeletalMeshViewTool& tool) noexcept {
    tool.SetLocalAxesMode(Mode);
}

template <LocalAxesMode Mode>
bool HasAxesMode(const SkeletalMeshViewTool& tool) noexcept {
    return tool.Options().localAxesMode == Mode;
}

bool AreBonesDrawn(const SkeletalMeshViewTool& tool) noexcept {
    return !HasDrawMode<BoneDrawMode::None>(tool);
}

void ToggleBones(SkeletalMeshViewTool& tool) noexcept {
    tool.SetBoneDrawMode(AreBonesDrawn(tool) ? BoneDrawMode::None : BoneDrawMode::All);
}

// 메뉴에 없다. 단축키는 Shift+B다.
constexpr Row BonesRow{SkeletalMeshShowBonesCommand,
                       Loc("SkeletalMeshEditor.Commands.ShowBones", "Bones"),
                       Loc("SkeletalMeshEditor.Commands.ShowBonesToolTip",
                           "When enabled displays all bones, otherwise none"),
                       Storage::Settings,
                       &ToggleBones,
                       &AreBonesDrawn};

constexpr Row ShowRows[] = {
    {SkeletalMeshShowSocketsCommand, Loc("SkeletalMeshEditor.Commands.ShowSockets", "Sockets"),
     Loc("SkeletalMeshEditor.Commands.ShowSocketsToolTip", "Display socket hitpoints"),
     Storage::Window,
     [](SkeletalMeshViewTool& tool) noexcept { tool.SetSocketsShown(!tool.AreSocketsShown()); },
     [](const SkeletalMeshViewTool& tool) noexcept { return tool.AreSocketsShown(); }},
    {SkeletalMeshShowBoneNamesCommand,
     Loc("SkeletalMeshEditor.Commands.ShowBoneNames", "Bone Names"),
     Loc("SkeletalMeshEditor.Commands.ShowBoneNamesToolTip", "Display bone names in the viewport"),
     Storage::Window,
     [](SkeletalMeshViewTool& tool) noexcept { tool.SetBoneNamesShown(!tool.AreBoneNamesShown()); },
     [](const SkeletalMeshViewTool& tool) noexcept { return tool.AreBoneNamesShown(); }},
    {SkeletalMeshMultiColorBonesCommand, MultiColorBonesText, MultiColorBonesToolTip,
     Storage::Settings, [](SkeletalMeshViewTool& tool) noexcept { tool.ToggleMultiColorBones(); },
     [](const SkeletalMeshViewTool& tool) noexcept { return tool.Options().multiColorBones; }},
};

constexpr Row DrawModeRows[] = {
    {SkeletalMeshDrawAllBonesCommand,
     Loc("SkeletalMeshEditor.Commands.DrawAllBones", "All Hierarchy"),
     Loc("SkeletalMeshEditor.Commands.DrawAllBonesToolTip", "Show all hierarchy joints"),
     Storage::Settings, &SetDrawMode<BoneDrawMode::All>, &HasDrawMode<BoneDrawMode::All>},
    {SkeletalMeshDrawSelectedBonesCommand,
     Loc("SkeletalMeshEditor.Commands.DrawSelectedBones", "Selected Only"),
     Loc("SkeletalMeshEditor.Commands.DrawSelectedBonesToolTip", "Show only the selected bone"),
     Storage::Settings, &SetDrawMode<BoneDrawMode::Selected>, &HasDrawMode<BoneDrawMode::Selected>},
    {SkeletalMeshDrawSelectedAndParentsCommand,
     Loc("SkeletalMeshEditor.Commands.DrawSelectedAndParents", "Selected and Parents"),
     Loc("SkeletalMeshEditor.Commands.DrawSelectedAndParentsToolTip",
         "Show the selected bone and its parents, to the root"),
     Storage::Settings, &SetDrawMode<BoneDrawMode::SelectedAndParents>,
     &HasDrawMode<BoneDrawMode::SelectedAndParents>},
    {SkeletalMeshDrawSelectedAndChildrenCommand,
     Loc("SkeletalMeshEditor.Commands.DrawSelectedAndChildren", "Selected and Children"),
     Loc("SkeletalMeshEditor.Commands.DrawSelectedAndChildrenToolTip",
         "Show the selected bone and its children"),
     Storage::Settings, &SetDrawMode<BoneDrawMode::SelectedAndChildren>,
     &HasDrawMode<BoneDrawMode::SelectedAndChildren>},
    {SkeletalMeshDrawSelectedAndBothCommand,
     Loc("SkeletalMeshEditor.Commands.DrawSelectedAndBoth", "Selected and Parents and Children"),
     Loc("SkeletalMeshEditor.Commands.DrawSelectedAndBothToolTip",
         "Show the selected bone and its parents and children"),
     Storage::Settings, &SetDrawMode<BoneDrawMode::SelectedAndParentsAndChildren>,
     &HasDrawMode<BoneDrawMode::SelectedAndParentsAndChildren>},
    {SkeletalMeshDrawNoBonesCommand, Loc("SkeletalMeshEditor.Commands.DrawNoBones", "None"),
     Loc("SkeletalMeshEditor.Commands.DrawNoBonesToolTip", "Hide bone selection"),
     Storage::Settings, &SetDrawMode<BoneDrawMode::None>, &HasDrawMode<BoneDrawMode::None>},
};

constexpr Row AxesRows[] = {
    {SkeletalMeshAllLocalAxesCommand, Loc("SkeletalMeshEditor.Commands.AllLocalAxes", "All"),
     Loc("SkeletalMeshEditor.Commands.AllLocalAxesToolTip", "Show all local hierarchy axes"),
     Storage::Settings, &SetAxesMode<LocalAxesMode::All>, &HasAxesMode<LocalAxesMode::All>},
    {SkeletalMeshSelectedLocalAxesCommand,
     Loc("SkeletalMeshEditor.Commands.SelectedLocalAxes", "Selected Only"),
     Loc("SkeletalMeshEditor.Commands.SelectedLocalAxesToolTip",
         "Show only the local axes of the selected bones"),
     Storage::Settings, &SetAxesMode<LocalAxesMode::Selected>,
     &HasAxesMode<LocalAxesMode::Selected>},
    {SkeletalMeshNoLocalAxesCommand, Loc("SkeletalMeshEditor.Commands.NoLocalAxes", "None"),
     Loc("SkeletalMeshEditor.Commands.NoLocalAxesToolTip", "Hide all local hierarchy axis"),
     Storage::Settings, &SetAxesMode<LocalAxesMode::None>, &HasAxesMode<LocalAxesMode::None>},
};

// 행마다 use를 부른다. 실패하면 멈춘다.
template <class Fn>
Result<void> ForEachRow(Fn&& use) noexcept {
    Result<void> done = use(BonesRow);
    const Span<const Row> groups[] = {ShowRows, DrawModeRows, AxesRows};
    for (const Span<const Row>& rows : groups) {
        for (const Row& row : rows) {
            if (done) {
                done = use(row);
            }
        }
    }

    return done;
}

void AddRows(ui::MenuBuilder& menu, const ui::CommandList& commands, Span<const Row> rows,
             ui::MenuCheckKind check) noexcept {
    for (const Row& row : rows) {
        menu.AddCommand(row.id, commands, check);
    }
}

// 본 크기 칸이다. 끄는 동안에는 화면만 바뀌고 확정할 때 메시에 쓴다.
Result<SharedPtr<ui::SpinBox>> MakeBoneSizeSpin(Allocator& allocator,
                                                const WeakPtr<MeshEditorWindow>& weak,
                                                SkeletalMeshViewTool& tool) noexcept {
    using SpinResult = Result<SharedPtr<ui::SpinBox>>;
    const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                .writeClipboardText = &platform::WriteClipboardText};
    const SharedPtr<ui::TextShaper>& shaper = tool.Shaper();
    auto made = SharedPtr<ui::SpinBox>::TryMake(allocator, allocator, shaper, platform);
    if (!made) {
        return SpinResult::Failure(made.Error());
    }

    ui::SpinBox& spin = *made.Value();
    Result<void> ready = spin.Initialize(ui::NormalFontSize);
    if (ready) {
        ready = spin.SetNumericKind(ui::NumericKind::Float);
    }

    if (ready) {
        ready = spin.SetValueRange(MinBoneDrawSize, {});
    }

    if (ready) {
        ready = spin.SetSliderRange(0.0, BoneDrawSizeSliderMax);
    }

    if (ready) {
        ready = spin.SetMinDesiredWidth(SpinWidth);
    }

    if (ready) {
        ready = spin.SetValue(tool.BoneSize().Value());
    }

    if (ready) {
        ready = ui::SetTextToolTip(spin, allocator, shaper, Text(BoneDrawSizeToolTip));
    }

    if (!ready) {
        return SpinResult::Failure(ready.Error());
    }

    // 두 콜백은 칸의 것이라 칸보다 오래 살지 않는다.
    ui::SpinBox* const box = &spin;
    spin.SetOnChanged(Delegate<void(double)>::CreateLambda([weak, box](double value) noexcept {
        // 칸은 확정한 값도 확정 알림 뒤에 다시 알린다. 끄는 동안의 값만 미리 보인다.
        SkeletalMeshViewTool* const shown = ToolOf(weak);
        if (shown != nullptr && box->IsDragging()) {
            shown->BoneSize().Preview(value);
        }
    }));
    spin.SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [weak, box](double value, ui::SpinCommitReason) noexcept {
            SkeletalMeshViewTool* const shown = ToolOf(weak);
            if (shown == nullptr) {
                return;
            }

            shown->BoneSize().Commit(value);
            // 쓰지 못했으면 칸도 메시의 값으로 돌아간다(메시의 값은 float다).
            const double kept = shown->BoneSize().Value();
            if (static_cast<float>(value) != static_cast<float>(kept)) {
                (void)box->SetValue(kept);
            }
        }));
    spin.SetEnabled(tool.BoneSize().CanEdit());
    return SpinResult::Success(Move(made.Value()));
}

Result<void> FillBonesMenu(ui::MenuBuilder& menu, const ui::CommandList& commands,
                           const WeakPtr<MeshEditorWindow>& weak) noexcept {
    const SharedPtr<MeshEditorWindow> window = weak.Lock();
    SkeletalMeshViewTool* const tool = ToolOf(weak);
    if (tool == nullptr) {
        return Result<void>::Success();
    }

    // 새 칸은 메시의 값에서 시작한다.
    tool->BoneSize().CancelPreview();
    auto size = MakeBoneSizeSpin(window->GetAllocator(), weak, *tool);
    if (!size) {
        return Result<void>::Failure(size.Error());
    }

    menu.BeginSection(Text(ShowHeading));
    AddRows(menu, commands, ShowRows, ui::MenuCheckKind::Check);
    menu.BeginSection(Text(BoneDrawingHeading));
    menu.AddWidget(Text(BoneDrawSizeText), size.Value());
    AddRows(menu, commands, DrawModeRows, ui::MenuCheckKind::Radio);
    menu.BeginSection(Text(LocalAxesHeading));
    AddRows(menu, commands, AxesRows, ui::MenuCheckKind::Radio);
    return Result<void>::Success();
}

} // namespace

} // namespace skeletal_mesh_view_commands_file

using namespace skeletal_mesh_view_commands_file;

Result<void> DefineSkeletalMeshViewCommands(ui::CommandSet& set, TextLiteral category) noexcept {
    return ForEachRow([&set, category](const Row& row) noexcept {
        if (set.Find(row.id) != nullptr) {
            return Result<void>::Success();
        }

        ui::CommandChords chords;
        if (row.id == SkeletalMeshShowBonesCommand) {
            chords.primary = {.key = input::Key::B, .shift = true};
        }

        return set.Add(row.id, row.label, row.toolTip, chords, category);
    });
}

Result<void> MapSkeletalMeshViewCommands(ui::CommandList& list,
                                         const SharedPtr<ui::CommandSet>& set,
                                         const WeakPtr<MeshEditorWindow>& window) noexcept {
    return ForEachRow([&list, &set, &window](const Row& row) noexcept {
        // canExecute가 셋을 쥔다(목록은 셋을 참조로 쥔다 — 목록이 부서질 때 함께 놓는다).
        return list.Map(
            row.id,
            {.execute = Delegate<void()>::CreateLambda([window, execute = row.execute]() noexcept {
                 if (SkeletalMeshViewTool* const tool = ToolOf(window)) {
                     execute(*tool);
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda([window, set,
                                                           storage = row.storage]() noexcept {
                 const SkeletalMeshViewTool* const tool = ToolOf(window);
                 return tool != nullptr && (storage == Storage::Window || tool->CanEditOptions());
             }),
             .isChecked =
                 Delegate<bool()>::CreateLambda([window, isChecked = row.isChecked]() noexcept {
                     const SkeletalMeshViewTool* const tool = ToolOf(window);
                     return tool != nullptr && isChecked(*tool);
                 })});
    });
}

void FillSkeletalMeshShowMenu(ui::MenuBuilder& menu, const SharedPtr<ui::CommandList>& commands,
                              const WeakPtr<MeshEditorWindow>& window) noexcept {
    menu.BeginSection(Text(SkeletalMeshHeading));
    menu.AddSubMenu(Text(BonesMenuText),
                    ui::MenuFill::CreateLambda([commands, window](ui::MenuBuilder& bones) noexcept {
                        return FillBonesMenu(bones, *commands, window);
                    }),
                    {.toolTip = Text(BonesMenuToolTip)});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
