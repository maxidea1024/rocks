#include <EditorViewport/EditorViewportView.h>

#include "EditorViewportLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/EditorViewSettings.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorViewport/EditorViewportAxisIndicator.h>
#include <EditorViewport/EditorViewportViewFill.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>

// 편집 viewport 요소다(Docs/Design/RocksStrata 37.11절 6).
namespace rocks::editor {

namespace {

// 렌더 타깃이 아직 그려지지 않은 자리의 색이다(렌더 view outputClear 기본과 같은 검정).
constexpr LinearColor ViewportBackgroundColor{0.0f, 0.0f, 0.0f, 1.0f};
// 렌더 타깃 이미지의 tint다(색을 바꾸지 않는다).
constexpr LinearColor ViewportImageTint{1.0f, 1.0f, 1.0f, 1.0f};

// 배치 변환의 축 길이다(창 DPI·배치 배율 — 물리 픽셀 ÷ 논리 단위). UI 배치 변환은 균등 배율이라
// x축 하나로 잰다(축마다 다른 배율의 render transform은 viewport 크기에 넣지 않는다).
float LayoutScaleOf(const ui::Geometry& geometry) noexcept {
    const ui::AffineTransform2D& layout = geometry.layout;
    return math::Sqrt(layout.m00 * layout.m00 + layout.m10 * layout.m10);
}

Optional<EditorViewportButton> ViewportButtonOf(input::MouseButton button) noexcept {
    switch (button) {
    case input::MouseButton::Left:
        return EditorViewportButton::Left;
    case input::MouseButton::Right:
        return EditorViewportButton::Right;
    case input::MouseButton::Middle:
        return EditorViewportButton::Middle;
    default:
        return {};
    }
}

} // namespace

EditorViewportView::EditorViewportView(Allocator& allocator, ShellSceneRendering* scenes,
                                       EditorViewportType type) noexcept
    : Element(allocator), scenes_(scenes), realtime_(type == EditorViewportType::Perspective) {
    navigation_.SetViewportType(type);
}

EditorViewportView::~EditorViewportView() noexcept {
    if (scenes_ != nullptr && !target_.IsNull()) {
        scenes_->ReleaseRenderTarget(target_);
    }
}

void EditorViewportView::SetRealtime(bool realtime) noexcept {
    if (realtime_ == realtime) {
        return;
    }

    realtime_ = realtime;
    onRealtimeChanged_.ExecuteIfBound(realtime);
    MarkChanged();
    UpdateTimer();
    onViewChanged_.ExecuteIfBound();
}

void EditorViewportView::SetGridVisible(bool visible) noexcept {
    if (gridVisible_ == visible) {
        return;
    }

    gridVisible_ = visible;
    MarkChanged();
    onViewChanged_.ExecuteIfBound();
}

void EditorViewportView::SetOnRealtimeChanged(RealtimeChangedHandler&& handler) noexcept {
    onRealtimeChanged_ = Move(handler);
}

void EditorViewportView::SetViewportType(EditorViewportType type) noexcept {
    if (navigation_.Camera().type == type) {
        return;
    }

    navigation_.SetViewportType(type);
    MarkChanged();
    UpdateTimer();
    onViewChanged_.ExecuteIfBound();
}

render::RenderViewMode EditorViewportView::ViewMode() const noexcept {
    return navigation_.Camera().IsPerspective() ? perspectiveViewMode_ : orthoViewMode_;
}

Result<void> EditorViewportView::SetViewMode(render::RenderViewMode mode) noexcept {
    if (static_cast<uint8>(mode) > render::LastRenderViewMode) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    render::RenderViewMode& current =
        navigation_.Camera().IsPerspective() ? perspectiveViewMode_ : orthoViewMode_;
    if (current == mode) {
        return Result<void>::Success();
    }

    current = mode;
    MarkChanged();
    onViewChanged_.ExecuteIfBound();
    return Result<void>::Success();
}

Result<void> EditorViewportView::FrameBox(const Vec3d& center, const Vec3d& extent) noexcept {
    auto framed = FrameEditorViewportBox(navigation_.Camera(), center, extent, pixelSize_, false);
    if (!framed) {
        return Result<void>::Failure(framed.Error());
    }

    if (auto set = navigation_.SetCamera(framed.Value()); !set) {
        return set;
    }

    MarkChanged();
    UpdateTimer();
    return Result<void>::Success();
}

Result<void> EditorViewportView::SetFieldOfView(double degrees) noexcept {
    const uint64 revision = navigation_.Revision();
    if (auto set = navigation_.SetFieldOfView(degrees); !set) {
        return set;
    }

    AfterInput(revision);
    return Result<void>::Success();
}

void EditorViewportView::SetOnViewChanged(ViewChangedHandler&& handler) noexcept {
    onViewChanged_ = Move(handler);
}

bool EditorViewportView::FillView(render::ViewDesc& view, render::ViewId id,
                                  bool editorView) noexcept {
    if (scenes_ == nullptr || target_.IsNull() || pixelSize_.x <= 0 || pixelSize_.y <= 0 ||
        !(targetSize_ == pixelSize_) || !NeedsRedraw()) {
        return false;
    }

    // 리사이즈하면 handle이 바뀌므로 채울 때마다 다시 읽는다(STD200).
    const render::RenderHandle handle = scenes_->RenderTargetHandle(target_);
    if (handle.IsNull()) {
        return false;
    }

    FillEditorViewSettings(view);
    const EditorViewportViewInput input{.id = id,
                                        .size = pixelSize_,
                                        .target = handle,
                                        .frameIndex = frameIndex_,
                                        .viewMode = ViewMode(),
                                        .cut = navigation_.TakeCut(),
                                        .editorView = editorView};
    if (!FillEditorViewportView(navigation_.Camera(), input, view)) {
        return false;
    }

    ++frameIndex_;
    redraw_.Filled(navigation_.Revision());
    return true;
}

void EditorViewportView::NotifySceneFrame() noexcept {
    // 받아들여진 프레임이 그린 바뀜까지를 그렸다고 적는다(거부된 프레임은 적지 않는다).
    redraw_.Drawn();
    // 이미지 PaintBox는 그대로라 창이 다시 제출하도록 타깃 내용이 바뀐 것을 알린다(41.18절).
    if (scenes_ != nullptr && !target_.IsNull()) {
        scenes_->NoteTargetDrawn(target_);
    }

    InvalidatePaint();
}

void EditorViewportView::RequestRedraw() noexcept {
    MarkChanged();
}

bool EditorViewportView::NeedsRedraw() const noexcept {
    return redraw_.Needs(realtime_, navigation_.Revision());
}

Vec2 EditorViewportView::ComputeDesiredSize(float) const noexcept {
    // viewport는 받은 자리를 다 쓴다(원하는 크기가 없다).
    return Vec2();
}

Result<void> EditorViewportView::Arrange(const ui::Geometry& geometry) noexcept {
    if (auto arranged = Super::Arrange(geometry); !arranged) {
        return arranged;
    }

    dpiScale_ = LayoutScaleOf(geometry);
    pixelSize_ = EditorViewportPixelSize(geometry.size, dpiScale_);
    EnsureTarget();
    UpdateTimer();
    return Result<void>::Success();
}

Result<void> EditorViewportView::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::PaintBox background{GetGeometry(), ViewportBackgroundColor, layer};
    if (auto painted = list.TryAddBox(background); !painted) {
        return painted;
    }

    // 이번 배치 크기의 타깃만 그린다(리사이즈 실패로 크기가 다르면 늘이지 않는다 — STD198 1:1).
    if (target_.IsNull() || !(targetSize_ == pixelSize_)) {
        return Result<void>::Success();
    }

    ui::PaintBox image{GetGeometry(), ViewportImageTint, layer};
    image.resource = target_;
    if (auto painted = list.TryAddBox(image); !painted) {
        return painted;
    }

    // 왼쪽 아래 축 표시다(37.14절 6 — UE DrawAxes, 장면 이미지 위).
    return PaintEditorViewportAxisIndicator(list, GetGeometry(),
                                            navigation_.Camera().ViewRotation(), layer);
}

ui::PointerReply EditorViewportView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    ui::PointerReply reply;
    if (event.source != ui::PointerSource::Mouse) {
        return reply;
    }

    // 입력 hook이 받은 왼쪽 누름은 뗄 때까지 hook 몫이다(42.8절 2 STD251 — 다른 단추는 삼킨다).
    if (interactionPress_) {
        reply.handled = true;
        const Optional<EditorViewportPointer> pointer = PointerOf(event.position, event.userId);
        if (event.type == ui::PointerEventType::Move) {
            // 자리를 모르는 걸음은 건너뛴다(다음 걸음이 시작 대비로 다시 셈한다).
            if (pointer) {
                interaction_->OnLeftDrag(*pointer);
            }
        } else if (event.type == ui::PointerEventType::Up &&
                   event.button == input::MouseButton::Left) {
            if (pointer) {
                interactionPress_ = false;
                interaction_->OnLeftUp(*pointer);
            } else {
                // 뗀 자리를 모르면 마지막 걸음 값으로 닫는다.
                LoseInteractionPress();
            }

            reply.releaseCapture = true;
        } else if (event.type == ui::PointerEventType::Cancel) {
            LoseInteractionPress();
        }

        return reply;
    }

    const uint64 revision = navigation_.Revision();
    switch (event.type) {
    case ui::PointerEventType::Down: {
        const Optional<EditorViewportButton> button = ViewportButtonOf(event.button);
        if (!button) {
            return reply;
        }

        // 초점은 hook보다 먼저 옮긴다 — 다른 칸(Inspector 입력 등)이 초점을 잃으며 커밋하는 값이
        // hook이 여는 Transaction에 섞이지 않는다(42.8절 2).
        if (!navigation_.AnyButtonDown()) {
            if (ui::Application* app = ui::Application::Find(*this)) {
                (void)app->SetFocus(event.userId, *this);
            }
        }

        const bool hookFirst = *button == EditorViewportButton::Left &&
                               !navigation_.AnyButtonDown() && interaction_ != nullptr;
        const Optional<EditorViewportPointer> pointer =
            hookFirst ? PointerOf(event.position, event.userId) : Optional<EditorViewportPointer>();
        if (hookFirst && !pointer) {
            // 자기 창 자리를 모르면(배치 전) hook이 판단할 수 없다 — 카메라 끌기로 돌리지 않고
            // 삼킨다(잡을 gizmo 위였을 수 있다).
            reply.handled = true;
            return reply;
        }

        if (pointer && interaction_->OnLeftDown(*pointer)) {
            interactionPress_ = true;
            reply.handled = true;
            reply.capture = true;
            return reply;
        }

        if (!navigation_.AnyButtonDown()) {
            user_ = event.userId;
            lastPointer_ = event.position;
        }

        navigation_.ButtonDown(*button);
        reply.handled = true;
        reply.capture = true;
        break;
    }
    case ui::PointerEventType::Move: {
        if (!navigation_.AnyButtonDown()) {
            if (interaction_ != nullptr) {
                interaction_->OnHover(PointerOf(event.position, event.userId));
            }

            return reply;
        }

        const Vec2 delta = event.hasDelta ? event.delta : event.position - lastPointer_;
        lastPointer_ = event.position;
        navigation_.MouseMove(delta, ModifiersOf(event.userId));
        reply.handled = true;
        // 원근 카메라 끌기는 처음 움직일 때 커서를 숨기고 잠근다(UE는 누르기만 하면 커서를 두고
        // 움직여야 숨긴다 — 클릭 선택이 커서를 잃지 않는다). 직교는 포인터가 내용을 잡고 움직인다.
        if (!cursorLocked_ && navigation_.Camera().IsPerspective()) {
            reply.lockCursor = true;
            cursorLocked_ = true;
        }

        break;
    }
    case ui::PointerEventType::Up: {
        const Optional<EditorViewportButton> button = ViewportButtonOf(event.button);
        if (!button || !navigation_.IsButtonDown(*button)) {
            return reply;
        }

        navigation_.ButtonUp(*button);
        reply.handled = true;
        // 남은 단추가 있으면 capture를 쥔 채 둔다.
        reply.capture = navigation_.AnyButtonDown();
        reply.releaseCapture = !reply.capture;
        if (reply.releaseCapture) {
            cursorLocked_ = false;
        }

        break;
    }
    case ui::PointerEventType::Wheel: {
        const Result<Box2<float>> bounds = GetGeometry().WindowBounds();
        if (!bounds) {
            return reply;
        }

        const Box2<float>& box = bounds.Value();
        navigation_.Wheel(event.wheel, event.position - box.min, box.max - box.min,
                          ModifiersOf(event.userId));
        reply.handled = true;
        break;
    }
    case ui::PointerEventType::Cancel:
        navigation_.ReleaseAll();
        cursorLocked_ = false;
        break;
    }

    AfterInput(revision);
    return reply;
}

void EditorViewportView::OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                                              uint32 pointer) noexcept {
    (void)source;
    (void)user;
    (void)pointer;
    cursorLocked_ = false;
    // hook이 받은 누름이 뗌 없이 capture를 잃었다(뗌은 interactionPress_를 먼저 지운다).
    LoseInteractionPress();
    // 마지막 단추의 Up도 capture를 놓으며 여기 온다 — 단추가 남았을 때만 끌기를 끊는다(창 밖
    // 클릭·창 잃음). 그때도 키는 초점이 남아 있으면 그대로다(OnFocusLost가 놓는다).
    if (!navigation_.AnyButtonDown()) {
        return;
    }

    navigation_.ReleaseAll();
    UpdateTimer();
}

ui::KeyReply EditorViewportView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    const uint64 revision = navigation_.Revision();
    bool handled = false;
    if (key.input.type == input::InputEventType::KeyDown) {
        handled = navigation_.KeyDown(key.input.key, ModifiersOf(key.user));
    } else if (key.input.type == input::InputEventType::KeyUp) {
        handled = navigation_.KeyUp(key.input.key);
    }

    AfterInput(revision);
    return ui::KeyReply::FromHandled(handled);
}

void EditorViewportView::OnFocusLost(uint32 user) noexcept {
    (void)user;
    LoseInteractionPress();
    navigation_.ReleaseAll();
    UpdateTimer();
}

void EditorViewportView::OnMouseLeave(uint32 user) noexcept {
    Super::OnMouseLeave(user);
    if (interaction_ != nullptr && !interactionPress_) {
        interaction_->OnHover(Optional<EditorViewportPointer>());
    }
}

void EditorViewportView::SetInteraction(EditorViewportInteraction* interaction) noexcept {
    if (interaction == interaction_) {
        return;
    }

    LoseInteractionPress();
    interaction_ = interaction;
}

Optional<EditorViewportPointer> EditorViewportView::PointerOf(Vec2 position,
                                                              uint32 user) const noexcept {
    const Result<Box2<float>> bounds = GetGeometry().WindowBounds();
    if (!bounds) {
        return Optional<EditorViewportPointer>();
    }

    EditorViewportPointer pointer;
    pointer.dpiScale = dpiScale_;
    pointer.modifiers = ModifiersOf(user);
    pointer.user = user;
    const Vec2 local = position - bounds.Value().min;
    pointer.pixel = Vec2d(static_cast<double>(local.x), static_cast<double>(local.y));
    return Optional<EditorViewportPointer>(pointer);
}

void EditorViewportView::LoseInteractionPress() noexcept {
    if (!interactionPress_) {
        return;
    }

    interactionPress_ = false;
    if (interaction_ != nullptr) {
        interaction_->OnLeftLost();
    }
}

EditorViewportModifiers EditorViewportView::ModifiersOf(uint32 user) const noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr) {
        return {};
    }

    return EditorViewportModifiers{app->IsControlDown(user), app->IsShiftDown(user),
                                   app->IsAltDown(user)};
}

void EditorViewportView::EnsureTarget() noexcept {
    // 접힌 패널(크기 0)은 타깃을 그대로 두고 view를 내지 않는다(STD198).
    if (scenes_ == nullptr || pixelSize_.x <= 0 || pixelSize_.y <= 0) {
        return;
    }

    const uint32 width = static_cast<uint32>(pixelSize_.x);
    const uint32 height = static_cast<uint32>(pixelSize_.y);
    if (target_.IsNull()) {
        auto created = scenes_->CreateRenderTarget(width, height);
        if (!created) {
            ReportTargetFailure(created.Error(), false);
            return;
        }

        target_ = created.Value();
        targetSize_ = pixelSize_;
        reportedFailure_ = ErrorCode::None;
        MarkChanged();
        return;
    }

    if (targetSize_ == pixelSize_) {
        return;
    }

    if (auto resized = scenes_->ResizeRenderTarget(target_, width, height); !resized) {
        ReportTargetFailure(resized.Error(), true);
        return;
    }

    targetSize_ = pixelSize_;
    reportedFailure_ = ErrorCode::None;
    MarkChanged();
}

void EditorViewportView::MarkChanged() noexcept {
    redraw_.MarkChanged();
    InvalidatePaint();
}

void EditorViewportView::ReportTargetFailure(ErrorCode error, bool resize) noexcept {
    if (reportedFailure_ == error) {
        return;
    }

    reportedFailure_ = error;
    Log::Error(LogEditorViewport, "The viewport render target could not be {Action} ({Error})",
               StringView(resize ? "resized" : "created"), ErrorCodeName(error));
}

void EditorViewportView::UpdateTimer() noexcept {
    const bool wanted = realtime_ || navigation_.NeedsTick();
    if (!wanted) {
        timer_.Reset();
        return;
    }

    if (timer_) {
        return;
    }

    // 트리 밖이거나 Application이 없으면 타이머 주인이 될 수 없다(붙은 뒤 배치가 다시 부른다).
    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    if (app == nullptr || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(self, Delegate<void(double)>::CreateLambda(
                                                [this](double delta) noexcept { OnFrame(delta); }));
    if (!timer) {
        // 입력·배치마다 다시 시도하므로 같은 오류는 한 번만 남긴다.
        if (reportedTimerFailure_ != timer.Error()) {
            reportedTimerFailure_ = timer.Error();
            Log::Error(LogEditorViewport, "The viewport frame timer could not start ({Error})",
                       ErrorCodeName(timer.Error()));
        }

        return;
    }

    reportedTimerFailure_ = ErrorCode::None;
    timer_ = timer.Value();
}

void EditorViewportView::OnFrame(double delta) noexcept {
    const bool moved = navigation_.Tick(delta, ModifiersOf(user_));
    if (moved || realtime_) {
        InvalidatePaint();
    }

    // 콜백 안에서 자기 타이머를 놓아도 된다(Application은 약한 참조로 든다).
    UpdateTimer();
}

void EditorViewportView::AfterInput(uint64 revision) noexcept {
    if (navigation_.Revision() != revision) {
        InvalidatePaint();
    }

    UpdateTimer();
}

} // namespace rocks::editor
