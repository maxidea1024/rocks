#include <EditorViewport/EditorViewportView.h>

#include "EditorViewportLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/EditorViewSettings.h>
#include <EditorViewport/EditorViewportAxisIndicator.h>
#include <EditorViewport/EditorViewportDisplay.h>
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
// 사각형 선택 점선이다(42.9절 2 — UE FCanvasDashedBoxItem DashLength 12·DashGap 6, 흰색).
constexpr float MarqueeDashLength = 12.0f;
constexpr float MarqueeDashGap = 6.0f;
constexpr LinearColor MarqueeColor{1.0f, 1.0f, 1.0f, 1.0f};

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
    : Element(allocator), target_(scenes), realtime_(type == EditorViewportType::Perspective) {
    navigation_.SetViewportType(type);
}

EditorViewportView::~EditorViewportView() noexcept = default;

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

void EditorViewportView::SetRealtimeOverride(Optional<bool> realtime) noexcept {
    const bool was = IsRealtime();
    const bool hadOverride = realtimeOverride_.HasValue();
    realtimeOverride_ = realtime;
    if (IsRealtime() != was) {
        MarkChanged();
        UpdateTimer();
    } else if (hadOverride == realtimeOverride_.HasValue()) {
        return;
    }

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

void EditorViewportView::SetVolumeLightmapSamplesVisible(bool visible) noexcept {
    if (volumeLightmapSamplesVisible_ == visible) {
        return;
    }

    volumeLightmapSamplesVisible_ = visible;
    MarkChanged();
    onShowOptionChanged_.ExecuteIfBound();
    onViewChanged_.ExecuteIfBound();
}

void EditorViewportView::SetVirtualTexturePrimitivesVisible(bool visible) noexcept {
    if (virtualTexturePrimitivesVisible_ == visible) {
        return;
    }

    virtualTexturePrimitivesVisible_ = visible;
    MarkChanged();
    onShowOptionChanged_.ExecuteIfBound();
    onViewChanged_.ExecuteIfBound();
}

void EditorViewportView::SetOnShowOptionChanged(ShowOptionChangedHandler&& handler) noexcept {
    onShowOptionChanged_ = Move(handler);
}

void EditorViewportView::CommitExposure() noexcept {
    onExposureCommitted_.ExecuteIfBound();
}

void EditorViewportView::SetOnExposureCommitted(ExposureCommittedHandler&& handler) noexcept {
    onExposureCommitted_ = Move(handler);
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
    return DisplayMode().viewMode;
}

Result<void> EditorViewportView::SetViewMode(render::RenderViewMode mode) noexcept {
    const auto changed = DisplayMode().SetViewMode(mode);
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    if (changed.Value()) {
        MarkChanged();
        onViewChanged_.ExecuteIfBound();
    }

    return Result<void>::Success();
}

Result<void> EditorViewportView::SetInitialOrthoViewMode(render::RenderViewMode mode) noexcept {
    const auto changed = orthoMode_.SetViewMode(mode);
    return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
}

const EditorViewportVisualization& EditorViewportView::Visualization() const noexcept {
    return DisplayMode().visualization;
}

Result<void>
EditorViewportView::SetVisualization(const EditorViewportVisualization& visualization) noexcept {
    const auto changed = DisplayMode().SetVisualization(visualization);
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    if (changed.Value()) {
        MarkChanged();
        onViewChanged_.ExecuteIfBound();
    }

    return Result<void>::Success();
}

void EditorViewportView::SetShowFlags(const EditorViewportShowFlags& flags) noexcept {
    if (showFlags_ == flags) {
        return;
    }

    showFlags_ = flags;
    MarkChanged();
    onViewChanged_.ExecuteIfBound();
}

void EditorViewportView::UseDefaultShowFlags() noexcept {
    SetShowFlags(EditorViewportShowFlags::EditorDefaults());
    SetGridVisible(true);
    SetVolumeLightmapSamplesVisible(false);
    SetVirtualTexturePrimitivesVisible(false);
}

Result<void> EditorViewportView::SetExposure(const EditorViewportExposure& exposure) noexcept {
    // NaN은 비교가 거짓이라 함께 거부된다.
    if (!(exposure.ev100 >= EditorViewportMinFixedEv100 &&
          exposure.ev100 <= EditorViewportMaxFixedEv100)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (exposure_ == exposure) {
        return Result<void>::Success();
    }

    exposure_ = exposure;
    MarkChanged();
    return Result<void>::Success();
}

Result<void> EditorViewportView::FrameBox(const Vec3d& center, const Vec3d& extent) noexcept {
    auto framed = FrameEditorViewportBox(navigation_.Camera(), center, extent, pixelSize_, false);
    if (!framed) {
        return Result<void>::Failure(framed.Error());
    }

    return SetCamera(framed.Value());
}

Result<void> EditorViewportView::SetCamera(const EditorViewportCamera& camera) noexcept {
    const EditorViewportType type = navigation_.Camera().type;
    if (auto set = navigation_.SetCamera(camera); !set) {
        return set;
    }

    MarkChanged();
    UpdateTimer();
    if (navigation_.Camera().type != type) {
        onViewChanged_.ExecuteIfBound();
    }

    return Result<void>::Success();
}

void EditorViewportView::StopInput() noexcept {
    if (ui::Application* app = ui::Application::Find(*this); app != nullptr) {
        app->ReleasePointerCaptures(*this);
    }

    LoseInteractionPress();
    ReleaseInteractionKeys(user_);
    ClosePress();
    const uint64 revision = navigation_.Revision();
    navigation_.StopFlight();
    cursorLocked_ = false;
    AfterInput(revision);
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

void EditorViewportView::SetOnCameraChanged(ViewChangedHandler&& handler) noexcept {
    onCameraChanged_ = Move(handler);
    notifiedCamera_ = navigation_.Revision();
}

bool EditorViewportView::FillView(render::ViewDesc& view, render::ViewId id,
                                  bool editorView) noexcept {
    if (!NeedsRedraw()) {
        return false;
    }

    // 리사이즈하면 handle이 바뀌므로 채울 때마다 다시 읽는다(STD200).
    const render::RenderHandle handle = target_.Handle(pixelSize_);
    if (handle.IsNull()) {
        return false;
    }

    FillEditorViewSettings(view);
    // 게임 view는 늘 이어서 갱신된다(Docs/Design/Renderer 51.6.2절 PP3).
    view.realtimeUpdate = IsRealtime() || !editorView;
    view.showVolumeLightmapSamples = volumeLightmapSamplesVisible_ && editorView;
    view.showVirtualTexturePrimitives = virtualTexturePrimitivesVisible_ && editorView;
    if (editorView) {
        ApplyEditorViewportShowFlags(showFlags_, view);
    }

    EditorViewportDisplayMode drawn{.viewMode = ViewMode(), .visualization = Visualization()};
    if (unlitOverride_) {
        drawn = drawn.WithoutLighting();
    }

    const EditorViewportViewInput input{.id = id,
                                        .size = pixelSize_,
                                        .target = handle,
                                        .frameIndex = frameIndex_,
                                        .viewMode = drawn.viewMode,
                                        .cut = navigation_.TakeCut(),
                                        .editorView = editorView,
                                        .exposure = exposure_,
                                        .visualization = drawn.visualization,
                                        .pointerPixel = pointerPixel_};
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
    ++drawnSceneFrames_;
    sceneImage_ = true;
    // 이미지 PaintBox는 그대로라 창이 다시 제출하도록 타깃 내용이 바뀐 것을 알린다(41.18절).
    target_.NoteDrawn();
    InvalidatePaint();
}

void EditorViewportView::DropSceneImage() noexcept {
    sceneImage_ = false;
    MarkChanged();
}

void EditorViewportView::RequestRedraw() noexcept {
    MarkChanged();
}

bool EditorViewportView::NeedsRedraw() const noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    if (app != nullptr && app->GetRoot() && !IsInputPathActive(*app->GetRoot(), false, false)) {
        return false;
    }

    return redraw_.Needs(IsRealtime(), navigation_.Revision());
}

Vec2 EditorViewportView::ComputeDesiredSize(float) const noexcept {
    // viewport는 받은 자리를 다 쓴다(원하는 크기가 없다).
    return Vec2();
}

Result<void> EditorViewportView::Arrange(const ui::Geometry& geometry) noexcept {
    if (auto arranged = Super::Arrange(geometry); !arranged) {
        return arranged;
    }

    dpiScale_ = SceneViewLayoutScale(geometry);
    pixelSize_ = SceneViewPixelSize(geometry.size, dpiScale_);
    // 접힌 패널(크기 0)은 타깃을 그대로 두고 view를 내지 않는다(STD198).
    if (target_.Fit(pixelSize_)) {
        MarkChanged();
    }

    UpdateTimer();
    return Result<void>::Success();
}

Result<void> EditorViewportView::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::PaintBox background{GetGeometry(), ViewportBackgroundColor, layer};
    if (auto painted = list.TryAddBox(background); !painted) {
        return painted;
    }

    // 이번 배치 크기의 타깃만 그린다(리사이즈 실패로 크기가 다르면 늘이지 않는다 — STD198 1:1).
    // 지금 World의 장면이 없으면 배경만이다(STD299). 사각형은 이미지가 없어도 커서를 따른다.
    const ui::UiTextureId shown = ShownTarget();
    if (shown == ui::NoUiTexture) {
        return PaintMarquee(list, layer);
    }

    ui::PaintBox image{GetGeometry(), ViewportImageTint, layer};
    image.resource = shown;
    if (auto painted = list.TryAddBox(image); !painted) {
        return painted;
    }

    // 왼쪽 아래 축 표시다(37.14절 6 — UE DrawAxes, 장면 이미지 위).
    if (auto painted = PaintEditorViewportAxisIndicator(list, GetGeometry(),
                                                        navigation_.Camera().ViewRotation(), layer);
        !painted) {
        return painted;
    }

    return PaintMarquee(list, layer);
}

Result<void> EditorViewportView::PaintMarquee(ui::PaintList& list, int32 layer) const noexcept {
    if (marquee_ != MarqueeState::Active || dpiScale_ <= 0.0f) {
        return Result<void>::Success();
    }

    // UE 기본 Crossing 사각형: 흰 점선(점 12·틈 6 논리 픽셀), 선 1 물리 픽셀, 채움 없음, 꼭짓점은
    // 물리 픽셀 왼쪽 위로 맞춘다(42.9절 2 STD255 — UE FCanvasDashedBoxItem).
    const double left = math::Floor(math::Min(marqueeStart_.x, marqueeEnd_.x));
    const double top = math::Floor(math::Min(marqueeStart_.y, marqueeEnd_.y));
    const double right = math::Floor(math::Max(marqueeStart_.x, marqueeEnd_.x));
    const double bottom = math::Floor(math::Max(marqueeStart_.y, marqueeEnd_.y));
    const float toLocal = 1.0f / dpiScale_;
    const float dash = MarqueeDashLength * dpiScale_;
    const float period = (MarqueeDashLength + MarqueeDashGap) * dpiScale_;
    // 변 하나를 점 조각 상자로 칠한다(시작 자리·길이는 물리 픽셀, 가로면 x로 늘어난다).
    const auto paintEdge = [&](Vec2 origin, float length,
                               bool horizontal) noexcept -> Result<void> {
        for (float at = 0.0f; at < length; at += period) {
            const float piece = math::Min(dash, length - at);
            const Vec2 position =
                horizontal ? Vec2{origin.x + at, origin.y} : Vec2{origin.x, origin.y + at};
            const Vec2 size = horizontal ? Vec2{piece, 1.0f} : Vec2{1.0f, piece};
            ui::AffineTransform2D layout;
            layout.tx = position.x * toLocal;
            layout.ty = position.y * toLocal;
            const ui::PaintBox box{
                GetGeometry().MakeChild(size * toLocal, layout, ui::AffineTransform2D{}, Vec2{}),
                MarqueeColor, layer};
            if (auto painted = list.TryAddBox(box); !painted) {
                return painted;
            }
        }

        return Result<void>::Success();
    };

    const float width = static_cast<float>(right - left + 1.0);
    const float height = static_cast<float>(bottom - top + 1.0);
    const Vec2 topLeft{static_cast<float>(left), static_cast<float>(top)};
    if (auto painted = paintEdge(topLeft, width, true); !painted) {
        return painted;
    }

    if (auto painted = paintEdge(Vec2{topLeft.x, static_cast<float>(bottom)}, width, true);
        !painted) {
        return painted;
    }

    if (auto painted = paintEdge(topLeft, height, false); !painted) {
        return painted;
    }

    return paintEdge(Vec2{static_cast<float>(right), topLeft.y}, height, false);
}

ui::PointerReply EditorViewportView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    ui::PointerReply reply;
    if (event.source != ui::PointerSource::Mouse) {
        return reply;
    }

    // 입력 hook이 받은 누름은 뗄 때까지 hook 몫이다(42.8절 2 STD251 — 다른 단추는 삼킨다).
    if (interactionPress_) {
        reply.handled = true;
        Optional<EditorViewportPointer> pointer = PointerOf(event.position, event.userId);
        if (pointer) {
            pointer->button = interactionButton_;
        }

        if (event.type == ui::PointerEventType::Move) {
            // 자리를 모르는 걸음은 건너뛴다(다음 걸음이 시작 대비로 다시 셈한다).
            if (pointer) {
                interaction_->OnDrag(*pointer);
            }
        } else if (event.type == ui::PointerEventType::Up &&
                   ViewportButtonOf(event.button) == interactionButton_) {
            if (pointer) {
                interactionPress_ = false;
                interaction_->OnRelease(*pointer);
            } else {
                // 뗀 자리를 모르면 마지막 걸음 값으로 닫는다.
                LoseInteractionPress();
            }

            reply.releaseCapture = true;
        } else if (event.type == ui::PointerEventType::Down) {
            const Optional<EditorViewportButton> button = ViewportButtonOf(event.button);
            if (button && *button != interactionButton_) {
                interaction_->OnOtherButtonDown(*button);
            }
        } else if (event.type == ui::PointerEventType::Wheel) {
            if (pointer) {
                (void)interaction_->OnWheel(*pointer, event.wheel);
            }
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
        if (!pressOpen_) {
            if (ui::Application* app = ui::Application::Find(*this)) {
                (void)app->SetFocus(event.userId, *this);
            }
        }

        const bool hookFirst = !pressOpen_ && interaction_ != nullptr;
        Optional<EditorViewportPointer> pointer =
            hookFirst ? PointerOf(event.position, event.userId) : Optional<EditorViewportPointer>();
        if (pointer) {
            pointer->button = *button;
        }

        if (hookFirst && !pointer) {
            // 자기 창 자리를 모르면(배치 전) hook이 판단할 수 없다 — 카메라 끌기로 돌리지 않고
            // 삼킨다(잡을 gizmo 위였을 수 있다).
            reply.handled = true;
            return reply;
        }

        if (pointer) {
            // 받는 동안 초점을 옮기면(입력 칸이나 창을 엶) 그 자리에서 OnPressLost로 끝난다. 그래서
            // 부르기 전에 표시한다.
            interactionPress_ = true;
            interactionButton_ = *button;
            user_ = event.userId;
            const bool taken = interaction_->OnPress(*pointer);
            const bool kept = interactionPress_;
            if (taken) {
                reply.handled = true;
                reply.capture = kept;
                return reply;
            }

            interactionPress_ = false;
        }

        reply.handled = true;
        reply.capture = true;
        if (!pressOpen_) {
            OpenPress(*button, event);
            // 사각형 후보는 카메라에 주지 않는다(42.9절 2 — 자리를 모르면 후보를 열지 않는다).
            if (*button == EditorViewportButton::Left && AllowsMarquee(ModifiersOf(event.userId))) {
                if (const Optional<EditorViewportPointer> start =
                        PointerOf(event.position, event.userId)) {
                    marquee_ = MarqueeState::Candidate;
                    marqueeStart_ = ClampToViewport(start->pixel);
                    marqueeEnd_ = marqueeStart_;
                    break;
                }
            }
        } else {
            // 켜진 사각형은 왼쪽을 뗄 때까지 다른 단추를 삼킨다(UE 끌기 도구가 capture를 쥔다).
            if (marquee_ == MarqueeState::Active) {
                return reply;
            }

            // 문턱 전 사각형 후보에 다른 단추가 끼면 왼쪽을 카메라에 넘긴다(직교 왼쪽+오른쪽 확대).
            if (marquee_ == MarqueeState::Candidate) {
                HandMarqueeToCamera();
            }

            pressMixed_ = true;
        }

        navigation_.ButtonDown(*button);
        break;
    }

    case ui::PointerEventType::Move: {
        if (!pressOpen_) {
            const Optional<EditorViewportPointer> pointer = PointerOf(event.position, event.userId);
            TrackPointer(pointer);
            if (interaction_ != nullptr) {
                interaction_->OnHover(pointer);
            }

            return reply;
        }

        const Vec2 delta = event.hasDelta ? event.delta : event.position - lastPointer_;
        lastPointer_ = event.position;
        reply.handled = true;
        Vec2 cameraDelta = delta;
        if (!pressDragging_) {
            // 문턱 전 움직임은 쌓아 두고 카메라를 움직이지 않는다(42.9절 2 — UE click-drag).
            if (!AccumulatePress(delta)) {
                break;
            }

            // 문턱을 넘는 걸음에서 쌓인 움직임을 한 번에 준다(잃는 움직임 없음).
            cameraDelta = pressPending_;
            pressPending_ = Vec2{};
            if (marquee_ == MarqueeState::Candidate) {
                marquee_ = MarqueeState::Active;
            }
        }

        if (marquee_ == MarqueeState::Active) {
            // 사각형 끝점은 지금 자리를 viewport 안으로 자른 값이다(자리를 모르면 그대로 둔다).
            if (const Optional<EditorViewportPointer> at =
                    PointerOf(event.position, event.userId)) {
                marqueeEnd_ = ClampToViewport(at->pixel);
            }

            InvalidatePaint();
            break;
        }

        navigation_.MouseMove(cameraDelta, ModifiersOf(event.userId));
        // 원근 카메라 끌기는 끌기가 된 뒤 처음 움직일 때 커서를 숨기고 잠근다(UE는 누르기만 하면
        // 커서를 두고 움직여야 숨긴다 — 클릭 선택이 커서를 잃지 않는다). 직교는 포인터가 내용을
        // 잡고 움직인다.
        if (!cursorLocked_ && navigation_.Camera().IsPerspective()) {
            reply.lockCursor = true;
            cursorLocked_ = true;
        }

        break;
    }

    case ui::PointerEventType::Up: {
        const Optional<EditorViewportButton> button = ViewportButtonOf(event.button);
        if (!button) {
            return reply;
        }

        if (marquee_ != MarqueeState::None) {
            // 켜진 사각형이 삼킨 단추의 뗌도 삼킨다.
            if (*button != EditorViewportButton::Left) {
                reply.handled = true;
                return reply;
            }

            const bool active = marquee_ == MarqueeState::Active;
            const Optional<EditorViewportPointer> pointer = PointerOf(event.position, event.userId);
            const bool doubleClick = pressDoubleClick_;
            EditorViewportMarquee marquee;
            marquee.start = IntVec2(static_cast<int32>(math::Floor(marqueeStart_.x)),
                                    static_cast<int32>(math::Floor(marqueeStart_.y)));
            marquee.end = IntVec2(static_cast<int32>(math::Floor(marqueeEnd_.x)),
                                  static_cast<int32>(math::Floor(marqueeEnd_.y)));
            marquee.modifiers = ModifiersOf(event.userId);
            marquee.orthographic = !navigation_.Camera().IsPerspective();
            ClosePress();
            reply.handled = true;
            reply.releaseCapture = true;
            // 상태를 닫은 뒤 hook을 부른다(hook이 view를 다시 불러도 누름이 남지 않는다).
            if (interaction_ != nullptr) {
                if (active) {
                    interaction_->OnMarquee(marquee);
                } else if (pointer) {
                    // 문턱 전 뗌은 왼쪽 클릭이다.
                    interaction_->OnClick(
                        EditorViewportClick{*pointer, EditorViewportButton::Left, doubleClick});
                }
            }

            return reply;
        }

        if (!navigation_.IsButtonDown(*button)) {
            return reply;
        }

        navigation_.ButtonUp(*button);
        reply.handled = true;
        // 클릭: 누름의 단추를 뗐고, 끌기가 아니고, 카메라가 움직이지 않았고(휠·비행 키), 다른
        // 단추가 끼지 않았다. 가운데는 클릭이 아니다(42.9절 2).
        const bool click = pressOpen_ && *button == pressButton_ && !pressDragging_ &&
                           !pressMixed_ && navigation_.Revision() == pressRevision_ &&
                           *button != EditorViewportButton::Middle;
        const bool doubleClick = pressDoubleClick_;
        // 남은 단추가 있으면 capture를 쥔 채 둔다.
        reply.capture = navigation_.AnyButtonDown();
        reply.releaseCapture = !reply.capture;
        if (reply.releaseCapture) {
            cursorLocked_ = false;
            ClosePress();
        }

        if (click && interaction_ != nullptr) {
            if (const Optional<EditorViewportPointer> pointer =
                    PointerOf(event.position, event.userId)) {
                interaction_->OnClick(EditorViewportClick{*pointer, *button, doubleClick});
            }
        }

        break;
    }

    case ui::PointerEventType::Wheel: {
        // 켜진 사각형 중에는 카메라를 움직이지 않는다(끌기 도구가 입력을 쥔다).
        if (marquee_ == MarqueeState::Active) {
            reply.handled = true;
            return reply;
        }

        if (interaction_ != nullptr && !pressOpen_) {
            const Optional<EditorViewportPointer> pointer = PointerOf(event.position, event.userId);
            if (pointer && interaction_->OnWheel(*pointer, event.wheel)) {
                reply.handled = true;
                return reply;
            }
        }

        const Result<Box2<float>> bounds = GetGeometry().WindowBounds();
        if (!bounds) {
            return reply;
        }

        const Box2<float>& box = bounds.Value();
        navigation_.Wheel(event.wheel, event.position - box.min, box.max - box.min,
                          ModifiersOf(event.userId));
        reply.handled = true;
        // 문턱 전 휠은 카메라를 움직이므로 그 누름은 끌기다(클릭 아님 — 42.9절 2).
        if (pressOpen_ && !pressDragging_) {
            pressDragging_ = true;
            if (marquee_ == MarqueeState::Candidate) {
                HandMarqueeToCamera();
            }
        }

        break;
    }

    case ui::PointerEventType::Cancel:
        navigation_.ReleaseAll();
        cursorLocked_ = false;
        ClosePress();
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
    // 마지막 단추의 Up도 capture를 놓으며 여기 온다 — 누름이 남았을 때만 끌기를 끊는다(창 밖
    // 클릭·창 잃음 — 사각형은 고르지 않고 닫는다). 그때도 키는 초점이 남아 있으면 그대로다
    // (OnFocusLost가 놓는다).
    if (!pressOpen_ && !navigation_.AnyButtonDown()) {
        return;
    }

    ClosePress();
    navigation_.ReleaseAll();
    UpdateTimer();
}

ui::KeyReply EditorViewportView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (GiveKeyToInteraction(key)) {
        return ui::KeyReply::FromHandled(true);
    }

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
    LoseInteractionPress();
    ReleaseInteractionKeys(user);
    if (interaction_ != nullptr) {
        interaction_->OnViewFocusLost();
    }

    ClosePress();
    navigation_.ReleaseAll();
    UpdateTimer();
}

void EditorViewportView::OnMouseLeave(uint32 user) noexcept {
    Super::OnMouseLeave(user);
    TrackPointer(Optional<EditorViewportPointer>());
    if (interaction_ != nullptr && !interactionPress_) {
        interaction_->OnHover(Optional<EditorViewportPointer>());
    }
}

input::MouseCursor EditorViewportView::QueryMouseCursor(Vec2 position) const noexcept {
    if (interaction_ != nullptr && !pressOpen_) {
        // 사용자는 하나다(커서 질의에는 사용자 인자가 없다).
        if (const Optional<EditorViewportPointer> pointer = PointerOf(position, user_)) {
            if (const Optional<input::MouseCursor> cursor = interaction_->Cursor(*pointer)) {
                return *cursor;
            }
        }
    }

    return Super::QueryMouseCursor(position);
}

void EditorViewportView::SetInteraction(EditorViewportInteraction* interaction) noexcept {
    if (interaction == interaction_) {
        return;
    }

    LoseInteractionPress();
    ReleaseInteractionKeys(user_);
    interaction_ = interaction;
}

Optional<EditorViewportGizmoMode> EditorViewportView::GizmoMode() const noexcept {
    return interaction_ != nullptr ? interaction_->GizmoMode()
                                   : Optional<EditorViewportGizmoMode>();
}

bool EditorViewportView::GiveKeyToInteraction(const ui::KeyEvent& key) noexcept {
    const bool down = key.input.type == input::InputEventType::KeyDown;
    if (interaction_ == nullptr || (!down && key.input.type != input::InputEventType::KeyUp)) {
        return false;
    }

    const usize index = static_cast<usize>(key.input.key);
    if (index >= input::KeyCount) {
        return false;
    }

    EditorViewportKey given{.key = key.input.key,
                            .down = down,
                            .repeat = down && key.input.repeat,
                            .modifiers = ModifiersOf(key.user),
                            .user = key.user};
    if (!down) {
        // hook이 누름을 받은 키의 뗌만 준다(조작이 받은 키의 뗌은 조작 몫이다).
        if (!interactionKeys_[index]) {
            return false;
        }

        interactionKeys_[index] = false;
        (void)interaction_->OnKey(given);
        return true;
    }

    // 카메라나 사각형을 끄는 중에 새로 누른 키는 조작 몫이다(비행 키와 도구 단축키가 겹친다). 그때
    // 누른 키는 단추를 놓은 뒤의 되풀이도 조작 몫이다 — hook이 가져가면 조작이 뗌을 못 받는다.
    if (!interactionKeys_[index] && (given.repeat || pressOpen_ || navigation_.AnyButtonDown())) {
        return false;
    }

    // hook이 받는 동안 초점을 옮기면(입력 칸을 엶) ReleaseInteractionKeys가 그 자리에서 뗌을 준다.
    // 그래서 부르기 전에 표시하고, 부른 뒤에는 다시 켜지 않는다.
    const bool held = interactionKeys_[index];
    interactionKeys_[index] = true;
    const bool taken = interaction_->OnKey(given);
    if (!held && !taken) {
        interactionKeys_[index] = false;
    }

    // 쥔 키의 되풀이를 놓았어도 뗌은 hook에 준다.
    return held || taken;
}

void EditorViewportView::ReleaseInteractionKeys(uint32 user) noexcept {
    for (usize index = 0; index < input::KeyCount; ++index) {
        if (!interactionKeys_[index]) {
            continue;
        }

        interactionKeys_[index] = false;
        if (interaction_ != nullptr) {
            (void)interaction_->OnKey(
                EditorViewportKey{.key = static_cast<input::Key>(index), .user = user});
        }
    }
}

void EditorViewportView::OpenPress(EditorViewportButton button,
                                   const ui::PointerEvent& event) noexcept {
    pressOpen_ = true;
    pressButton_ = button;
    pressPending_ = Vec2{};
    pressDragging_ = false;
    pressMixed_ = false;
    pressDoubleClick_ = button == EditorViewportButton::Left && event.clickCount >= 2;
    pressRevision_ = navigation_.Revision();
    user_ = event.userId;
    lastPointer_ = event.position;
}

void EditorViewportView::ClosePress() noexcept {
    if (marquee_ == MarqueeState::Active) {
        InvalidatePaint();
    }

    pressOpen_ = false;
    pressPending_ = Vec2{};
    pressDragging_ = false;
    pressMixed_ = false;
    pressDoubleClick_ = false;
    marquee_ = MarqueeState::None;
    marqueeStart_ = Vec2d{};
    marqueeEnd_ = Vec2d{};
}

bool EditorViewportView::AllowsMarquee(const EditorViewportModifiers& modifiers) const noexcept {
    // 원근은 Ctrl+Alt(Shift 무관 — UE FrustumSelect), 직교는 수정키 무관(UE BoxSelect)이다.
    if (navigation_.Camera().IsPerspective()) {
        return modifiers.control && modifiers.alt;
    }

    return true;
}

void EditorViewportView::HandMarqueeToCamera() noexcept {
    marquee_ = MarqueeState::None;
    marqueeStart_ = Vec2d{};
    marqueeEnd_ = Vec2d{};
    navigation_.ButtonDown(EditorViewportButton::Left);
}

Vec2d EditorViewportView::ClampToViewport(const Vec2d& pixel) const noexcept {
    const double maxX = math::Max(0.0, static_cast<double>(pixelSize_.x) - 1.0);
    const double maxY = math::Max(0.0, static_cast<double>(pixelSize_.y) - 1.0);
    return Vec2d(math::Clamp(pixel.x, 0.0, maxX), math::Clamp(pixel.y, 0.0, maxY));
}

bool EditorViewportView::AccumulatePress(Vec2 delta) noexcept {
    pressPending_ += delta;
    const double travel = static_cast<double>(pressPending_.Length());
    if (travel <= EditorViewportDragThreshold) {
        return false;
    }

    pressDragging_ = true;
    return true;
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

void EditorViewportView::TrackPointer(const Optional<EditorViewportPointer>& pointer) noexcept {
    IntVec2 pixel(-1, -1);
    if (pointer) {
        const Vec2d inside = ClampToViewport(pointer->pixel);
        pixel = IntVec2(static_cast<int32>(inside.x), static_cast<int32>(inside.y));
    }

    if (pixel == pointerPixel_) {
        return;
    }

    pointerPixel_ = pixel;
    if (Visualization().FollowsPointer()) {
        MarkChanged();
    }
}

SceneViewCamera EditorViewportView::ShownCamera() const noexcept {
    const EditorViewportCamera& camera = navigation_.Camera();
    SceneViewCamera shown;
    shown.location = camera.ViewLocation();
    shown.rotation = camera.ViewRotation();
    shown.fovDegrees = camera.fovDegrees;
    shown.size = pixelSize_;
    if (!camera.IsPerspective()) {
        // 배치 전이면 폭을 모르므로 한 픽셀의 길이만 남는다.
        shown.orthoWidth =
            camera.OrthoUnitsPerPixel() * static_cast<double>(pixelSize_.x > 0 ? pixelSize_.x : 1);
    }

    return shown;
}

Optional<IntVec2> EditorViewportView::PixelAt(Vec2 position) const noexcept {
    const Result<Box2<float>> bounds = GetGeometry().WindowBounds();
    if (!bounds) {
        return Optional<IntVec2>();
    }

    const Vec2 local = position - bounds.Value().min;
    const IntVec2 pixel(static_cast<int32>(math::Floor(local.x)),
                        static_cast<int32>(math::Floor(local.y)));
    const bool inside =
        pixel.x >= 0 && pixel.y >= 0 && pixel.x < pixelSize_.x && pixel.y < pixelSize_.y;
    return inside ? Optional<IntVec2>(pixel) : Optional<IntVec2>();
}

void EditorViewportView::LoseInteractionPress() noexcept {
    if (!interactionPress_) {
        return;
    }

    interactionPress_ = false;
    if (interaction_ != nullptr) {
        interaction_->OnPressLost();
    }
}

EditorViewportModifiers EditorViewportView::ModifiersOf(uint32 user) const noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr) {
        return {};
    }

    return EditorViewportModifiers{app->IsControlDown(user), app->IsShiftDown(user),
                                   app->IsAltDown(user), app->IsSuperDown(user)};
}

void EditorViewportView::SetKeepsDrawing(bool keeps) noexcept {
    if (keepsDrawing_ != keeps) {
        keepsDrawing_ = keeps;
        UpdateTimer();
    }
}

void EditorViewportView::SetUnlitOverride(bool overridden) noexcept {
    if (unlitOverride_ != overridden) {
        unlitOverride_ = overridden;
        MarkChanged();
    }
}

void EditorViewportView::MarkChanged() noexcept {
    redraw_.MarkChanged();
    InvalidatePaint();
    NotifyCamera();
}

void EditorViewportView::UpdateTimer() noexcept {
    const bool wanted = IsRealtime() || keepsDrawing_ || navigation_.NeedsTick();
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
    if (moved || IsRealtime() || keepsDrawing_) {
        InvalidatePaint();
    }

    NotifyCamera();
    // 콜백 안에서 자기 타이머를 놓아도 된다(Application은 약한 참조로 든다).
    UpdateTimer();
}

void EditorViewportView::NotifyCamera() noexcept {
    if (navigation_.Revision() != notifiedCamera_) {
        notifiedCamera_ = navigation_.Revision();
        onCameraChanged_.ExecuteIfBound();
    }
}

void EditorViewportView::AfterInput(uint64 revision) noexcept {
    if (navigation_.Revision() != revision) {
        InvalidatePaint();
    }

    NotifyCamera();
    UpdateTimer();
}

} // namespace rocks::editor
