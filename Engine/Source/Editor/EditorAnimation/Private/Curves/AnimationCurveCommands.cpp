#include "AnimationCurveCommands.h"

#include "../EditorAnimationLog.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineNameMenu.h"
#include "../Timeline/AnimationTimelineReveal.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationCurveEditing.h"
#include "AnimationCurveNames.h"
#include "AnimationCurveTracks.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace animation_curve_commands {

constexpr StringView AddTitle = "Add Curve";
constexpr StringView AddMetadataTitle = "Add Metadata";
constexpr StringView ToMetadataTitle = "Convert to Metadata";
constexpr StringView ToCurveTitle = "Convert to Curve";
constexpr StringView RemoveTitle = "Remove Curve";
constexpr StringView RemoveMetadataTitle = "Remove Metadata";
constexpr StringView RemoveAllTitle = "Remove All Curves";

constexpr TextLiteral CurvesHeading =
    Loc("AnimationCurves.Menu.Curves", "Curves",
        {.note = "Menu section with the commands of the row above the curves."});
constexpr TextLiteral OptionsHeading = Loc("AnimationCurves.Menu.Options", "Options");
constexpr TextLiteral CurveHeading =
    Loc("AnimationCurves.Menu.Curve", "Curve",
        {.note = "Menu section with the commands of one animation curve."});
constexpr TextLiteral MetadataHeading =
    Loc("AnimationCurves.Menu.Metadata", "Curve Metadata",
        {.note = "Menu section with the commands of a curve that is only a named flag."});

constexpr TextLiteral AddText = Loc("AnimationCurves.Menu.Add", "Add Curve\xE2\x80\xA6");
constexpr TextLiteral AddToolTip =
    Loc("AnimationCurves.Menu.AddToolTip",
        "Adds a curve. Its value changes over time and can drive materials, morph targets and "
        "game code.");
constexpr TextLiteral AddMetadataText =
    Loc("AnimationCurves.Menu.AddMetadata", "Add Metadata\xE2\x80\xA6");
constexpr TextLiteral AddMetadataToolTip =
    Loc("AnimationCurves.Menu.AddMetadataToolTip",
        "Adds a curve that has the value 1 for the whole length. Use it to mark the asset with a "
        "name.");
constexpr TextLiteral RemoveAllText = Loc("AnimationCurves.Menu.RemoveAll", "Remove All Curves");
constexpr TextLiteral EditText = Loc("AnimationCurves.Menu.Edit", "Edit Curve");
constexpr TextLiteral EditToolTip =
    Loc("AnimationCurves.Menu.EditToolTip", "Shows the keys of the curve in the Curve Editor.");
constexpr TextLiteral RenameText = Loc("AnimationCurves.Menu.Rename", "Rename");
constexpr TextLiteral ToMetadataText =
    Loc("AnimationCurves.Menu.ToMetadata", "Convert to Metadata");
constexpr TextLiteral ToMetadataToolTip =
    Loc("AnimationCurves.Menu.ToMetadataToolTip",
        "Removes the keys. The curve then has the value 1 for the whole length.");
constexpr TextLiteral ToCurveText = Loc("AnimationCurves.Menu.ToCurve", "Convert to Curve");
constexpr TextLiteral ToCurveToolTip =
    Loc("AnimationCurves.Menu.ToCurveToolTip", "Makes the value editable over time.");
constexpr TextLiteral RemoveText = Loc("AnimationCurves.Menu.Remove", "Remove Curve");
constexpr TextLiteral RemoveMetadataText =
    Loc("AnimationCurves.Menu.RemoveMetadata", "Remove Metadata");

constexpr TextLiteral CannotEditText =
    Loc("AnimationCurves.Commands.CannotEdit", "The asset cannot be edited now.");
constexpr TextLiteral NotAskedText =
    Loc("AnimationCurves.Commands.NotAsked",
        "The curves were not changed because the question could not be shown.");
constexpr TextLiteral QuestionTitle = Loc("AnimationCurves.Question.Title", "Animation Curves");
constexpr TextLiteral AskMetadataText =
    Loc("AnimationCurves.Question.ToMetadata",
        "If you convert the curve ''{Curve}'' to metadata, its {Count} keys are "
        "removed.\n\nDo you want to convert the curve?");
constexpr TextLiteral AskRemoveText = Loc(
    "AnimationCurves.Question.RemoveTimeStretch",
    "The curve ''{Curve}'' is the time stretch curve of this asset. If you remove it, the asset "
    "has no time stretch curve.\n\nDo you want to remove the curve?");
constexpr TextLiteral AskRemoveAllText =
    Loc("AnimationCurves.Question.RemoveAll",
        "Do you want to remove all {Count} curves of this asset?");

Delegate<bool()> Allows(bool allowed) noexcept {
    return Delegate<bool()>::CreateLambda([allowed]() noexcept { return allowed; });
}

ui::TrackItemId RowOf(uint32 number) noexcept {
    return ToTrackItemId(AnimationTimelineItemKind::Curve, number);
}

} // namespace animation_curve_commands

AnimationCurveCommands::AnimationCurveCommands(Allocator& allocator) noexcept
    : allocator_(allocator), question_(allocator) {
}

AnimationCurveCommands::~AnimationCurveCommands() noexcept = default;

Result<void> AnimationCurveCommands::Start(AnimationCurveWorkspace&& workspace) noexcept {
    if (!workspace.IsReady()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (workspace_.IsReady()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    workspace_ = Move(workspace);
    workspace_.tracks->SetRowMenu(AnimationCurveRowMenu::CreateLambda(
        [weak = WeakFromThis()](const Optional<uint32>& curve, ui::MenuBuilder& menu) noexcept {
            if (const SharedPtr<AnimationCurveCommands> self = weak.Lock()) {
                self->FillMenu(menu, curve);
            }

            return Result<void>::Success();
        }));
    return Result<void>::Success();
}

void AnimationCurveCommands::Release() noexcept {
    if (workspace_.tracks != nullptr) {
        workspace_.tracks->SetRowMenu({});
    }

    question_.Cancel();
    // 이 처리기들 안에서 창을 닫을 수 있다. 실행 중인 것은 비울 수만 있다.
    workspace_.editCurve.Unbind();
    workspace_.onNotice.Unbind();
    workspace_.timeline.Reset();
    workspace_.shaper.Reset();
    workspace_.editing = nullptr;
    workspace_.tracks = nullptr;
    workspace_.rows = nullptr;
    workspace_.packages = nullptr;
    workspace_.platform = {};
}

// ---- 읽기 ----

bool AnimationCurveCommands::Refresh() const noexcept {
    if (!workspace_.IsReady()) {
        return false;
    }

    // 다시 읽어야 번호가 지금 에셋의 자리를 가리킨다.
    (void)workspace_.editing->Revision();
    return true;
}

bool AnimationCurveCommands::CanEdit() const noexcept {
    return Refresh() && workspace_.editing->CanEdit();
}

Optional<uint32> AnimationCurveCommands::Find(uint32 number) const noexcept {
    return CanEdit() ? workspace_.editing->FindCurve(number) : Optional<uint32>();
}

void AnimationCurveCommands::Notify(const Text& reason) const noexcept {
    workspace_.onNotice.ExecuteIfBound(reason);
}

void AnimationCurveCommands::Ask(Text&& message, Confirmed action, uint32 number) noexcept {
    using namespace animation_curve_commands;
    const auto asked =
        question_.Open(*workspace_.timeline, workspace_.shaper,
                       {.title = Text(QuestionTitle), .message = Move(message)},
                       EditorQuestion::Answer::CreateLambda([weak = WeakFromThis(), action, number](
                                                                ui::AppReturnType answer) noexcept {
                           const SharedPtr<AnimationCurveCommands> self = weak.Lock();
                           if (self && answer == ui::AppReturnType::Yes) {
                               (self.Get()->*action)(number);
                           }
                       }));
    if (!asked) {
        Log::Warning(LogEditorAnimation,
                     "The question about the curves could not be shown: {Error}",
                     ErrorCodeName(asked.Error()));
        Notify(Text(NotAskedText));
    }
}

// ---- 명령 ----

void AnimationCurveCommands::Add(StringView name, bool isMetadata) noexcept {
    using namespace animation_curve_commands;
    if (!Refresh()) {
        return;
    }

    // 이름을 고르는 동안 에셋이 바뀌었을 수 있다.
    AnimationCurveEditing& editing = *workspace_.editing;
    const Text problem =
        editing.CanEdit() ? AnimationCurveNameProblem(editing, name, {}) : Text(CannotEditText);
    if (!problem.IsEmpty()) {
        Notify(problem);
        return;
    }

    const auto interned = editing.Names()->TryIntern(name);
    if (!interned) {
        return;
    }

    uint32 number = 0;
    const auto done =
        editing.Edit(isMetadata ? AddMetadataTitle : AddTitle,
                     AnimationCurveEdit::CreateLambda([&](AnimationCurveDraft& draft) noexcept {
                         const auto added = draft.AddCurve(interned.Value(), isMetadata);
                         if (!added) {
                             return Result<void>::Failure(added.Error());
                         }

                         number = editing.NewCurveNumber(draft.CurveId(added.Value()));
                         return Result<void>::Success();
                     }));
    if (done && workspace_.IsReady()) {
        ShowAnimationTimelineRow(*workspace_.timeline, *workspace_.rows, RowOf(number));
    }
}

void AnimationCurveCommands::Edit(uint32 number) noexcept {
    // 읽기 전용이어도 볼 수 있다.
    const Optional<uint32> index =
        Refresh() ? workspace_.editing->FindCurve(number) : Optional<uint32>();
    if (index && !workspace_.editing->Draft().Curve(*index)->metadata) {
        workspace_.editCurve.ExecuteIfBound(number);
    }
}

void AnimationCurveCommands::SetMetadata(uint32 number, bool isMetadata) noexcept {
    const Optional<uint32> index = Find(number);
    if (!index) {
        return;
    }

    const SharedPtr<const ClipCurve> curve = workspace_.editing->Draft().Curve(*index);
    const usize keys = curve->curve.Keys().Size();
    if (!isMetadata || curve->metadata || keys < 2) {
        ConvertNow(number, isMetadata);
        return;
    }

    Ask(animation_curve_commands::AskMetadataText.Format(
            {{"Curve", workspace_.editing->NameText(curve->name)},
             {"Count", static_cast<int64>(keys)}}),
        &AnimationCurveCommands::ToMetadataNow, number);
}

void AnimationCurveCommands::ToMetadataNow(uint32 number) noexcept {
    ConvertNow(number, true);
}

void AnimationCurveCommands::ConvertNow(uint32 number, bool isMetadata) noexcept {
    using namespace animation_curve_commands;
    // 묻는 동안 커브가 없어졌을 수 있다.
    const Optional<uint32> index = Find(number);
    if (index) {
        (void)workspace_.editing->Edit(
            isMetadata ? ToMetadataTitle : ToCurveTitle,
            AnimationCurveEdit::CreateLambda(
                [curve = *index, isMetadata](AnimationCurveDraft& draft) noexcept {
                    return draft.SetMetadata(curve, isMetadata);
                }));
    }
}

void AnimationCurveCommands::Remove(uint32 number) noexcept {
    const Optional<uint32> index = Find(number);
    if (!index) {
        return;
    }

    if (!workspace_.editing->IsTimeStretchCurve(*index)) {
        RemoveNow(number);
        return;
    }

    const SharedPtr<const ClipCurve> curve = workspace_.editing->Draft().Curve(*index);
    Ask(animation_curve_commands::AskRemoveText.Format(
            {{"Curve", workspace_.editing->NameText(curve->name)}}),
        &AnimationCurveCommands::RemoveNow, number);
}

void AnimationCurveCommands::RemoveNow(uint32 number) noexcept {
    using namespace animation_curve_commands;
    const Optional<uint32> index = Find(number);
    if (index) {
        const bool isMetadata = workspace_.editing->Draft().Curve(*index)->metadata;
        (void)workspace_.editing->Edit(
            isMetadata ? RemoveMetadataTitle : RemoveTitle,
            AnimationCurveEdit::CreateLambda([curve = *index](AnimationCurveDraft& draft) noexcept {
                return draft.RemoveCurves(Span<const uint32>(&curve, 1));
            }));
    }
}

void AnimationCurveCommands::RemoveAll() noexcept {
    const uint32 count = CanEdit() ? workspace_.editing->Draft().CurveCount() : 0u;
    if (count > 0) {
        Ask(animation_curve_commands::AskRemoveAllText.Format(
                {{"Count", static_cast<int64>(count)}}),
            &AnimationCurveCommands::RemoveAllNow, 0);
    }
}

void AnimationCurveCommands::RemoveAllNow(uint32 number) noexcept {
    (void)number;
    if (!CanEdit() || workspace_.editing->Draft().CurveCount() == 0) {
        return;
    }

    (void)workspace_.editing->Edit(
        animation_curve_commands::RemoveAllTitle,
        AnimationCurveEdit::CreateLambda([this](AnimationCurveDraft& draft) noexcept {
            Array<uint32> all(allocator_);
            for (uint32 index = 0; index < draft.CurveCount(); ++index) {
                if (auto added = all.TryPushBack(index); !added) {
                    return added;
                }
            }

            return draft.RemoveCurves(all.View());
        }));
}

// ---- 메뉴 ----

void AnimationCurveCommands::FillMenu(ui::MenuBuilder& menu,
                                      const Optional<uint32>& curve) noexcept {
    if (!Refresh()) {
        return;
    }

    if (curve) {
        FillCurveMenu(menu, *curve);
    } else {
        FillHeaderMenu(menu);
    }
}

void AnimationCurveCommands::FillHeaderMenu(ui::MenuBuilder& menu) noexcept {
    using namespace animation_curve_commands;
    menu.BeginSection(Text(CurvesHeading));
    AddNameMenu(menu, false);
    AddNameMenu(menu, true);
    menu.AddEntry(
        Text(RemoveAllText),
        {.execute = Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
             if (const SharedPtr<AnimationCurveCommands> self = weak.Lock()) {
                 self->RemoveAll();
             }
         }),
         .canExecute = Allows(CanEdit() && workspace_.editing->Draft().CurveCount() > 0)});
    menu.BeginSection(Text(OptionsHeading));
    workspace_.timeline->FillCurveOptions(menu);
}

void AnimationCurveCommands::AddNameMenu(ui::MenuBuilder& menu, bool isMetadata) noexcept {
    using namespace animation_curve_commands;
    const WeakPtr<AnimationCurveCommands> weak = WeakFromThis();
    const bool canAdd = CanEdit();
    auto added = AddAnimationTimelineNameMenu(
        menu, workspace_.timeline, workspace_.shaper, workspace_.platform, allocator_,
        {.label = Text(isMetadata ? AddMetadataText : AddText),
         .toolTip = !canAdd      ? Text(CannotEditText)
                    : isMetadata ? Text(AddMetadataToolTip)
                                 : Text(AddToolTip),
         .isEnabled = canAdd,
         .collect = Delegate<Result<void>(Array<String>&)>::CreateLambda(
             [weak](Array<String>& names) noexcept {
                 const SharedPtr<AnimationCurveCommands> self = weak.Lock();
                 return self && self->Refresh()
                            ? CollectNewCurveNames(*self->workspace_.packages,
                                                   *self->workspace_.editing, names)
                            : Result<void>::Failure(ErrorCode::NotReady);
             }),
         .verify = Delegate<Text(StringView)>::CreateLambda([weak](StringView name) noexcept {
             const SharedPtr<AnimationCurveCommands> self = weak.Lock();
             return self && self->Refresh()
                        ? AnimationCurveNameProblem(*self->workspace_.editing, name, {})
                        : Text(CannotEditText);
         }),
         .picked =
             Delegate<void(StringView)>::CreateLambda([weak, isMetadata](StringView name) noexcept {
                 if (const SharedPtr<AnimationCurveCommands> self = weak.Lock()) {
                     self->Add(name, isMetadata);
                 }
             })});
    if (!added) {
        Log::Warning(LogEditorAnimation, "The menu of curve names could not be made: {Error}",
                     ErrorCodeName(added.Error()));
    }
}

void AnimationCurveCommands::FillCurveMenu(ui::MenuBuilder& menu, uint32 number) noexcept {
    using namespace animation_curve_commands;
    const Optional<uint32> index = workspace_.editing->FindCurve(number);
    if (!index) {
        return;
    }

    const bool isMetadata = workspace_.editing->Draft().Curve(*index)->metadata;
    const bool canEdit = workspace_.editing->CanEdit();
    const WeakPtr<AnimationCurveCommands> weak = WeakFromThis();
    menu.BeginSection(Text(isMetadata ? MetadataHeading : CurveHeading));
    if (!isMetadata && workspace_.editCurve.IsBound()) {
        menu.AddEntry(Text(EditText),
                      {.execute = Delegate<void()>::CreateLambda([weak, number]() noexcept {
                           if (const SharedPtr<AnimationCurveCommands> self = weak.Lock()) {
                               self->Edit(number);
                           }
                       }),
                       .toolTip = Text(EditToolTip)});
    }

    menu.AddEntry(Text(RenameText),
                  {.execute = Delegate<void()>::CreateLambda([weak, number]() noexcept {
                       const SharedPtr<AnimationCurveCommands> self = weak.Lock();
                       if (self && self->workspace_.IsReady()) {
                           self->workspace_.timeline->RenameRow(RowOf(number));
                       }
                   }),
                   .canExecute = Allows(canEdit)});
    menu.AddEntry(Text(isMetadata ? ToCurveText : ToMetadataText),
                  {.execute = Delegate<void()>::CreateLambda([weak, number, isMetadata]() noexcept {
                       if (const SharedPtr<AnimationCurveCommands> self = weak.Lock()) {
                           self->SetMetadata(number, !isMetadata);
                       }
                   }),
                   .canExecute = Allows(canEdit),
                   .toolTip = Text(isMetadata ? ToCurveToolTip : ToMetadataToolTip)});
    menu.AddEntry(Text(isMetadata ? RemoveMetadataText : RemoveText),
                  {.execute = Delegate<void()>::CreateLambda([weak, number]() noexcept {
                       if (const SharedPtr<AnimationCurveCommands> self = weak.Lock()) {
                           self->Remove(number);
                       }
                   }),
                   .canExecute = Allows(canEdit)});
}

} // namespace rocks::editor
