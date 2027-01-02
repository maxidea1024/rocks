#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCurveEditorPanel.h"

#include "../EditorAnimationLog.h"
#include "AnimationCurveColor.h"
#include "AnimationCurveEditing.h"
#include "AnimationCurveEditorCurve.h"
#include "AnimationCurveEditorList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Interval.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveIcons.h>
#include <ToolElements/Curves/CurveKeyFields.h>
#include <ToolElements/Curves/CurveView.h>
#include <ToolElements/Curves/CurveViewCommandIds.h>
#include <ToolElements/Editing/EditPaint.h>
#include <ToolElements/Time/PlayheadOverlay.h>
#include <ToolElements/Time/TimeRuler.h>
#include <ToolElements/Time/TimeScale.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/StackLayout.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace animation_curve_editor_panel {

// 목록의 몫과 가장 좁은 폭이다.
constexpr float ListShare = 0.2f;
constexpr float ListMinimumWidth = 100.0f;
constexpr float Gap = 4.0f;
// 비활성 커브는 흐리다.
constexpr float DisabledOpacity = 0.4f;

constexpr TextLiteral HintText =
    Loc("AnimationCurves.Editor.Hint", "Select a curve to edit",
        {.note = "Shown in the Curve Editor while it shows no curve."});

template <class T>
void Warn(const Result<T>& result, StringView what) noexcept {
    if (!result) {
        Log::Warning(LogEditorAnimation, "The Curve Editor could not update its {Part}: {Error}",
                     what, ErrorCodeName(result.Error()));
    }
}

} // namespace animation_curve_editor_panel

AnimationCurveEditorPanel::AnimationCurveEditorPanel(Allocator& allocator) noexcept
    : allocator_(allocator), curves_(allocator), title_(allocator) {
}

AnimationCurveEditorPanel::~AnimationCurveEditorPanel() noexcept {
    Release();
}

SharedPtr<ui::Element> AnimationCurveEditorPanel::Element() const noexcept {
    return root_;
}

// ---- 짓기 ----

Result<void> AnimationCurveEditorPanel::Build(AnimationCurveEditorPanelArgs&& args) noexcept {
    using namespace animation_curve_editor_panel;
    if (!args.shaper || args.editing == nullptr || !args.scale || !args.ruler) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (root_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto root = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto columns = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto view = SharedPtr<ui::CurveView>::TryMake(allocator_, allocator_, args.shaper);
    auto list = SharedPtr<AnimationCurveEditorList>::TryMake(allocator_, allocator_, args.shaper);
    if (!root || !columns || !view || !list) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    args_ = Move(args);
    root_ = Move(root.Value());
    view_ = Move(view.Value());
    list_ = Move(list.Value());
    auto done = view_->Initialize({.listener = this, .platform = args_.platform});
    done = done ? view_->SetTimeScale(args_.scale) : Move(done);
    const SharedPtr<AnimationCurveEditorPanel> self = SharedFromThis();
    done = done ? list_->Initialize({.onSelected = Delegate<void()>::CreateWeak(
                                         self, &AnimationCurveEditorPanel::ShowSelected),
                                     .onStopped = Delegate<void()>::CreateWeak(
                                         self, &AnimationCurveEditorPanel::StopSelected)})
                : Move(done);
    if (!done) {
        return done;
    }

    auto tools = MakeTools();
    auto area = MakeCurveArea();
    if (!tools || !area) {
        return Result<void>::Failure(!tools ? tools.Error() : area.Error());
    }

    done = columns.Value()->AddSlot(list_, {.value = ListShare, .minSize = ListMinimumWidth});
    done = done ? columns.Value()->AddSlot(area.Value(), {.value = 1.0f - ListShare}) : Move(done);
    done = done ? root_->TryAddSlot(tools.Value(), ui::Auto) : Move(done);
    done = done ? root_->TryAddSlot(columns.Value(), ui::Fill(1.0f)) : Move(done);
    ShowHint();
    return done;
}

Result<SharedPtr<ui::Element>> AnimationCurveEditorPanel::MakeTools() noexcept {
    using namespace animation_curve_editor_panel;
    using Made = Result<SharedPtr<ui::Element>>;
    ui::ToolBarBuilder bar(allocator_, args_.shaper, {}, ui::ToolBarKind::Slim);
    const ui::CommandList& commands = view_->Commands();
    bar.AddCommand(ui::CurveFitCommand, commands);
    bar.AddSeparator();
    bar.AddCommand(ui::CurveInterpAutoCommand, commands, ui::MenuCheckKind::Radio,
                   ui::icons::CurveKeyCubic);
    bar.AddCommand(ui::CurveInterpUserCommand, commands, ui::MenuCheckKind::Radio,
                   ui::icons::CurveKeyCubic);
    bar.AddCommand(ui::CurveInterpBreakCommand, commands, ui::MenuCheckKind::Radio,
                   ui::icons::CurveKeyCubic);
    bar.AddCommand(ui::CurveInterpLinearCommand, commands, ui::MenuCheckKind::Radio,
                   ui::icons::CurveKeyLinear);
    bar.AddCommand(ui::CurveInterpConstantCommand, commands, ui::MenuCheckKind::Radio,
                   ui::icons::CurveKeyConstant);
    bar.AddSeparator();
    bar.AddCommand(ui::CurveViewAbsoluteCommand, commands, ui::MenuCheckKind::Radio);
    bar.AddCommand(ui::CurveViewNormalizedCommand, commands, ui::MenuCheckKind::Radio);
    bar.AddCommand(ui::CurveViewStackedCommand, commands, ui::MenuCheckKind::Radio);
    auto tools = bar.MakeToolBar();
    auto fields = SharedPtr<ui::CurveKeyFields>::TryMake(allocator_, allocator_, args_.shaper,
                                                         args_.platform);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!tools || !fields || !row) {
        return Made::Failure(!tools ? tools.Error() : !fields ? fields.Error() : row.Error());
    }

    ui::StackSlot place = ui::Fill(1.0f);
    place.alignment = ui::StackAlignment::Center;
    auto done = fields.Value()->Initialize(view_, ui::SmallFontSize);
    done = done ? row.Value()->TryAddSlot(tools.Value(), place) : Move(done);
    done = done ? row.Value()->TryAddSlot(
                      fields.Value(),
                      {.before = Gap, .after = Gap, .alignment = ui::StackAlignment::Center})
                : Move(done);
    return done ? Made::Success(SharedPtr<ui::Element>(row.Value())) : Made::Failure(done.Error());
}

Result<SharedPtr<ui::Element>> AnimationCurveEditorPanel::MakeCurveArea() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto layers = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto playhead = SharedPtr<ui::PlayheadOverlay>::TryMake(allocator_, allocator_);
    auto hint = MakeHint();
    if (!stack || !layers || !playhead || !hint) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    hint_ = Move(hint.Value());
    // 눈금 줄과 화면의 너비가 같아야 시간이 나란하다.
    auto done = playhead.Value()->Initialize({.scale = args_.scale});
    done = done ? layers.Value()->TryAddChild(view_) : Move(done);
    done = done ? layers.Value()->TryAddChild(playhead.Value()) : Move(done);
    done = done ? layers.Value()->TryAddChild(hint_) : Move(done);
    done = done ? stack.Value()->TryAddSlot(args_.ruler, ui::Auto) : Move(done);
    done = done ? stack.Value()->TryAddSlot(layers.Value(), ui::Fill(1.0f)) : Move(done);
    return done ? Made::Success(SharedPtr<ui::Element>(stack.Value()))
                : Made::Failure(done.Error());
}

Result<SharedPtr<ui::Element>> AnimationCurveEditorPanel::MakeHint() noexcept {
    using namespace animation_curve_editor_panel;
    using Made = Result<SharedPtr<ui::Element>>;
    auto label = ui::MakePlainLabel(allocator_, args_.shaper, Text(HintText), ui::NormalFontSize);
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!label || !frame) {
        return Made::Failure(!label ? label.Error() : frame.Error());
    }

    label.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    auto done = frame.Value()->SetStyleBrush(ui::StyleBrush::None());
    done = done ? frame.Value()->TryAddChild(label.Value()) : Move(done);
    if (!done) {
        return Made::Failure(done.Error());
    }

    frame.Value()->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
    return Made::Success(SharedPtr<ui::Element>(frame.Value()));
}

void AnimationCurveEditorPanel::Release() noexcept {
    if (isReleased_) {
        return;
    }

    // 끌고 있으면 화면에서 뗄 때 취소된다. EndEdit이 editing의 묶음을 닫는다.
    isReleased_ = true;
    for (const UniquePtr<AnimationCurveEditorCurve>& curve : curves_) {
        SetShown(*curve, false);
    }

    curves_.Clear();
    if (list_) {
        list_->Release();
    }

    args_ = {};
}

// ---- 목록 ----

AnimationCurveEditorCurve* AnimationCurveEditorPanel::FindCurve(uint32 number) const noexcept {
    for (const UniquePtr<AnimationCurveEditorCurve>& curve : curves_) {
        if (curve->Number() == number) {
            return curve.Get();
        }
    }

    return nullptr;
}

Result<AnimationCurveEditorCurve*> AnimationCurveEditorPanel::AddCurve(uint32 number) noexcept {
    using Made = Result<AnimationCurveEditorCurve*>;
    auto curve = UniquePtr<AnimationCurveEditorCurve>::TryMake(
        allocator_, allocator_, number,
        AnimationCurveEditorCurve::EditedHandler::CreateLambda(
            [this](AnimationCurveEditorCurve&) noexcept {
                if (isEditing_ && !isBlocked_) {
                    hasFailed_ = !Preview();
                }
            }));
    if (!curve) {
        return Made::Failure(curve.Error());
    }

    AnimationCurveEditorCurve* const added = curve.Value().Get();
    if (auto pushed = curves_.TryPushBack(Move(curve.Value())); !pushed) {
        return Made::Failure(pushed.Error());
    }

    return Made::Success(added);
}

void AnimationCurveEditorPanel::Show(uint32 number) noexcept {
    using namespace animation_curve_editor_panel;
    if (isReleased_ || isEditing_ || !root_) {
        return;
    }

    (void)args_.editing->Revision();
    const Optional<uint32> index = args_.editing->FindCurve(number);
    if (!index || args_.editing->Draft().Curve(*index)->metadata) {
        return;
    }

    AnimationCurveEditorCurve* curve = FindCurve(number);
    if (curve == nullptr) {
        auto added = AddCurve(number);
        if (!added) {
            Warn(added, "list");
            return;
        }

        curve = added.Value();
    }

    // 더한 커브의 값과 이름을 읽은 뒤에 보인다.
    synced_.Reset();
    Warn(Sync(), "curves");
    SetShown(*curve, true);
    Warn(RefreshList(), "list");
    ShowHint();
    // 앞서 고른 키에만 맞추면 연 커브가 보이지 않을 수 있다.
    view_->ClearSelection();
    view_->FitValue();
}

void AnimationCurveEditorPanel::SetShown(AnimationCurveEditorCurve& curve, bool isShown) noexcept {
    if ((curve.shown != ui::CurveId::None) == isShown) {
        return;
    }

    if (!isShown) {
        const ui::CurveId shown = curve.shown;
        curve.shown = ui::CurveId::None;
        view_->RemoveCurve(shown);
        return;
    }

    const auto added = view_->AddCurve(curve.Source());
    animation_curve_editor_panel::Warn(added, "view");
    curve.shown = added ? added.Value() : ui::CurveId::None;
}

void AnimationCurveEditorPanel::Remove(uint32 number) noexcept {
    if (AnimationCurveEditorCurve* const curve = FindCurve(number); curve != nullptr) {
        SetShown(*curve, false);
    }

    // 떼는 동안 에셋에 맞추며 빠졌을 수 있다. 다시 찾는다.
    for (usize index = 0; index < curves_.Size(); ++index) {
        if (curves_[index]->Number() == number) {
            (void)curves_.TryRemoveAt(index);
            return;
        }
    }
}

void AnimationCurveEditorPanel::ShowSelected() noexcept {
    // 끌던 커브를 빼면 그 끌기가 취소되고 에셋에 맞춘다. 그때 없어진 커브가 빠질 수 있다.
    bool isChanged = false;
    for (usize index = 0; index < curves_.Size(); ++index) {
        AnimationCurveEditorCurve& curve = *curves_[index];
        const bool isSelected = list_->IsSelected(curve.Number());
        isChanged = isChanged || (curve.shown != ui::CurveId::None) != isSelected;
        SetShown(curve, isSelected);
    }

    ShowHint();
    // 보이는 커브가 바뀌면 값 축을 다시 맞춘다(UE SCurveEditorPanel).
    if (isChanged && view_->CurveCount() > 0) {
        view_->FitAllValues();
    }
}

void AnimationCurveEditorPanel::StopSelected() noexcept {
    Array<uint32> stopped(allocator_);
    for (const UniquePtr<AnimationCurveEditorCurve>& curve : curves_) {
        if (!list_->IsSelected(curve->Number())) {
            continue;
        }

        if (auto added = stopped.TryPushBack(curve->Number()); !added) {
            animation_curve_editor_panel::Warn(added, "list");
            return;
        }
    }

    for (const uint32 number : stopped) {
        Remove(number);
    }

    animation_curve_editor_panel::Warn(RefreshList(), "list");
    ShowHint();
}

Result<void> AnimationCurveEditorPanel::RefreshList() noexcept {
    Array<AnimationCurveEditorList::Row> rows(allocator_);
    for (const UniquePtr<AnimationCurveEditorCurve>& curve : curves_) {
        if (auto added = rows.TryPushBack({.number = curve->Number(),
                                           .name = curve->Name().Clone(),
                                           .color = curve->Color(),
                                           .isSelected = curve->shown != ui::CurveId::None});
            !added) {
            return added;
        }
    }

    return list_->SetRows(Move(rows));
}

void AnimationCurveEditorPanel::ShowHint() noexcept {
    hint_->SetVisibility(view_->CurveCount() == 0 ? ui::Visibility::HitTestInvisible
                                                  : ui::Visibility::Collapsed);
}

bool AnimationCurveEditorPanel::IsHintShown() const noexcept {
    return hint_ && hint_->GetVisibility() != ui::Visibility::Collapsed;
}

// ---- 에셋에 맞추기 ----

void AnimationCurveEditorPanel::Update() noexcept {
    if (!isReleased_ && !isEditing_ && root_) {
        animation_curve_editor_panel::Warn(Sync(), "curves");
    }
}

LinearColor AnimationCurveEditorPanel::Background() const noexcept {
    const ui::Application* const app = ui::Application::Find(*root_);
    const ui::ThemeColors& theme = app != nullptr ? app->Theme() : ui::DefaultThemeColors();
    return theme.Get(ui::ThemeSlot::Recessed);
}

Result<void> AnimationCurveEditorPanel::Sync() noexcept {
    const uint64 revision = args_.editing->Revision();
    const bool canEdit = args_.editing->CanEdit();
    // 커브의 색은 테마의 바탕을 따른다.
    const LinearColor background = Background();
    if (synced_ == Optional<uint64>(revision) && canEdit == canEdit_ && background == background_) {
        return Result<void>::Success();
    }

    synced_.Reset();
    canEdit_ = canEdit;
    background_ = background;
    auto done = view_->SetKeyTimeLimit(Interval<double>(0.0, args_.editing->Length()));
    if (!done) {
        return done;
    }

    const auto changed = SyncCurves(args_.editing->Draft());
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    // 화면이 다음 프레임까지 앞의 키로 답하지 않게 한다.
    view_->Refresh();
    if (changed.Value()) {
        view_->InvalidatePaint();
        done = RefreshList();
        ShowHint();
    }

    if (done) {
        synced_ = revision;
    }

    return done;
}

Result<bool> AnimationCurveEditorPanel::SyncCurves(const AnimationCurveDraft& draft) noexcept {
    using namespace animation_curve_editor_panel;
    const ui::Application* const app = ui::Application::Find(*root_);
    const ui::ThemeColors& theme = app != nullptr ? app->Theme() : ui::DefaultThemeColors();
    bool isChanged = false;
    for (usize at = curves_.Size(); at-- > 0;) {
        AnimationCurveEditorCurve& curve = *curves_[at];
        const Optional<uint32> index = args_.editing->FindCurve(curve.Number());
        const SharedPtr<const ClipCurve> value =
            index ? draft.Curve(*index) : SharedPtr<const ClipCurve>();
        if (!value || value->metadata) {
            SetShown(curve, false);
            (void)curves_.TryRemoveAt(at);
            isChanged = true;
            continue;
        }

        if (auto set = curve.SetValue(value); !set) {
            return Result<bool>::Failure(set.Error());
        }

        Text name = args_.editing->NameText(value->name);
        const LinearColor color = AnimationCurveColor(name.SourcePattern(), theme);
        isChanged |= curve.SetLook(Move(name),
                                   value->disabled ? ui::WithAlpha(color, DisabledOpacity) : color);
        curve.SetReadOnly(!canEdit_);
    }

    return Result<bool>::Success(isChanged);
}

// ---- 고치기 ----

void AnimationCurveEditorPanel::BeginEdit(const Text& label) noexcept {
    if (args_.editing == nullptr) {
        return;
    }

    if (auto resolved = view_->ResolveDisplayText(label, title_); !resolved) {
        // 이름 없이도 편집은 기록한다.
        animation_curve_editor_panel::Warn(resolved, "undo title");
        title_.Clear();
    }

    for (const UniquePtr<AnimationCurveEditorCurve>& curve : curves_) {
        curve->isEdited = false;
    }

    isEditing_ = true;
    hasFailed_ = false;
    // 에셋의 값을 읽지 못한 사본을 쓰면 에셋의 키를 덮는다. 다음 프레임에 다시 읽는다.
    isBlocked_ = !synced_ || !args_.editing->BeginEdit();
}

Result<void> AnimationCurveEditorPanel::Preview() noexcept {
    // Preview는 에셋의 값에서 다시 시작한다. 이 묶음에서 바뀐 것을 모두 쓴다.
    return args_.editing->Preview(
        title_.View(),
        AnimationCurveEdit::CreateLambda([this](AnimationCurveDraft& draft) noexcept {
            for (const UniquePtr<AnimationCurveEditorCurve>& curve : curves_) {
                if (!curve->isEdited) {
                    continue;
                }

                const Optional<uint32> index = args_.editing->FindStoredCurve(curve->Number());
                auto set = index ? draft.SetCurve(*index, curve->Copy())
                                 : Result<void>::Failure(ErrorCode::NotFound);
                if (!set) {
                    return set;
                }
            }

            return Result<void>::Success();
        }));
}

void AnimationCurveEditorPanel::EndEdit(bool applied) noexcept {
    using namespace animation_curve_editor_panel;
    if (!isEditing_) {
        return;
    }

    // 쓰지 못한 알림이 창을 닫아 이 객체를 놓을 수 있다.
    const SharedPtr<AnimationCurveEditorPanel> self = SharedFromThis();
    if (!isBlocked_) {
        if (applied && hasFailed_) {
            // 끄는 동안의 실패가 지나갔을 수 있다. 다시 실패하면 쓰지 않는다.
            const auto shown = Preview();
            Warn(shown, "edited keys");
            hasFailed_ = !shown;
        }

        args_.editing->EndEdit(applied && !hasFailed_);
    }

    isEditing_ = false;
    isBlocked_ = false;
    if (isReleased_) {
        return;
    }

    // 쓰지 못했거나 막힌 사본은 에셋의 값으로 돌아온다.
    synced_.Reset();
    Warn(Sync(), "curves");
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
