#include <EditorViewport/PreviewSceneSettings.h>

#include "../EditorViewportLog.h"
#include "PreviewProfileEdits.h"
#include "PreviewProfileLayout.h"
#include "PreviewSceneSettingsSetup.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <Inspector/InspectorView.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 글과 도움말이다(UE SAdvancedPreviewDetailsTab과 같다).
constexpr TextLiteral PreviewProfileComboTip =
    Loc("EditorViewport.PreviewSettings.ProfileToolTip",
        "Allows for switching between scene environment and lighting profiles.");
constexpr TextLiteral PreviewAddProfileText =
    Loc("EditorViewport.PreviewSettings.Add", "Add Profile");
constexpr TextLiteral PreviewAddProfileTip =
    Loc("EditorViewport.PreviewSettings.AddToolTip", "Adds a new profile.");
constexpr TextLiteral PreviewCloneProfileText =
    Loc("EditorViewport.PreviewSettings.Clone", "Clone Profile");
constexpr TextLiteral PreviewCloneProfileTip =
    Loc("EditorViewport.PreviewSettings.CloneToolTip", "Clones this profile into a new profile.");
constexpr TextLiteral PreviewRemoveProfileText =
    Loc("EditorViewport.PreviewSettings.Remove", "Remove Profile");
constexpr TextLiteral PreviewRemoveProfileTip =
    Loc("EditorViewport.PreviewSettings.RemoveToolTip", "Removes the currently selected profile.");
constexpr TextLiteral PreviewRemoveConfirmText =
    Loc("EditorViewport.PreviewSettings.RemoveConfirm",
        "Do you want to remove this profile ?\n{Profile}");
// 이름이 빈 프로필과 안내 글이다.
constexpr TextLiteral PreviewUnnamedProfileText =
    Loc("EditorViewport.PreviewSettings.Unnamed", "Profile {Number}");
constexpr TextLiteral PreviewSettingsUnavailableText =
    Loc("EditorViewport.PreviewSettings.Unavailable",
        "Preview scene settings are not available in this run");
constexpr TextLiteral PreviewSettingsEmptyText =
    Loc("EditorViewport.PreviewSettings.Empty", "Add a profile to change the preview scene.");

// Inspector 보기 식별자다(펼침·열 폭 저장 키).
constexpr StringView PreviewSettingsViewId = "PreviewSceneSettings";
// UE 여백이다(줄 2,1 · 칸 2).
constexpr float PreviewRowMargin = 2.0f;
constexpr float PreviewRowCrossMargin = 1.0f;
constexpr float PreviewCellMargin = 2.0f;
constexpr float PreviewMessageMargin = 8.0f;
constexpr Vec2 PreviewToolIconSize{16.0f, 16.0f};

// 줄 안의 칸 하나다.
ui::StackSlot PreviewRowCell(ui::StackSlot slot) noexcept {
    slot.before = PreviewCellMargin;
    slot.after = PreviewCellMargin;
    slot.crossBefore = PreviewCellMargin;
    slot.crossAfter = PreviewCellMargin;
    return slot;
}

// 위아래로 쌓는 줄 하나다.
ui::StackSlot PreviewStackRow(ui::StackSlot slot) noexcept {
    slot.before = PreviewRowCrossMargin;
    slot.after = PreviewRowCrossMargin;
    slot.crossBefore = PreviewRowMargin;
    slot.crossAfter = PreviewRowMargin;
    return slot;
}

} // namespace

PreviewSceneSettings::PreviewSceneSettings(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                           ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      names_(allocator), askedNames_(allocator) {
}

PreviewSceneSettings::~PreviewSceneSettings() noexcept {
    Release();
}

Result<void> PreviewSceneSettings::Initialize(PreviewSceneSettingsSetup&& setup) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    initialized_ = true;
    if (!setup.editing || setup.editors == nullptr) {
        return BuildMessage();
    }

    editing_ = Move(setup.editing);
    scene_ = Move(setup.scene);
    Result<void> built = BuildParts(setup);
    if (built) {
        auto commands = editing_->MakeUndoCommands(setup.commands);
        if (commands) {
            commands_ = Move(commands.Value());
        } else {
            built = Result<void>::Failure(commands.Error());
        }
    }

    if (!built) {
        Release();
        return built;
    }

    Refresh();
    return Result<void>::Success();
}

Result<void> PreviewSceneSettings::BuildMessage() noexcept {
    auto label = ui::MakePlainLabel(allocator_, shaper_, Text(PreviewSettingsUnavailableText),
                                    ui::NormalFontSize);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!label || !stack) {
        return Result<void>::Failure(!label ? label.Error() : stack.Error());
    }

    if (auto placed =
            stack.Value()->TryAddSlot(label.Value(), {.before = PreviewMessageMargin,
                                                      .crossBefore = PreviewMessageMargin,
                                                      .crossAfter = PreviewMessageMargin});
        !placed) {
        return placed;
    }

    content_ = SharedPtr<ui::Element>(stack.Value());
    return TryAddChild(content_);
}

Result<void> PreviewSceneSettings::BuildParts(const PreviewSceneSettingsSetup& setup) noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto inspector = SharedPtr<InspectorView>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto layout = UniquePtr<PreviewProfileLayout>::TryMake(allocator_, allocator_, *editing_);
    if (!stack || !row || !inspector || !layout) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    layout_ = Move(layout.Value());
    if (auto ready = inspector.Value()->Initialize({.editors = setup.editors,
                                                    .viewId = PreviewSettingsViewId,
                                                    .layouts = setup.layouts,
                                                    .editGate = &editing_->EditGate(),
                                                    .instanceLayouts = layout_->Layouts()});
        !ready) {
        return ready;
    }

    inspector_ = inspector.Value();
    if (auto built = BuildToolRow(*row.Value()); !built) {
        return built;
    }

    if (auto placed = stack.Value()->TryAddSlot(row.Value(), PreviewStackRow({})); !placed) {
        return placed;
    }

    if (auto placed = stack.Value()->TryAddSlot(inspector_, PreviewStackRow(ui::Fill(1)));
        !placed) {
        return placed;
    }

    content_ = SharedPtr<ui::Element>(stack.Value());
    return TryAddChild(content_);
}

Result<void> PreviewSceneSettings::BuildToolRow(ui::HorizontalStack& row) noexcept {
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    if (!combo) {
        return Result<void>::Failure(combo.Error());
    }

    PreviewSceneSettings* self = this;
    if (auto ready = combo.Value()->Initialize(
            {.onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
                 [self](int32 index, StringView, ui::SelectionCause) noexcept {
                     self->OnProfileChosen(index);
                 }),
             .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(
                 [self](usize index) noexcept { return self->ProfileLabel(index); })});
        !ready) {
        return ready;
    }

    if (auto tipped =
            ui::SetTextToolTip(*combo.Value(), allocator_, shaper_, Text(PreviewProfileComboTip));
        !tipped) {
        return tipped;
    }

    if (auto placed = row.TryAddSlot(combo.Value(), PreviewRowCell(ui::Fill(1))); !placed) {
        return placed;
    }

    // 단추는 아이콘이다. UE는 글 단추 셋이라 좁은 탭에서 콤보가 사라지고 끝 단추가 잘린다. 이름은
    // 접근성에, 하는 일은 툴팁에 있다.
    auto add = AddToolButton(row, ui::icons::Plus, Text(PreviewAddProfileText),
                             Text(PreviewAddProfileTip), &PreviewSceneSettings::AddProfile);
    if (!add) {
        return Result<void>::Failure(add.Error());
    }

    auto clone = AddToolButton(row, ui::icons::Copy, Text(PreviewCloneProfileText),
                               Text(PreviewCloneProfileTip), &PreviewSceneSettings::CloneProfile);
    if (!clone) {
        return Result<void>::Failure(clone.Error());
    }

    auto remove =
        AddToolButton(row, ui::icons::Delete, Text(PreviewRemoveProfileText),
                      Text(PreviewRemoveProfileTip), &PreviewSceneSettings::RequestRemoveProfile);
    if (!remove) {
        return Result<void>::Failure(remove.Error());
    }

    combo_ = combo.Value();
    add_ = add.Value();
    clone_ = clone.Value();
    remove_ = remove.Value();
    return Result<void>::Success();
}

Result<SharedPtr<ui::Button>>
PreviewSceneSettings::AddToolButton(ui::HorizontalStack& row, ui::VectorImageKey icon,
                                    const Text& name, const Text& toolTip,
                                    Result<void> (PreviewSceneSettings::*run)() noexcept) noexcept {
    using Made = Result<SharedPtr<ui::Button>>;
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto image = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!button || !image) {
        return Made::Failure(!button ? button.Error() : image.Error());
    }

    image.Value()->SetDesiredSize(PreviewToolIconSize);
    image.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    Result<void> ready =
        image.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(icon, PreviewToolIconSize));
    PreviewSceneSettings* self = this;
    if (ready) {
        ready = button.Value()->Construct({.content = image.Value(),
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           // 실패는 동작이 로그로 남긴다.
                                           .onClicked = Delegate<void()>::CreateLambda(
                                               [self, run]() noexcept { (void)(self->*run)(); })});
    }

    if (ready) {
        ready = button.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (ready) {
        ready = button.Value()->SetAccessibility(name, {}, ui::AccessibleBehavior::Custom,
                                                 ui::AccessibleBehavior::Auto, false);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*button.Value(), allocator_, shaper_, toolTip);
    }

    if (ready) {
        ready = row.TryAddSlot(button.Value(), PreviewRowCell({}));
    }

    return ready ? Made::Success(button.Value()) : Made::Failure(ready.Error());
}

void PreviewSceneSettings::Release() noexcept {
    // 답 콜백이 놓인 요소를 부르지 않게 열린 물음부터 닫는다.
    if (dialog_ && dialog_->IsOpen()) {
        (void)dialog_->Close();
    }

    dialog_.Reset();
    frameTimer_.Reset();
    if (inspector_) {
        (void)inspector_->SetTargets({});
    }

    // 명령 목록은 편집 창구를 가리킨다.
    commands_.Reset();
    editing_ = nullptr;
    scene_.Unbind();
    writable_ = false;
    UpdateEnabled();
}

void PreviewSceneSettings::Refresh() noexcept {
    if (!editing_ || !inspector_) {
        return;
    }

    editing_->Flush();
    const uint64 revision = editing_->Document().Revision();
    const bool writable = editing_->CanWrite();
    if (!stale_ && !followingDrag_ && revision == seenRevision_ && writable == writable_) {
        return;
    }

    // 실패한 채로 두면 같은 오류가 프레임마다 남는다. 다음 변경에서 다시 한다.
    stale_ = false;
    seenRevision_ = revision;
    // 행의 편집 명령은 쓸 수 있을 때만 준다. 바뀌면 행을 다시 잇는다.
    showingRows_ = showingRows_ && writable == writable_;
    writable_ = writable;
    const auto* settings = static_cast<const AssetPreviewSettings*>(editing_->Value());
    if (settings == nullptr) {
        return;
    }

    FollowDrag(*settings);
    if (auto shown = ShowProfiles(*settings); !shown) {
        Log::Warning(LogEditorViewport, "The preview profiles could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    UpdateEnabled();
}

void PreviewSceneSettings::FollowDrag(const AssetPreviewSettings& settings) noexcept {
    // 문서는 설정 화면·다른 창의 탭과 함께 쓴다. 이 탭의 행을 끌 때만 따라간다.
    const bool dragging = inspector_->IsDragging();
    if (!dragging && !followingDrag_) {
        return;
    }

    followingDrag_ = dragging;
    EditorPreviewScene* scene = scene_.IsBound() ? scene_.Execute() : nullptr;
    const AssetPreviewProfile* profile = SelectedPreviewProfile(&settings);
    if (scene == nullptr || profile == nullptr) {
        return;
    }

    if (auto applied = scene->ApplyProfile(*profile); !applied) {
        Log::Warning(LogEditorViewport, "The preview profile could not be applied ({Error})",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> PreviewSceneSettings::ShowProfiles(const AssetPreviewSettings& settings) noexcept {
    const usize count = settings.profiles.Size();
    const bool inRange =
        settings.selectedProfile >= 0 && static_cast<usize>(settings.selectedProfile) < count;
    // 범위 밖이면 미리보기가 쓰는 첫 프로필이다(SelectedPreviewProfile과 같다).
    const int32 selected = count == 0 ? -1 : (inRange ? settings.selectedProfile : 0);
    bool renamed = names_.Size() != count;
    for (usize index = 0; !renamed && index < count; ++index) {
        renamed = names_[index].View() != settings.profiles[index].name.View();
    }

    syncing_ = true;
    ROCKS_ON_SCOPE_EXIT {
        syncing_ = false;
    };
    if (renamed) {
        Array<String> names(allocator_);
        Array<StringView> options(allocator_);
        for (const AssetPreviewProfile& profile : settings.profiles) {
            String name(allocator_);
            if (auto stored = name.TryAssign(profile.name.View()); !stored) {
                return stored;
            }

            if (auto stored = names.TryPushBack(Move(name)); !stored) {
                return stored;
            }
        }

        for (const String& name : names) {
            if (auto stored = options.TryPushBack(name.View()); !stored) {
                return stored;
            }
        }

        // 비운 뒤 다시 넣는다. 콤보는 글자로 자리를 찾으므로 같은 이름이 둘이면 다른 프로필을
        // 가리킬 수 있다.
        if (auto cleared = combo_->SetOptions({}); !cleared) {
            return cleared;
        }

        names_ = Move(names);
        if (auto set = combo_->SetOptions(options.View()); !set) {
            return set;
        }
    }

    if (combo_->SelectedIndex() != selected) {
        if (auto chosen = combo_->Select(selected); !chosen) {
            return chosen;
        }
    }

    selected_ = selected;
    return ShowSelected();
}

Result<void> PreviewSceneSettings::ShowSelected() noexcept {
    if (selected_ < 0) {
        showingRows_ = false;
        return inspector_->ShowMessage(Text(PreviewSettingsEmptyText));
    }

    layout_->NoteProfile(static_cast<usize>(selected_));
    if (showingRows_) {
        return Result<void>::Success();
    }

    const ObjectHandle objects[] = {editing_->Object()};
    auto shown = inspector_->SetTargets({.document = &editing_->Document(),
                                         .commands = writable_ ? &editing_->Commands() : nullptr,
                                         .objects = objects});
    showingRows_ = static_cast<bool>(shown);
    return shown;
}

void PreviewSceneSettings::UpdateEnabled() noexcept {
    if (!combo_) {
        return;
    }

    combo_->SetEnabled(writable_ && !names_.IsEmpty());
    add_->SetEnabled(writable_);
    clone_->SetEnabled(writable_ && !names_.IsEmpty());
    remove_->SetEnabled(writable_ && names_.Size() > 1);
}

Text PreviewSceneSettings::ProfileLabel(usize index) const noexcept {
    if (index < names_.Size() && !names_[index].IsEmpty()) {
        return Text::FromValue(names_[index].View());
    }

    return Text::Format(PreviewUnnamedProfileText, {{"Number", static_cast<uint64>(index + 1)}});
}

void PreviewSceneSettings::OnProfileChosen(int32 index) noexcept {
    if (syncing_ || !editing_ || index < 0) {
        return;
    }

    // 콤보 안에서 불리므로 콤보를 다시 짓지 않는다. 행은 다음 프레임에 따라온다.
    stale_ = true;
    PreviewProfileEdits edits(allocator_, *editing_);
    if (auto selected = edits.Select(static_cast<usize>(index)); !selected) {
        Log::Warning(LogEditorViewport, "The preview profile could not be selected ({Error})",
                     ErrorCodeName(selected.Error()));
    }
}

Result<void> PreviewSceneSettings::AddProfile() noexcept {
    if (!editing_) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    PreviewProfileEdits edits(allocator_, *editing_);
    auto added = edits.Add();
    if (!added) {
        Log::Warning(LogEditorViewport, "A preview profile could not be added ({Error})",
                     ErrorCodeName(added.Error()));
    }

    Refresh();
    return added;
}

Result<void> PreviewSceneSettings::CloneProfile() noexcept {
    Refresh();
    if (!editing_ || selected_ < 0) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    PreviewProfileEdits edits(allocator_, *editing_);
    auto cloned = edits.Clone(static_cast<usize>(selected_));
    if (!cloned) {
        Log::Warning(LogEditorViewport, "The preview profile could not be cloned ({Error})",
                     ErrorCodeName(cloned.Error()));
    }

    Refresh();
    return cloned;
}

Result<void> PreviewSceneSettings::RequestRemoveProfile() noexcept {
    const auto ask = [this]() noexcept -> Result<void> {
        Refresh();
        if (!editing_ || !writable_ || names_.Size() <= 1 || selected_ < 0) {
            return Result<void>::Failure(ErrorCode::PermissionDenied);
        }

        if (dialog_ && dialog_->IsOpen()) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        const usize index = static_cast<usize>(selected_);
        Array<String> asked(allocator_);
        for (const String& shown : names_) {
            String name(allocator_);
            if (auto stored = name.TryAssign(shown.View()); !stored) {
                return stored;
            }

            if (auto stored = asked.TryPushBack(Move(name)); !stored) {
                return stored;
            }
        }

        auto dialog =
            SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, shaper_, platform_);
        if (!dialog) {
            return Result<void>::Failure(dialog.Error());
        }

        if (auto ready = dialog.Value()->Initialize(
                {.type = ui::AppMessageType::YesNo,
                 .message =
                     Text::Format(PreviewRemoveConfirmText, {{"Profile", ProfileLabel(index)}})});
            !ready) {
            return ready;
        }

        PreviewSceneSettings* self = this;
        if (auto shown = dialog.Value()->Show(*remove_,
                                              ui::MessageDialog::ResultCallback::CreateLambda(
                                                  [self, index](ui::AppReturnType result) noexcept {
                                                      if (result == ui::AppReturnType::Yes) {
                                                          self->RemoveAsked(index);
                                                      }
                                                  }));
            !shown) {
            return shown;
        }

        askedNames_ = Move(asked);
        dialog_ = dialog.Value();
        return Result<void>::Success();
    };

    auto asked = ask();
    if (!asked) {
        Log::Warning(LogEditorViewport, "The preview profile removal could not be asked ({Error})",
                     ErrorCodeName(asked.Error()));
    }

    return asked;
}

bool PreviewSceneSettings::NamesMatch(Span<const String> names) const noexcept {
    if (names.Size() != names_.Size()) {
        return false;
    }

    for (usize index = 0; index < names.Size(); ++index) {
        if (names[index].View() != names_[index].View()) {
            return false;
        }
    }

    return true;
}

void PreviewSceneSettings::RemoveAsked(usize index) noexcept {
    Refresh();
    if (!editing_) {
        return;
    }

    if (selected_ != static_cast<int32>(index) || !NamesMatch(askedNames_.View())) {
        Log::Warning(LogEditorViewport,
                     "The preview profile was not removed because the profiles changed while the "
                     "question was open");
        return;
    }

    PreviewProfileEdits edits(allocator_, *editing_);
    if (auto removed = edits.Remove(index); !removed) {
        Log::Warning(LogEditorViewport, "The preview profile could not be removed ({Error})",
                     ErrorCodeName(removed.Error()));
    }

    Refresh();
}

void PreviewSceneSettings::StartFrameWork() noexcept {
    if (frameTimer_ || !editing_) {
        return;
    }

    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (app == nullptr || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { Refresh(); }));
    if (!timer) {
        Log::Warning(LogEditorViewport,
                     "The preview scene settings frame work could not start ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    frameTimer_ = Move(timer.Value());
}

Vec2 PreviewSceneSettings::ComputeDesiredSize(float) const noexcept {
    return content_ ? content_->GetDesiredSize() : Vec2{};
}

Result<void> PreviewSceneSettings::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    StartFrameWork();
    return content_ ? content_->ArrangeIfNeeded(
                          geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                    : Result<void>::Success();
}

ui::KeyReply PreviewSceneSettings::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 설정 기록의 Undo·Redo가 창의 에셋 기록보다 먼저다(글자 상자는 그보다 먼저 받는다).
    if (key.input.type == input::InputEventType::KeyDown && commands_ &&
        commands_->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

} // namespace rocks::editor
