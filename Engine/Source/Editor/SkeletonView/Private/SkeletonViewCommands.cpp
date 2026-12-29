#include <SkeletonView/SkeletonViewCommands.h>

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <PlatformWindow/Clipboard.h>
#include <SkeletonView/BoneDrawMode.h>
#include <SkeletonView/BoneDrawSizeControl.h>
#include <SkeletonView/LocalAxesMode.h>
#include <SkeletonView/SkeletonViewControl.h>
#include <SkeletonView/SkeletonViewSettings.h>
#include <SkeletonView/SkeletonViewTexts.h>
#include <UiCore/KeyChord.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_view_commands_file {

namespace {

using Command = SkeletonViewCommand;
using FinderRef = SharedPtr<const SkeletonViewFinder>;

// UE AnimationEditorMenus.cpp와 AnimViewportShowCommands.cpp의 글이다.
constexpr TextLiteral BonesMenuText = Loc("SkeletonView.Show.Bones", "Bones");
constexpr TextLiteral BonesMenuToolTip =
    Loc("SkeletonView.Show.BonesToolTip", "Bone Drawing Options");
constexpr TextLiteral ShowHeading = Loc("SkeletonView.Show.ShowHeading", "Show");
constexpr TextLiteral BoneDrawingHeading =
    Loc("SkeletonView.Show.BoneDrawingHeading", "Bone Drawing");
constexpr TextLiteral LocalAxesHeading =
    Loc("SkeletonView.Show.LocalAxesHeading", "Hierarchy Local Axes");
constexpr TextLiteral BoneDrawSizeText = Loc("SkeletonView.Show.BoneDrawSize", "Bone Draw Size:");
constexpr TextLiteral BoneDrawSizeToolTip =
    Loc("SkeletonView.Show.BoneDrawSizeToolTip", "Change bone size in viewport.");

constexpr double BoneDrawSizeSliderMax = 10.0;
constexpr float SpinWidth = 100.0f;

// 창마다의 값은 늘 바꿀 수 있고, 나머지는 사용자 설정에 쓸 수 있을 때만 바꾼다.
enum class Storage : uint8 {
    Window,
    Settings
};

struct Row {
    Command command;
    TextLiteral label;
    TextLiteral toolTip;
    Storage storage = Storage::Settings;
    void (*execute)(SkeletonViewControl&) noexcept = nullptr;
    bool (*isChecked)(const SkeletonViewControl&) noexcept = nullptr;
};

template <BoneDrawMode Mode>
void SetDrawMode(SkeletonViewControl& control) noexcept {
    control.SetBoneDrawMode(Mode);
}

template <BoneDrawMode Mode>
bool HasDrawMode(const SkeletonViewControl& control) noexcept {
    return control.Options().boneDrawMode == Mode;
}

template <LocalAxesMode Mode>
void SetAxesMode(SkeletonViewControl& control) noexcept {
    control.SetLocalAxesMode(Mode);
}

template <LocalAxesMode Mode>
bool HasAxesMode(const SkeletonViewControl& control) noexcept {
    return control.Options().localAxesMode == Mode;
}

bool AreBonesDrawn(const SkeletonViewControl& control) noexcept {
    return !HasDrawMode<BoneDrawMode::None>(control);
}

void ToggleBones(SkeletonViewControl& control) noexcept {
    control.SetBoneDrawMode(AreBonesDrawn(control) ? BoneDrawMode::None : BoneDrawMode::All);
}

constexpr Row BonesRow{Command::ShowBones,
                       Loc("SkeletonView.Commands.ShowBones", "Bones"),
                       Loc("SkeletonView.Commands.ShowBonesToolTip",
                           "When enabled displays all bones, otherwise none"),
                       Storage::Settings,
                       &ToggleBones,
                       &AreBonesDrawn};

constexpr Row ShowRows[] = {
    {Command::ShowSockets, Loc("SkeletonView.Commands.ShowSockets", "Sockets"),
     Loc("SkeletonView.Commands.ShowSocketsToolTip", "Display socket hitpoints"), Storage::Window,
     [](SkeletonViewControl& control) noexcept {
         control.SetSocketsShown(!control.AreSocketsShown());
     },
     [](const SkeletonViewControl& control) noexcept { return control.AreSocketsShown(); }},
    {Command::ShowBoneNames, Loc("SkeletonView.Commands.ShowBoneNames", "Bone Names"),
     Loc("SkeletonView.Commands.ShowBoneNamesToolTip", "Display bone names in the viewport"),
     Storage::Window,
     [](SkeletonViewControl& control) noexcept {
         control.SetBoneNamesShown(!control.AreBoneNamesShown());
     },
     [](const SkeletonViewControl& control) noexcept { return control.AreBoneNamesShown(); }},
    {Command::MultiColorBones, MultiColorBonesText, MultiColorBonesToolTip, Storage::Settings,
     [](SkeletonViewControl& control) noexcept { control.ToggleMultiColorBones(); },
     [](const SkeletonViewControl& control) noexcept { return control.Options().multiColorBones; }},
};

constexpr Row DrawModeRows[] = {
    {Command::DrawAllBones, Loc("SkeletonView.Commands.DrawAllBones", "All Hierarchy"),
     Loc("SkeletonView.Commands.DrawAllBonesToolTip", "Show all hierarchy joints"),
     Storage::Settings, &SetDrawMode<BoneDrawMode::All>, &HasDrawMode<BoneDrawMode::All>},
    {Command::DrawSelectedBones, Loc("SkeletonView.Commands.DrawSelectedBones", "Selected Only"),
     Loc("SkeletonView.Commands.DrawSelectedBonesToolTip", "Show only the selected bone"),
     Storage::Settings, &SetDrawMode<BoneDrawMode::Selected>, &HasDrawMode<BoneDrawMode::Selected>},
    {Command::DrawSelectedAndParents,
     Loc("SkeletonView.Commands.DrawSelectedAndParents", "Selected and Parents"),
     Loc("SkeletonView.Commands.DrawSelectedAndParentsToolTip",
         "Show the selected bone and its parents, to the root"),
     Storage::Settings, &SetDrawMode<BoneDrawMode::SelectedAndParents>,
     &HasDrawMode<BoneDrawMode::SelectedAndParents>},
    {Command::DrawSelectedAndChildren,
     Loc("SkeletonView.Commands.DrawSelectedAndChildren", "Selected and Children"),
     Loc("SkeletonView.Commands.DrawSelectedAndChildrenToolTip",
         "Show the selected bone and its children"),
     Storage::Settings, &SetDrawMode<BoneDrawMode::SelectedAndChildren>,
     &HasDrawMode<BoneDrawMode::SelectedAndChildren>},
    {Command::DrawSelectedAndBoth,
     Loc("SkeletonView.Commands.DrawSelectedAndBoth", "Selected and Parents and Children"),
     Loc("SkeletonView.Commands.DrawSelectedAndBothToolTip",
         "Show the selected bone and its parents and children"),
     Storage::Settings, &SetDrawMode<BoneDrawMode::SelectedAndParentsAndChildren>,
     &HasDrawMode<BoneDrawMode::SelectedAndParentsAndChildren>},
    {Command::DrawNoBones, Loc("SkeletonView.Commands.DrawNoBones", "None"),
     Loc("SkeletonView.Commands.DrawNoBonesToolTip", "Hide bone selection"), Storage::Settings,
     &SetDrawMode<BoneDrawMode::None>, &HasDrawMode<BoneDrawMode::None>},
};

constexpr Row AxesRows[] = {
    {Command::AllLocalAxes, Loc("SkeletonView.Commands.AllLocalAxes", "All"),
     Loc("SkeletonView.Commands.AllLocalAxesToolTip", "Show all local hierarchy axes"),
     Storage::Settings, &SetAxesMode<LocalAxesMode::All>, &HasAxesMode<LocalAxesMode::All>},
    {Command::SelectedLocalAxes, Loc("SkeletonView.Commands.SelectedLocalAxes", "Selected Only"),
     Loc("SkeletonView.Commands.SelectedLocalAxesToolTip",
         "Show only the local axes of the selected bones"),
     Storage::Settings, &SetAxesMode<LocalAxesMode::Selected>,
     &HasAxesMode<LocalAxesMode::Selected>},
    {Command::NoLocalAxes, Loc("SkeletonView.Commands.NoLocalAxes", "None"),
     Loc("SkeletonView.Commands.NoLocalAxesToolTip", "Hide all local hierarchy axis"),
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

void AddRows(ui::MenuBuilder& menu, const ui::CommandList& commands,
             const SkeletonViewCommandRange& range, Span<const Row> rows,
             ui::MenuCheckKind check) noexcept {
    for (const Row& row : rows) {
        menu.AddCommand(range.Id(row.command), commands, check);
    }
}

// 본 크기 칸의 조작이다. 고치는 동안 보이는 메시가 바뀌거나 끌기를 그만두면 메시에 쓰지 않는다.
class BoneSizeEdit final {
public:
    BoneSizeEdit(FinderRef finder, ui::SpinBox& spin, ObjectHandle mesh) noexcept
        : finder_(Move(finder)), spin_(spin), mesh_(mesh) {
    }

    void Preview(double value) noexcept {
        // 칸은 확정한 값도 확정 알림 뒤에 다시 알린다. 끄는 동안의 값만 미리 보인다.
        SkeletonViewControl* const shown = finder_->Find();
        if (shown != nullptr && spin_.IsDragging() && shown->BoneSize().Mesh() == mesh_) {
            shown->BoneSize().Preview(value);
        }
    }

    // 칸은 끌기를 그만두어도 이 다음에 앞의 값으로 확정을 알린다.
    void Cancel() noexcept {
        isCanceled_ = true;
    }

    void Commit(double value) noexcept {
        const bool isCanceled = isCanceled_;
        isCanceled_ = false;
        SkeletonViewControl* shown = finder_->Find();
        if (shown == nullptr) {
            return;
        }

        if (isCanceled || !(shown->BoneSize().Mesh() == mesh_)) {
            shown->BoneSize().CancelPreview();
        } else {
            shown->BoneSize().Commit(value);
            // 메시에 쓴 알림이 창을 닫을 수 있다.
            shown = finder_->Find();
        }

        if (shown == nullptr) {
            return;
        }

        // 쓰지 않았으면 칸도 메시의 값으로 돌아간다(메시의 값은 float다).
        mesh_ = shown->BoneSize().Mesh();
        const double kept = shown->BoneSize().Value();
        if (static_cast<float>(value) != static_cast<float>(kept)) {
            (void)spin_.SetValue(kept);
        }
    }

private:
    FinderRef finder_;
    // 이 객체를 쥔 칸이다.
    ui::SpinBox& spin_;
    // 칸이 보이는 값의 메시다.
    ObjectHandle mesh_;
    bool isCanceled_ = false;
};

// 본 크기 칸이다. 끄는 동안에는 화면만 바뀌고 확정할 때 메시에 쓴다.
Result<SharedPtr<ui::SpinBox>> MakeBoneSizeSpin(Allocator& allocator, const FinderRef& finder,
                                                SkeletonViewControl& control) noexcept {
    using SpinResult = Result<SharedPtr<ui::SpinBox>>;
    const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                .writeClipboardText = &platform::WriteClipboardText};
    const SharedPtr<ui::TextShaper>& shaper = control.Shaper();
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
        ready = spin.SetValue(control.BoneSize().Value());
    }

    if (ready) {
        ready = ui::SetTextToolTip(spin, allocator, shaper, Text(BoneDrawSizeToolTip));
    }

    if (!ready) {
        return SpinResult::Failure(ready.Error());
    }

    auto edit =
        SharedPtr<BoneSizeEdit>::TryMake(allocator, finder, spin, control.BoneSize().Mesh());
    if (!edit) {
        return SpinResult::Failure(edit.Error());
    }

    // 콜백은 칸의 것이라 칸보다 오래 살지 않는다.
    spin.SetOnChanged(Delegate<void(double)>::CreateLambda(
        [edit = edit.Value()](double value) noexcept { edit->Preview(value); }));
    spin.SetOnDragCanceled(
        Delegate<void()>::CreateLambda([edit = edit.Value()]() noexcept { edit->Cancel(); }));
    spin.SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [edit = edit.Value()](double value, ui::SpinCommitReason) noexcept {
            edit->Commit(value);
        }));
    spin.SetEnabled(control.BoneSize().CanEdit());
    return SpinResult::Success(Move(made.Value()));
}

Result<void> FillBonesMenu(ui::MenuBuilder& menu, const ui::CommandList& commands,
                           const SkeletonViewCommandRange& range, const FinderRef& finder,
                           Allocator& allocator) noexcept {
    SkeletonViewControl* const control = finder->Find();
    if (control == nullptr) {
        return Result<void>::Success();
    }

    // 새 칸은 메시의 값에서 시작한다.
    control->BoneSize().CancelPreview();
    auto size = MakeBoneSizeSpin(allocator, finder, *control);
    if (!size) {
        return Result<void>::Failure(size.Error());
    }

    menu.BeginSection(Text(ShowHeading));
    AddRows(menu, commands, range, ShowRows, ui::MenuCheckKind::Check);
    menu.BeginSection(Text(BoneDrawingHeading));
    menu.AddWidget(Text(BoneDrawSizeText), SharedPtr<ui::Element>(size.Value()));
    AddRows(menu, commands, range, DrawModeRows, ui::MenuCheckKind::Radio);
    menu.BeginSection(Text(LocalAxesHeading));
    AddRows(menu, commands, range, AxesRows, ui::MenuCheckKind::Radio);
    return Result<void>::Success();
}

// 하위 메뉴를 열 때 쓸 것이다. 처리기에 담을 수 있는 크기를 넘으므로 따로 만든다.
struct MenuParts {
    SharedPtr<ui::CommandList> commands;
    SkeletonViewCommandRange range;
    FinderRef finder;
    Allocator& allocator;
};

} // namespace

} // namespace skeleton_view_commands_file

using namespace skeleton_view_commands_file;

Result<void> DefineSkeletonViewCommands(ui::CommandSet& set, const SkeletonViewCommandRange& range,
                                        const Text& category) noexcept {
    return ForEachRow([&set, &range, &category](const Row& row) noexcept {
        const Guid id = range.Id(row.command);
        if (set.Find(id) != nullptr) {
            return Result<void>::Success();
        }

        ui::CommandChords chords;
        if (row.command == Command::ShowBones) {
            chords.primary = {.key = input::Key::B, .shift = true};
        }

        return set.Add(id, Text(row.label), Text(row.toolTip), chords, category);
    });
}

Result<void> MapSkeletonViewCommands(ui::CommandList& list, const SkeletonViewCommandRange& range,
                                     const SharedPtr<const SkeletonViewFinder>& finder) noexcept {
    return ForEachRow([&list, &range, &finder](const Row& row) noexcept {
        return list.Map(
            range.Id(row.command),
            {.execute = Delegate<void()>::CreateLambda([finder, execute = row.execute]() noexcept {
                 if (SkeletonViewControl* const control = finder->Find()) {
                     execute(*control);
                 }
             }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([finder, storage = row.storage]() noexcept {
                     const SkeletonViewControl* const control = finder->Find();
                     return control != nullptr &&
                            (storage == Storage::Window || control->CanEditOptions());
                 }),
             .isChecked =
                 Delegate<bool()>::CreateLambda([finder, isChecked = row.isChecked]() noexcept {
                     const SkeletonViewControl* const control = finder->Find();
                     return control != nullptr && isChecked(*control);
                 })});
    });
}

void AddSkeletonViewMenu(ui::MenuBuilder& menu, const SharedPtr<ui::CommandList>& commands,
                         const SkeletonViewCommandRange& range,
                         const SharedPtr<const SkeletonViewFinder>& finder,
                         Allocator& allocator) noexcept {
    auto parts = SharedPtr<MenuParts>::TryMake(
        allocator,
        MenuParts{.commands = commands, .range = range, .finder = finder, .allocator = allocator});
    // 만들지 못했으면 메뉴를 열 때 그 오류를 준다.
    menu.AddSubMenu(
        Text(BonesMenuText),
        ui::MenuFill::CreateLambda([parts = Move(parts)](ui::MenuBuilder& bones) noexcept {
            if (!parts) {
                return Result<void>::Failure(parts.Error());
            }

            const MenuParts& from = *parts.Value();
            return FillBonesMenu(bones, *from.commands, from.range, from.finder, from.allocator);
        }),
        {.toolTip = Text(BonesMenuToolTip)});
}

} // namespace rocks::editor
