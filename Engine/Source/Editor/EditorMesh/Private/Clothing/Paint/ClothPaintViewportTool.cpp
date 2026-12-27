#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothPaintViewportTool.h"

#include "../ClothingPanel.h"
#include "../ClothingState.h"
#include "../ClothingTab.h"
#include "ClothPaintCommands.h"
#include "ClothPaintPanel.h"
#include "ClothPaintScene.h"

#include <Config/ConfigContext.h>
#include <Core/Move.h>
#include <EditorMesh/ClothPaintSettings.generated.h>
#include <EditorMesh/ClothPaintSettings.h>
#include <EditorMesh/MeshEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <UiCore/FrameTime.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

ClothPaintViewportTool::ClothPaintViewportTool(Allocator& allocator) noexcept
    : allocator_(allocator), painter_(allocator), found_(allocator) {
}

ClothPaintViewportTool::~ClothPaintViewportTool() noexcept {
    Release();
}

Result<void> ClothPaintViewportTool::Start(StartArgs&& args) noexcept {
    if (args_.viewport != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.clothing == nullptr || args.viewport == nullptr || !args.isActive.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    if (auto mapped = MapCommands(); !mapped) {
        commands_.Reset();
        args_ = {};
        return mapped;
    }

    args_.clothing->Paint().SetOnActiveChanged(
        Delegate<void()>::CreateRaw(this, &ClothPaintViewportTool::OnActiveChanged));
    return Result<void>::Success();
}

Result<void> ClothPaintViewportTool::MapCommands() noexcept {
    if (!args_.commandSet || args_.bindings == nullptr) {
        return Result<void>::Success();
    }

    auto made = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *args_.commandSet,
                                                    *args_.bindings);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    commands_ = Move(made.Value());
    for (const ClothBrushCommand& command : ClothBrushCommands()) {
        auto mapped = commands_->Map(
            command.id, {.execute = Delegate<void()>::CreateLambda(
                             [this, step = command.step]() noexcept { Panel()->StepBrush(step); }),
                         .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept {
                             const ClothPaintPanel* const panel = Panel();
                             return panel != nullptr && panel->CanStepBrush();
                         }),
                         .repeat = true});
        if (!mapped) {
            return mapped;
        }
    }

    return commands_->Map(
        SkeletalMeshApplyClothGradientCommand,
        {.execute = Delegate<void()>::CreateRaw(this, &ClothPaintViewportTool::ApplyGradient),
         .canExecute =
             Delegate<bool()>::CreateRaw(this, &ClothPaintViewportTool::CanApplyGradient)});
}

ClothPaintPanel* ClothPaintViewportTool::Panel() const noexcept {
    const ClothingPanel* const panel = args_.clothing->Panel();
    return panel != nullptr ? panel->PaintPanel() : nullptr;
}

void ClothPaintViewportTool::Release() noexcept {
    if (args_.viewport == nullptr) {
        return;
    }

    args_.clothing->Paint().SetOnActiveChanged({});
    // 닫히는 창의 문서에 쓰지 않게 획을 버린다. 누름을 잃었다는 알림은 그 뒤에 온다.
    painter_.Stop();
    state_ = nullptr;
    pointer_ = {};
    hoverValue_ = {};
    hidden_ = false;
    commands_.Reset();
    args_ = {};
}

void ClothPaintViewportTool::OnActiveChanged() noexcept {
    if (!args_.clothing->Paint().IsActive()) {
        // 획 중에 껐으면 거기까지 칠한 것을 남긴다. 켤 때마다 고른 Gradient 점이 없는 채로
        // 시작한다(UE도 끌 때 도구를 지운다).
        FinishStroke();
        painter_.Stop();
        state_ = nullptr;
        hoverValue_ = {};
        hidden_ = false;
    }

    // 켜진 동안은 그릴 때마다 다음 그리기를 청하므로 여기서 한 번 시작한다. 끌 때는 마지막 그림을
    // 지운다.
    args_.viewport->View().RequestRedraw();
}

bool ClothPaintViewportTool::Prepare() noexcept {
    if (args_.viewport == nullptr || !args_.isActive.Execute()) {
        return false;
    }

    ClothingState* state = args_.clothing->State();
    if (state != state_) {
        painter_.Stop();
        state_ = state;
        if (state != nullptr) {
            painter_.Start(*state);
        }
    }

    if (state == nullptr) {
        return false;
    }

    painter_.Sync(args_.clothing->Paint().Tool());
    return painter_.IsReady();
}

ClothPaintSettings ClothPaintViewportTool::Settings() const noexcept {
    const void* found = args_.settings != nullptr
                            ? args_.settings->FindSettings(GeneratedType<ClothPaintSettings>::Id())
                            : nullptr;
    return found != nullptr ? *static_cast<const ClothPaintSettings*>(found) : ClothPaintSettings{};
}

Optional<ClothPaintPointer> ClothPaintViewportTool::PointerRay() const noexcept {
    const EditorViewportView& view = args_.viewport->View();
    const auto projection =
        EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
    if (!pointer_.HasValue() || !projection.HasValue()) {
        return {};
    }

    const EditorViewportPointer& pointer = pointer_.Value();
    const Ray<double> ray = projection.Value().PixelToRay(pointer.pixel);
    return ClothPaintPointer{.origin = ray.origin,
                             .direction = ray.direction,
                             .viewPosition = ray.origin,
                             .erase = pointer.modifiers.shift,
                             .endPoints = pointer.modifiers.control};
}

Result<void> ClothPaintViewportTool::DrawElements(const render::ViewDesc& view,
                                                  SceneViewElements& out) noexcept {
    hoverValue_ = {};
    if (args_.viewport == nullptr || !args_.isActive.Execute()) {
        return Result<void>::Success();
    }

    // 값·설정·고르기가 언제 바뀌어도 따라가게 칠하기가 켜진 동안 계속 그린다(UE
    // SetRealtimeViewport). 고른 마스크가 없어도 그렇다.
    args_.viewport->View().RequestRedraw();
    if (!Prepare()) {
        return Result<void>::Success();
    }

    const ClothPaintSettings settings = Settings();
    const Optional<ClothPaintPointer> pointer = PointerRay();
    const bool points = pointer.HasValue() && IsPointerInside();
    // 흐름이 켜져 있으면 멈춰 있어도 그릴 때마다 한 번 칠한다(UE IMeshPaintEdMode::Render).
    if (!hidden_ && painter_.IsPainting() && settings.enableFlow && points) {
        painter_.ContinueStroke(settings, pointer.Value());
    }

    // 값 메시를 감춘 동안에도 값은 읽는다(UE).
    if (points) {
        hoverValue_ = painter_.ValueAt(settings, pointer.Value());
    }

    if (hidden_) {
        return Result<void>::Success();
    }

    return DrawClothPaintScene(painter_, settings, pointer, StrokeView(), view, found_, out);
}

ClothPaintStrokeView ClothPaintViewportTool::StrokeView() const noexcept {
    if (!painter_.IsPainting()) {
        return {};
    }

    return {.painting = true,
            .shrinks = pointer_.HasValue() && pointer_.Value().modifiers.control,
            .seconds = static_cast<float>(Now() - strokeStart_)};
}

bool ClothPaintViewportTool::IsPointerInside() const noexcept {
    if (!pointer_.HasValue()) {
        return false;
    }

    const Vec2d& pixel = pointer_.Value().pixel;
    const auto size = args_.viewport->View().PixelSize();
    return pixel.x >= 0.0 && pixel.y >= 0.0 && pixel.x < static_cast<double>(size.x) &&
           pixel.y < static_cast<double>(size.y);
}

double ClothPaintViewportTool::Now() const noexcept {
    const ui::Application* const app = ui::Application::Find(*args_.viewport);
    return app != nullptr ? app->GetFrameTime().current : 0.0;
}

Result<void> ClothPaintViewportTool::AppendHiddenSections(uint32 meshLod,
                                                          Array<uint32>& out) noexcept {
    if (hidden_ || !Prepare()) {
        return Result<void>::Success();
    }

    ClothingState& state = *args_.clothing->State();
    return state.Editing().AppendBoundSections(state.ClothIndex(), meshLod, out);
}

bool ClothPaintViewportTool::StopsCloth() const noexcept {
    return !hidden_ && args_.isActive.IsBound() && args_.isActive.Execute();
}

bool ClothPaintViewportTool::BlocksPicking() const noexcept {
    return args_.viewport != nullptr && args_.isActive.Execute();
}

bool ClothPaintViewportTool::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 포인터가 멈춰 있어도 Ctrl·Shift가 고를 쪽을 바꾼다.
    if (pointer_.HasValue()) {
        pointer_.Value().modifiers = {
            .control = key.chord.control, .shift = key.chord.shift, .alt = key.chord.alt};
    }

    const bool down = key.input.type == input::InputEventType::KeyDown;
    if (key.input.key == input::Key::H) {
        if (!down) {
            const bool shown = hidden_;
            hidden_ = false;
            return shown;
        }

        const bool plain = !key.chord.control && !key.chord.shift && !key.chord.alt;
        if (plain && args_.isActive.Execute()) {
            hidden_ = true;
            return true;
        }
    }

    if (!down || !args_.isActive.Execute()) {
        return false;
    }

    // 획 중에 Alt를 누르면 거기서 끝난다(UE IMeshPaintEdMode::InputKey).
    if (key.input.key == input::Key::LeftAlt || key.input.key == input::Key::RightAlt) {
        const bool painting = painter_.IsPainting();
        FinishStroke();
        return painting;
    }

    if (commands_ && commands_->Process(key.chord, key.input.repeat)) {
        return true;
    }

    // 획 중의 Ctrl 조합은 모두 먹는다(UE). 획이 끝나기 전에 문서를 되돌리거나 저장하지 않는다.
    return painter_.IsPainting() && key.chord.control;
}

bool ClothPaintViewportTool::CanApplyGradient() noexcept {
    return Prepare() && painter_.CanApplyGradient();
}

void ClothPaintViewportTool::ApplyGradient() noexcept {
    // 쓰지 못한 까닭은 편집 명령이 알린다.
    (void)painter_.ApplyGradient(Settings());
}

bool ClothPaintViewportTool::OnPress(const EditorViewportPointer& pointer) noexcept {
    pointer_ = pointer;
    const bool perspective = args_.viewport->View().Navigation().Camera().IsPerspective();
    if (hidden_ || !perspective || pointer.modifiers.alt || !Prepare()) {
        return false;
    }

    const Optional<ClothPaintPointer> ray = PointerRay();
    if (!ray.HasValue() || !painter_.BeginStroke(Settings(), ray.Value())) {
        return false;
    }

    strokeStart_ = Now();
    return true;
}

void ClothPaintViewportTool::OnDrag(const EditorViewportPointer& pointer) noexcept {
    pointer_ = pointer;
}

void ClothPaintViewportTool::OnRelease(const EditorViewportPointer& pointer) noexcept {
    pointer_ = pointer;
    FinishStroke();
    ForgetOutsidePointer();
}

void ClothPaintViewportTool::OnPressLost() noexcept {
    FinishStroke();
    ForgetOutsidePointer();
}

void ClothPaintViewportTool::ForgetOutsidePointer() noexcept {
    if (!IsPointerInside()) {
        pointer_ = {};
    }
}

void ClothPaintViewportTool::OnOtherButtonDown(EditorViewportButton button) noexcept {
    // 가운데 단추는 삼키기만 한다(UE).
    if (button == EditorViewportButton::Right) {
        FinishStroke();
    }
}

void ClothPaintViewportTool::FinishStroke() noexcept {
    // 버린 획과 쓰지 못한 획의 까닭은 ClothPainter와 편집 명령이 알린다.
    (void)painter_.EndStroke();
}

void ClothPaintViewportTool::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    pointer_ = pointer;
}

void ClothPaintViewportTool::OnViewFocusLost() noexcept {
    // Ctrl·Shift·H의 뗌이 오지 않는다.
    hidden_ = false;
    if (pointer_.HasValue()) {
        pointer_.Value().modifiers = {};
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
