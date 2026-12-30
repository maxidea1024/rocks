#include "ClothPaintPanel.h"

#include "../../EditorMeshLog.h"
#include "../ClothingState.h"
#include "ClothPaintLayout.h"
#include "ClothPaintMode.h"
#include "ClothPaintPanelSetup.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Inspector/InspectorView.h>
#include <Localization/Loc.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ClothPaintUnavailableText =
    Loc("MeshEditor.ClothPaint.Unavailable", "Cloth paint settings are not available in this run");
// Inspector 보기 식별자다(펼침·열 폭 저장 키).
constexpr StringView ClothPaintViewId = "ClothPaintSettings";
constexpr float ClothPaintMessageMargin = 8.0f;

} // namespace

ClothPaintPanel::ClothPaintPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                 ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform) {
}

ClothPaintPanel::~ClothPaintPanel() noexcept {
    Release();
}

Result<void> ClothPaintPanel::Initialize(ClothPaintPanelSetup&& setup) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !setup.state || setup.mode == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    initialized_ = true;
    mode_ = setup.mode;
    if (!setup.editing || setup.editors == nullptr) {
        return BuildMessage();
    }

    editing_ = Move(setup.editing);
    if (auto built = BuildDetails(setup); !built) {
        Release();
        return built;
    }

    Refresh();
    return Result<void>::Success();
}

Result<void> ClothPaintPanel::BuildMessage() noexcept {
    auto label = ui::MakePlainLabel(allocator_, shaper_, Text(ClothPaintUnavailableText),
                                    ui::NormalFontSize);
    auto stack =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!label || !stack) {
        return Result<void>::Failure(!label ? label.Error() : stack.Error());
    }

    if (auto placed =
            stack.Value()->TryAddSlot(label.Value(), {.before = ClothPaintMessageMargin,
                                                      .crossBefore = ClothPaintMessageMargin,
                                                      .crossAfter = ClothPaintMessageMargin});
        !placed) {
        return placed;
    }

    content_ = SharedPtr<ui::Element>(stack.Value());
    return TryAddChild(content_);
}

Result<void> ClothPaintPanel::BuildDetails(ClothPaintPanelSetup& setup) noexcept {
    auto inspector = SharedPtr<InspectorView>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto layout =
        UniquePtr<ClothPaintLayout>::TryMake(allocator_, *editing_, Move(setup.state), *mode_);
    if (!inspector || !layout) {
        return Result<void>::Failure(!inspector ? inspector.Error() : layout.Error());
    }

    layout_ = Move(layout.Value());
    if (auto ready = inspector.Value()->Initialize({.editors = setup.editors,
                                                    .viewId = ClothPaintViewId,
                                                    .layouts = setup.layouts,
                                                    .editGate = &editing_->EditGate(),
                                                    .instanceLayouts = layout_->Layouts()});
        !ready) {
        return ready;
    }

    inspector_ = inspector.Value();
    content_ = SharedPtr<ui::Element>(inspector_);
    if (auto placed = TryAddChild(content_); !placed) {
        return placed;
    }

    auto commands = editing_->MakeUndoCommands(setup.commands);
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    return Result<void>::Success();
}

void ClothPaintPanel::Release() noexcept {
    frameTimer_.Reset();
    if (inspector_) {
        (void)inspector_->SetTargets({});
    }

    // 명령 목록은 편집 창구를 가리킨다.
    commands_.Reset();
    editing_ = nullptr;
    writable_ = false;
    showingRows_ = false;
}

void ClothPaintPanel::Sync() noexcept {
    if (!editing_) {
        return;
    }

    if (!mode_->IsActive()) {
        frameTimer_.Reset();
        return;
    }

    layout_->Sync();
}

void ClothPaintPanel::Refresh() noexcept {
    if (!editing_ || !inspector_) {
        return;
    }

    editing_->Flush();
    const bool writable = editing_->CanWrite();
    const uint64 revision = editing_->Document().Revision();
    if (writable == writable_ && (showingRows_ || revision == triedRevision_)) {
        return;
    }

    // 행의 편집 명령은 쓸 수 있을 때만 준다. 실패한 채로 두면 같은 오류가 프레임마다 남으므로 다음
    // 변경에서 다시 한다.
    writable_ = writable;
    triedRevision_ = revision;
    showingRows_ = false;
    const ObjectHandle objects[] = {editing_->Object()};
    if (auto shown = inspector_->SetTargets({.document = &editing_->Document(),
                                             .commands = writable ? &editing_->Commands() : nullptr,
                                             .objects = objects});
        !shown) {
        Log::Warning(LogEditorMesh, "The cloth paint settings could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
        return;
    }

    showingRows_ = true;
}

bool ClothPaintPanel::CanStepBrush() const noexcept {
    return editing_ && editing_->CanWrite();
}

void ClothPaintPanel::StepBrush(ClothBrushStep step) noexcept {
    if (!CanStepBrush()) {
        return;
    }

    if (auto stepped = StepClothBrush(allocator_, *editing_, step); !stepped) {
        Log::Warning(LogEditorMesh, "The paint brush could not be changed ({Error})",
                     ErrorCodeName(stepped.Error()));
    }
}

void ClothPaintPanel::StartFrameWork() noexcept {
    if (frameTimer_ || !editing_ || !mode_->IsActive()) {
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
        Log::Warning(LogEditorMesh, "The cloth paint settings frame work could not start ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    frameTimer_ = Move(timer.Value());
}

Vec2 ClothPaintPanel::ComputeDesiredSize(float) const noexcept {
    return content_ ? content_->GetDesiredSize() : Vec2{};
}

Result<void> ClothPaintPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    StartFrameWork();
    return content_ ? content_->ArrangeIfNeeded(
                          geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                    : Result<void>::Success();
}

ui::KeyReply ClothPaintPanel::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 설정 기록의 Undo·Redo가 창의 에셋 기록보다 먼저다(글자 상자는 그보다 먼저 받는다). 다만
    // 마지막 일이 "Smooth Mesh"면 메시를 고친 것이라 창의 기록으로 보낸다.
    const bool smoothedLast =
        editing_ && layout_ && layout_->SmoothedAt() == editing_->Document().Revision();
    if (key.input.type == input::InputEventType::KeyDown && commands_ && !smoothedLast &&
        commands_->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

} // namespace rocks::editor
