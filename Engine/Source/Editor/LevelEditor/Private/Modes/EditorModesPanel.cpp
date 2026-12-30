// Modes 패널의 내용(Docs/Design/RocksStrata 51.7절).
#include "EditorModesPanel.h"

#include "../LevelEditorLog.h"
#include "../LevelEditorTryoutKeys.h"
#include "../Selection/LevelSelectionDelete.h"
#include "../Selection/LevelSelectionDuplicate.h"
#include "../Viewport/LevelViewportTracker.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <EditorViewport/Modes/EditorModeCall.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ModesPanelNoSettings =
    Loc("LevelEditor.Modes.NoSettings", "This mode has no settings.");
constexpr TextLiteral ModesPanelFailed =
    Loc("LevelEditor.Modes.PanelFailed", "The settings of this mode could not be shown: {Reason}");
constexpr Vec4 ModesPanelMessagePadding{8, 8, 8, 8};

} // namespace

EditorModesPanel::EditorModesPanel(const PanelContext& context, const Args& args) noexcept
    : ui::Element(context.allocator), context_(context), args_(args), deletion_(context.allocator) {
}

EditorModesPanel::~EditorModesPanel() noexcept {
    if (isListening_) {
        args_.modes->RemoveListener(*this);
    }
}

Result<void> EditorModesPanel::Initialize() noexcept {
    if (args_.modes == nullptr || !context_.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (isListening_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Result<void> made = BuildCommands();
    if (made) {
        made = args_.modes->AddListener(*this);
        isListening_ = made.IsOk();
    }

    if (made) {
        Refresh();
    }

    return made;
}

Result<void> EditorModesPanel::BuildCommands() noexcept {
    const ui::CommandSet* generic =
        context_.commands != nullptr ? context_.commands->FindSet(GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        Log::Warning(LogLevelEditor, "The Modes panel has no Generic command set; Delete and the "
                                     "other edit commands are unavailable");
        return Result<void>::Success();
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(context_.allocator, context_.allocator,
                                                    *generic, context_.commands->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    edits_.Initialize(
        {.owner = this,
         .modes = args_.modes,
         .tryout = context_.tryout,
         .isDraggingGizmo = Delegate<bool()>::CreateLambda([this]() noexcept {
             return args_.tracker != nullptr && args_.tracker->IsDraggingGizmo();
         }),
         .canDelete = Delegate<bool()>::CreateLambda([this]() noexcept {
             return context_.levels != nullptr &&
                    CanDeleteLevelSelection(context_.allocator, *context_.levels, context_.tryout);
         }),
         .deleteSelection = Delegate<void()>::CreateLambda([this]() noexcept {
             deletion_.Run({.source = *context_.levels, .from = *this, .shaper = context_.shaper});
         }),
         .canDuplicate = Delegate<bool()>::CreateLambda([this]() noexcept {
             return context_.levels != nullptr &&
                    CanDuplicateLevelSelection(context_.allocator, *context_.levels,
                                               context_.tryout);
         }),
         .duplicateSelection = Delegate<void()>::CreateLambda([this]() noexcept {
             DuplicateLevelSelection(context_.allocator, *context_.levels, args_.tracker,
                                     context_.notifications);
         })});
    Result<void> mapped = edits_.Map(*list.Value(), *generic);
    if (mapped) {
        editCommands_ = Move(list.Value());
    }

    return mapped;
}

// --- 화면 바꾸기

void EditorModesPanel::OnModesChanged(EditorModeManager&) noexcept {
    // 놓인 모드의 화면일 수 있다. 그 모듈의 코드가 곧 내려가므로 다음 프레임을 기다리지 않는다.
    if (isPending_) {
        DropContent();
    }
}

void EditorModesPanel::OnActiveModeChanged(EditorModeManager&, StringView) noexcept {
    Schedule();
}

void EditorModesPanel::Schedule() noexcept {
    isPending_ = true;
    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    const SharedPtr<ui::Application*> timerApp = frameTimerApp_.Lock();
    if ((frameTimer_ && timerApp && *timerApp == app) || app == nullptr || !self) {
        // 화면에 붙지 않았으면 붙은 뒤의 배치나 FlushPending이 바꾼다.
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { FlushPending(); }));
    if (!timer) {
        Log::Warning(LogLevelEditor, "The Modes panel could not schedule its update ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    frameTimer_ = Move(timer.Value());
    // 실패하면 다음 Schedule이 타이머를 새로 건다.
    auto context = app->WeakContext();
    frameTimerApp_ = context ? Move(context.Value()) : WeakPtr<ui::Application*>();
}

void EditorModesPanel::FlushPending() noexcept {
    // 타이머 콜백 안에서 토큰을 놓아도 된다.
    frameTimer_.Reset();
    if (isPending_) {
        Refresh();
    }
}

void EditorModesPanel::DropContent() noexcept {
    if (content_) {
        (void)RemoveChild(*content_);
    }

    message_.Reset();
    content_.Reset();
}

void EditorModesPanel::Refresh() noexcept {
    isPending_ = false;
    DropContent();
    Result<void> shown = Result<void>::Success();
    {
        EditorModeCall call(*args_.modes);
        EditorMode* mode = call.Mode();
        if (mode == nullptr || !mode->HasPanel()) {
            shown = ShowMessage(Text(ModesPanelNoSettings));
        } else {
            auto made = mode->MakePanel(context_);
            const ErrorCode error = !made           ? made.Error()
                                    : !made.Value() ? ErrorCode::InvalidArgument
                                                    : ErrorCode::None;
            if (error == ErrorCode::None) {
                shown = ShowContent(made.Value());
            } else {
                Log::Error(LogLevelEditor,
                           "The panel of the editor mode '{Mode}' could not be made ({Error})",
                           args_.modes->ActiveId(), ErrorCodeName(error));
                shown = ShowMessage(
                    ModesPanelFailed.Format({{"Reason", Text::FromValue(ErrorCodeName(error))}}));
            }
        }
    }

    if (!shown) {
        Log::Error(LogLevelEditor, "The Modes panel could not show its content ({Error})",
                   ErrorCodeName(shown.Error()));
        DropContent();
    }
}

Result<void> EditorModesPanel::ShowContent(const SharedPtr<ui::Element>& content) noexcept {
    auto added = TryAddChild(content);
    if (added) {
        content_ = content;
    }

    return added;
}

Result<void> EditorModesPanel::ShowMessage(const Text& text) noexcept {
    auto label = ui::MakePlainLabel(context_.allocator, context_.shaper, text, ui::NormalFontSize);
    auto frame = SharedPtr<ui::Frame>::TryMake(context_.allocator, context_.allocator);
    if (!label || !frame) {
        return Result<void>::Failure(!label ? label.Error() : frame.Error());
    }

    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    Result<void> built = label.Value()->SetLayoutOptions(0, text::TextAlignment::Center, true);
    if (built) {
        // 여백용 Frame은 바탕을 그리지 않는다(Frame 기본 brush는 흰 상자다).
        built = frame.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = frame.Value()->SetPadding(ModesPanelMessagePadding);
    }

    if (built) {
        built = frame.Value()->TryAddChild(label.Value());
    }

    if (built) {
        built = ShowContent(frame.Value());
    }

    if (built) {
        message_ = label.Value();
    }

    return built;
}

Vec2 EditorModesPanel::ComputeDesiredSize(float) const noexcept {
    return content_ ? content_->SlotDesiredSize() : Vec2{};
}

Result<void> EditorModesPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (isPending_) {
        // 숨은 동안 모드가 바뀌었다. 배치 안에서는 요소를 바꾸지 않고 다음 프레임에 바꾼다.
        Schedule();
    }

    return content_ ? content_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}))
                    : Result<void>::Success();
}

// --- 키

bool EditorModesPanel::ProcessModeCommand(const ui::KeyChord& chord, bool repeat) noexcept {
    // gizmo를 끄는 동안 편집하면 그 Transaction에 섞인다(51.5절).
    if (args_.tracker != nullptr && args_.tracker->IsDraggingGizmo()) {
        return false;
    }

    // 명령이 모드를 바꾸면 이 패널이 닫힐 수 있다. 그 뒤에는 멤버를 쓰지 않는다.
    EditorModeManager& modes = *args_.modes;
    bool taken = false;
    {
        EditorModeCall call(modes);
        const SharedPtr<const ui::CommandList> commands =
            call.Mode() != nullptr ? call.Mode()->Commands() : SharedPtr<const ui::CommandList>{};
        taken = commands && commands->Process(chord, repeat);
    }

    if (taken) {
        modes.RequestUpdate();
    }

    return taken;
}

ui::KeyReply EditorModesPanel::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // Tryout 중 Tryout 키(Escape 등)는 창 목록이 받는다.
    if (key.input.type == input::InputEventType::KeyDown &&
        !LevelEditorYieldsToTryout(context_.tryout, context_.commands, key.chord) &&
        (ProcessModeCommand(key.chord, key.input.repeat) ||
         (editCommands_ && editCommands_->Process(key.chord, key.input.repeat)) ||
         (args_.tracker != nullptr &&
          args_.tracker->ProcessForwardedKey(key.chord, key.input.repeat)))) {
        return ui::KeyReply::Handled();
    }

    return ui::Element::OnKeyEvent(key);
}

} // namespace rocks::editor
