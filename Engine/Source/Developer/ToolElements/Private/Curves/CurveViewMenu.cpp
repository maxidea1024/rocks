#include "BufferedCurve.h"
#include "CurveCommandBinding.h"
#include "CurveHandleDrag.h"
#include "CurveKeyDrag.h"
#include "CurveKeyInsertion.h"
#include "CurveViewTrack.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 곡선 화면의 오른쪽 클릭 메뉴다(Docs/Design/UiToolkit 53.12.5절 규칙 6 — UE
// FCurveEditorContextMenu): 키 위면 고른 키, 곡선 위면 그 곡선, 빈 곳이면 모든 곡선의 명령이다.

namespace rocks::ui {

namespace {

constexpr LogCategory LogCurveMenu{"ToolElements.Curves"};

constexpr TextLiteral CurveMenuKeysText = Loc(
    "ToolElements.CurveMenu.Keys", "{Keys, plural, one {# Selected Key} other {# Selected Keys}}",
    {.note = "Heading of the curve editor menu opened on a key."});
constexpr TextLiteral CurveMenuCurveText = Loc("ToolElements.CurveMenu.Curve", "Curve ''{Name}''",
                                               {.note = "Heading of the menu opened on a curve."});
constexpr TextLiteral CurveMenuAllText = Loc("ToolElements.CurveMenu.AllCurves", "All Curves");
constexpr TextLiteral CurveMenuAddKeyText = Loc("ToolElements.CurveMenu.AddKey", "Add Key");
constexpr TextLiteral CurveMenuAddKeyTip =
    Loc("ToolElements.CurveMenu.AddKeyToolTip", "Add a key to this curve at the clicked time.");
constexpr TextLiteral CurveMenuPasteTip =
    Loc("ToolElements.CurveMenu.PasteToolTip",
        "Paste the keys from the clipboard into this curve and replace the keys between the first "
        "and last pasted key.");
constexpr TextLiteral CurveMenuBufferText =
    Loc("ToolElements.CurveMenu.Buffer", "Buffer {Curves, plural, one {# Curve} other {# Curves}}",
        {.note = "Menu entry: store a copy of the curves."});
constexpr TextLiteral CurveMenuSwapText =
    Loc("ToolElements.CurveMenu.SwapBuffered",
        "Swap {Buffered, plural, one {# Buffered Curve} other {# Buffered Curves}} onto "
        "{Curves, plural, one {# Selected Curve} other {# Selected Curves}}",
        {.note = "Menu entry: exchange the stored curves with the current ones."});
constexpr TextLiteral CurveMenuApplyText =
    Loc("ToolElements.CurveMenu.ApplyBuffered",
        "Apply {Buffered, plural, one {# Buffered Curve} other {# Buffered Curves}} onto "
        "{Curves, plural, one {# Selected Curve} other {# Selected Curves}}",
        {.note = "Menu entry: replace the keys with the stored ones."});
constexpr TextLiteral CurveMenuBeforeText =
    Loc("ToolElements.CurveMenu.PreInfinity", "Pre-Infinity",
        {.note = "Submenu: how the curve continues before its first key."});
constexpr TextLiteral CurveMenuAfterText =
    Loc("ToolElements.CurveMenu.PostInfinity", "Post-Infinity",
        {.note = "Submenu: how the curve continues after its last key."});
constexpr TextLiteral CurveMenuTangentsText = Loc("ToolElements.CurveMenu.Tangents", "Tangents");
constexpr TextLiteral CurveMenuViewText = Loc("ToolElements.CurveMenu.ViewMode", "View Mode");

struct CurveMenuExtrapolation {
    Guid before;
    Guid after;
    CurveExtrapolation value;
};

constexpr CurveMenuExtrapolation CurveMenuExtrapolations[] = {
    {CurveExtrapolateBeforeCycleCommand, CurveExtrapolateAfterCycleCommand,
     CurveExtrapolation::Cycle},
    {CurveExtrapolateBeforeCycleWithOffsetCommand, CurveExtrapolateAfterCycleWithOffsetCommand,
     CurveExtrapolation::CycleWithOffset},
    {CurveExtrapolateBeforeOscillateCommand, CurveExtrapolateAfterOscillateCommand,
     CurveExtrapolation::Oscillate},
    {CurveExtrapolateBeforeLinearCommand, CurveExtrapolateAfterLinearCommand,
     CurveExtrapolation::Linear},
    {CurveExtrapolateBeforeConstantCommand, CurveExtrapolateAfterConstantCommand,
     CurveExtrapolation::Constant},
};

} // namespace

void CurveView::OpenContextMenu(Vec2 local, uint32 user) noexcept {
    menuHit_ = HitTestLocal(local);
    if (menuHit_.IsKey() && !selection_.ContainsKey(menuHit_.curve, menuHit_.key)) {
        PressPart(menuHit_, SelectMode::Replace);
    }

    if (const Track* track = FindTrack(menuHit_.curve)) {
        menuTime_ = SpaceOf(*track).TimeAt(static_cast<double>(local.x));
    }

    if (auto opened = menu_->OpenAt(local, user, FocusCause::Pointer); !opened) {
        Log::Warning(LogCurveMenu, "The curve menu could not open: {Error}",
                     ErrorCodeName(opened.Error()));
    }
}

Element* CurveView::ContextMenuContent() const noexcept {
    return menu_ ? menu_->MenuContent() : nullptr;
}

void CurveView::BuildExtrapolationMenu(MenuBuilder& menu, CurveSide side, CurveId curve) noexcept {
    // 명령은 고른 곡선에 듣는다. 메뉴는 누른 곡선을 고치므로 이름만 빌린다.
    for (const CurveMenuExtrapolation& entry : CurveMenuExtrapolations) {
        const CommandInfo* info = commands_->list.Definitions().Find(
            side == CurveSide::Before ? entry.before : entry.after);
        if (info == nullptr) {
            continue;
        }

        const CurveExtrapolation value = entry.value;
        menu.AddEntry(
            info->label,
            {.execute = Delegate<void()>::CreateLambda([this, side, value, curve]() noexcept {
                 if (auto set = SetExtrapolation(side, value, curve); !set) {
                     Log::Warning(LogCurveMenu, "The curve extrapolation could not be set: {Error}",
                                  ErrorCodeName(set.Error()));
                 }
             }),
             .isChecked = Delegate<bool()>::CreateLambda([this, side, value, curve]() noexcept {
                 return IsExtrapolation(side, value, curve);
             }),
             .check = MenuCheckKind::Radio,
             .toolTip = info->description.Clone()});
    }
}

void CurveView::SetMenuExtension(MenuFill&& fill) noexcept {
    menuExtension_ = Move(fill);
}

Result<SharedPtr<Element>> CurveView::MakeContextMenu() noexcept {
    using Made = Result<SharedPtr<Element>>;
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *menu_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    const CommandList& commands = commands_->list;
    MenuBuilder menu(context.Value(), menu_.Get());
    const Track* track = FindTrack(menuHit_.curve);
    // 키를 고르는 일이 곡선을 고르는 일보다 잦으므로, 곡선 위가 아니면 고른 키의 메뉴다(UE).
    if (!selection_.IsEmpty() && (track == nullptr || menuHit_.IsKey())) {
        const CurveSelectionInfo& info = SelectionInfo();
        menu.BeginSection(CurveMenuKeysText.Format({{"Keys", info.keyCount}}));
        if (info.editable) {
            menu.AddCommand(CurveCutCommand, commands);
            menu.AddCommand(CurvePasteCommand, commands);
            menu.AddCommand(CurvePasteMergeCommand, commands);
            menu.AddCommand(CurvePasteRelativeCommand, commands);
            menu.AddCommand(CurveCopyCommand, commands);
            menu.AddCommand(CurveDeleteKeysCommand, commands);
            menu.AddCommand(CurveFlattenCommand, commands);
            menu.AddCommand(CurveStraightenCommand, commands);
            menu.AddCommand(CurveSmartSnapCommand, commands);
            menu.AddSeparator();
            menu.AddCommand(CurveInterpAutoCommand, commands, MenuCheckKind::Radio);
            menu.AddCommand(CurveInterpUserCommand, commands, MenuCheckKind::Radio);
            menu.AddCommand(CurveInterpBreakCommand, commands, MenuCheckKind::Radio);
            menu.AddCommand(CurveInterpLinearCommand, commands, MenuCheckKind::Radio);
            menu.AddCommand(CurveInterpConstantCommand, commands, MenuCheckKind::Radio);
            menu.AddCommand(CurveWeightedCommand, commands, MenuCheckKind::Check);
            menu.AddSeparator();
        }
    } else if (track != nullptr) {
        const CurveId curve = track->id;
        const double time = menuTime_;
        menu.BeginSection(CurveMenuCurveText.Format({{"Name", track->source->Name()}}));
        if (!track->source->IsReadOnly()) {
            menu.AddEntry(
                CurveMenuAddKeyText,
                {.execute = Delegate<void()>::CreateLambda([this, curve, time]() noexcept {
                     if (auto added = AddKey(curve, time); !added) {
                         Log::Warning(LogCurveMenu, "A curve key could not be added: {Error}",
                                      ErrorCodeName(added.Error()));
                     }
                 }),
                 .toolTip = CurveMenuAddKeyTip});
            menu.AddEntry(
                CommonText::Paste,
                {.execute = Delegate<void()>::CreateLambda([this, curve]() noexcept {
                     if (auto pasted = Paste(CurvePasteMode::Overwrite, curve); !pasted) {
                         Log::Warning(LogCurveMenu, "The curve keys could not be pasted: {Error}",
                                      ErrorCodeName(pasted.Error()));
                     }
                 }),
                 .canExecute =
                     Delegate<bool()>::CreateLambda([this]() noexcept { return CanPaste(); }),
                 .toolTip = CurveMenuPasteTip},
                {.key = input::Key::V, .control = true});
            menu.AddSeparator();
            menu.AddSubMenu(CurveMenuBeforeText,
                            MenuFill::CreateLambda([this, curve](MenuBuilder& sub) noexcept {
                                BuildExtrapolationMenu(sub, CurveSide::Before, curve);
                                return Result<void>::Success();
                            }));
            menu.AddSubMenu(CurveMenuAfterText,
                            MenuFill::CreateLambda([this, curve](MenuBuilder& sub) noexcept {
                                BuildExtrapolationMenu(sub, CurveSide::After, curve);
                                return Result<void>::Success();
                            }));
            menu.AddSeparator();
        }
    } else {
        menu.BeginSection(CurveMenuAllText);
        menu.AddCommand(CurveAddKeysCommand, commands);
        menu.AddSeparator();
    }

    const usize targets = TargetCurveCount();
    menu.AddCommand(CurveBufferCommand, commands, MenuCheckKind::None, {},
                    CurveMenuBufferText.Format({{"Curves", targets}}));
    if (HasEditableCurve()) {
        menu.AddCommand(
            CurveSwapBufferedCommand, commands, MenuCheckKind::None, {},
            CurveMenuSwapText.Format({{"Buffered", buffered_.Size()}, {"Curves", targets}}));
        menu.AddCommand(
            CurveApplyBufferedCommand, commands, MenuCheckKind::None, {},
            CurveMenuApplyText.Format({{"Buffered", buffered_.Size()}, {"Curves", targets}}));
    }

    menu.AddSeparator();
    menu.AddCommand(CurveSelectAllCommand, commands);
    menu.AddCommand(CurveFitCommand, commands);
    menu.AddSeparator();
    menu.AddSubMenu(
        CurveMenuTangentsText, MenuFill::CreateLambda([&commands](MenuBuilder& sub) noexcept {
            sub.AddCommand(CurveTangentsAllCommand, commands, MenuCheckKind::Radio);
            sub.AddCommand(CurveTangentsUserCommand, commands, MenuCheckKind::Radio);
            sub.AddCommand(CurveTangentsSelectedCommand, commands, MenuCheckKind::Radio);
            sub.AddCommand(CurveTangentsNoneCommand, commands, MenuCheckKind::Radio);
            return Result<void>::Success();
        }));
    menu.AddSubMenu(CurveMenuViewText,
                    MenuFill::CreateLambda([&commands](MenuBuilder& sub) noexcept {
                        sub.AddCommand(CurveViewAbsoluteCommand, commands, MenuCheckKind::Radio);
                        sub.AddCommand(CurveViewNormalizedCommand, commands, MenuCheckKind::Radio);
                        sub.AddCommand(CurveViewStackedCommand, commands, MenuCheckKind::Radio);
                        return Result<void>::Success();
                    }));
    if (menuExtension_.IsBound()) {
        if (auto added = menuExtension_.Execute(menu); !added) {
            return Made::Failure(added.Error());
        }
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

} // namespace rocks::ui
