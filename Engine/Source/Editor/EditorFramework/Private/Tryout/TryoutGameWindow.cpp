#include "TryoutGameWindow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Rendering/SceneViewTarget.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Window/WindowTitleBar.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 창을 놓을 모니터를 읽지 못한 플랫폼에서 크기 설정이 0일 때 쓰는 화면 크기다.
constexpr IntRect TryoutFallbackArea{{0, 0}, {1706, 960}};
// 자리와 크기를 맞춰 보는 횟수다. 옮긴 창이 다른 배율의 모니터에 걸치면 한 번 더 맞춘다.
constexpr uint32 TryoutFitAttempts = 2;

IntVec2 ScaledPixels(float x, float y, float scale) noexcept {
    return {static_cast<int32>(math::Round(x * scale)), static_cast<int32>(math::Round(y * scale))};
}

// window의 client 지점이 놓인 모니터의 작업 영역이다(바탕 화면 좌표).
Result<IntRect> DesktopWorkArea(const platform::Window& window, IntVec2 point) noexcept {
    const auto work = window.WorkAreaAt(point);
    if (!work) {
        return Result<IntRect>::Failure(work.Error());
    }

    const auto low = window.ClientToDesktop(work.Value().min);
    const auto high = window.ClientToDesktop(work.Value().max);
    if (!low || !high) {
        return Result<IntRect>::Failure(!low ? low.Error() : high.Error());
    }

    return Result<IntRect>::Success(IntRect{low.Value(), high.Value()});
}

// 바탕 화면의 point가 어느 모니터의 작업 영역 안인지다.
bool IsOnWorkArea(const platform::Window& window, IntVec2 point) noexcept {
    const auto client = window.DesktopToClient(point);
    if (!client) {
        return false;
    }

    const auto work = DesktopWorkArea(window, client.Value());
    return work && point.x >= work.Value().min.x && point.y >= work.Value().min.y &&
           point.x < work.Value().max.x && point.y < work.Value().max.y;
}

} // namespace

TryoutGameWindow::TryoutGameWindow(Allocator& allocator) noexcept
    : allocator_(allocator), viewports_(allocator) {
}

TryoutGameWindow::~TryoutGameWindow() noexcept {
    Detach();
}

Result<void> TryoutGameWindow::Open(ui::UiWindowSet& windows, const Args& args) noexcept {
    if (IsOpen()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 앞 세션의 창은 그 바퀴 끝에 빠진다. 모달 프레임처럼 닫기를 처리하지 않은 바퀴면 남아 있다.
    Detach();
    if (windows.Primary() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    windows_ = &windows;
    auto content = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    // 게임 화면이 서기 전과 뗀 뒤에는 검은 바탕이다.
    if (auto styled =
            content.Value()->SetStyleBrush(ui::StyleBrush::Color(LinearColor{0, 0, 0, 1}));
        !styled) {
        return styled;
    }

    auto native = MakeWindow(args);
    if (!native) {
        return Result<void>::Failure(native.Error());
    }

    // 게임 화면이 이미 있으면 Add가 바로 이 창에 놓는다.
    content_ = content.Value();
    if (auto added = viewports_.Add(*this); !added) {
        content_.Reset();
        return added;
    }

    auto window = windows.Add(Move(native.Value()), content.Value(), args.title);
    if (!window) {
        viewports_.Remove(*this);
        content_.Reset();
        return Result<void>::Failure(window.Error());
    }

    window_ = window.Value();
    stage_ = Stage::Fitting;
    fits_ = 0;
    closing_ = false;
    if (args.commands) {
        if (auto attached = window_->App().AddWindowCommands(args.commands); attached) {
            commands_ = args.commands;
        } else {
            Log::Warning(LogEditorFramework,
                         "The Tryout window has no PlayWorld shortcuts ({Error})",
                         ErrorCodeName(attached.Error()));
        }
    }

    return Result<void>::Success();
}

Result<UniquePtr<platform::Window>> TryoutGameWindow::MakeWindow(const Args& args) noexcept {
    platform::Window& primary = windows_->Primary()->NativeWindow();
    const ui::WindowStyle& style = ui::DefaultWindowStyle();
    float titleHeight = 0.0f;
    if (auto label = windows_->MakeTitle(args.title, style.title.font); label && label.Value()) {
        (void)label.Value()->Prepass(1);
        titleHeight = label.Value()->GetDesiredSize().y;
    }

    // 둘레는 주 창의 배율로 어림하고, 첫 배치 뒤에 실제 둘레로 맞춘다(FitContent).
    const Vec4 inset = style.borderPadding + style.contentPadding;
    const float barHeight = ui::WindowTitleBar::DesiredHeight(style, titleHeight);
    const float scale = math::Max(primary.DpiScale(), 0.1f);
    const TryoutWindowFrame frame{.leading = ScaledPixels(inset.x, inset.y + barHeight, scale),
                                  .trailing = ScaledPixels(inset.z, inset.w, scale)};
    // 주 창이 있는 모니터에 연다. 최소화한 주 창의 가운데는 그 모니터로 풀린다.
    const auto work = DesktopWorkArea(primary, IntVec2{static_cast<int32>(primary.Width() / 2),
                                                       static_cast<int32>(primary.Height() / 2)});
    const IntRect area = work ? work.Value() : TryoutFallbackArea;
    const bool visible = work && IsOnWorkArea(primary, args.settings.newWindowPosition);
    const bool placed = visible && !IsTryoutWindowCentered(args.settings);
    TryoutWindowPlacement place =
        args.besidePrevious && !placed
            ? PlaceNextTryoutWindow({args.settings.newWindowWidth, args.settings.newWindowHeight},
                                    args.previous, area, frame)
            : PlaceTryoutWindow(args.settings, area, frame, visible);
    if (args.besidePrevious && placed) {
        // 기억한 뒤 크기 설정이 바뀌었을 수 있다(UE FitWindowPositionToWorkArea).
        const auto client = primary.DesktopToClient(place.position);
        const auto kept = client ? DesktopWorkArea(primary, client.Value())
                                 : Result<IntRect>::Failure(client.Error());
        place = KeepTryoutWindowInside(place, kept ? kept.Value() : area, frame);
    }

    wanted_ = place.size;
    wantedPosition_ = work ? Optional<IntVec2>(place.position) : Optional<IntVec2>();

    platform::WindowDesc desc;
    // 집합이 첫 바퀴에 args.title을 창의 언어로 풀어 넣는다. 그때까지 창은 숨어 있다.
    desc.title = "Tryout";
    desc.width = static_cast<uint32>(math::Max(
        static_cast<float>(place.size.x + frame.leading.x + frame.trailing.x) / scale, 1.0f));
    desc.height = static_cast<uint32>(math::Max(
        static_cast<float>(place.size.y + frame.leading.y + frame.trailing.y) / scale, 1.0f));
    desc.visible = false;
    desc.icons = windows_->WindowIcons();
    desc.frame = platform::WindowFrame::Custom;
    if (work) {
        desc.useDesktopPosition = true;
        desc.positionClientOrigin = true;
        desc.desktopPosition = {place.position.x - frame.leading.x,
                                place.position.y - frame.leading.y};
    } else {
        desc.centerInWorkArea = true;
    }

    // UE도 이 설정을 켰을 때만 주 창의 자식 창이다. 끄면 작업 표시줄에 따로 선다.
    if (args.settings.newWindowAlwaysOnTop) {
        desc.owner = &primary;
    }

    const auto make = [this](const platform::WindowDesc& wanted) noexcept {
        return maker_.IsBound() ? maker_.Execute(allocator_, wanted)
                                : platform::Window::Create(allocator_, wanted);
    };
    auto window = make(desc);
    // 직접 그린 테두리를 지원하지 않는 플랫폼은 OS 테두리로 연다.
    if (!window && window.Error() == ErrorCode::Unsupported) {
        desc.frame = platform::WindowFrame::System;
        desc.width = static_cast<uint32>(math::Max(place.size.x / scale, 1.0f));
        desc.height = static_cast<uint32>(math::Max(place.size.y / scale, 1.0f));
        desc.desktopPosition = place.position;
        window = make(desc);
    }

    return window;
}

Optional<TryoutWindowPlacement> TryoutGameWindow::Close() noexcept {
    if (!IsOpen()) {
        return {};
    }

    Optional<TryoutWindowPlacement> last;
    const platform::Window& native = window_->NativeWindow();
    const IntVec2 size = ContentPixels();
    // 맞추기 앞에 끝난 창의 크기는 청한 것도, 사용자가 정한 것도 아니다.
    if (stage_ == Stage::Shown && size.x > 0 && size.y > 0 && !native.IsMinimized() &&
        !native.IsMaximized()) {
        if (const auto desktop = native.ClientToDesktop(ContentOffset()); desktop) {
            last = TryoutWindowPlacement{.size = size, .position = desktop.Value()};
        }
    }

    // 게임 화면이 남았으면 여기서 떼인다.
    viewports_.Remove(*this);
    if (commands_) {
        window_->App().RemoveWindowCommands(*commands_);
        commands_.Reset();
    }

    closing_ = true;
    // 닫는 차례를 바로 돈다.
    platform::WakeMessageWait();
    return last;
}

void TryoutGameWindow::Detach() noexcept {
    (void)Close();
    if (window_ != nullptr) {
        // OnRemoved가 나머지를 놓는다. listener가 없는 집합(시험)이면 여기서 놓는다.
        ui::UiWindow& window = *window_;
        windows_->Remove(window);
        OnRemoved(window);
    }

    windows_ = nullptr;
}

void TryoutGameWindow::OnRemoved(const ui::UiWindow& window) noexcept {
    if (window_ != &window) {
        return;
    }

    viewports_.Remove(*this);
    window_ = nullptr;
    content_.Reset();
    commands_.Reset();
    closing_ = false;
}

void TryoutGameWindow::Tick() noexcept {
    if (!IsOpen()) {
        return;
    }

    switch (stage_) {
    case Stage::Fitting:
        if (const IntVec2 size = ContentPixels(); size.x <= 0 || size.y <= 0) {
            return;
        }

        if (fits_ < TryoutFitAttempts && FitContent()) {
            ++fits_;
            return;
        }

        stage_ = Stage::Settling;
        fittedScale_ = window_->NativeWindow().DpiScale();
        if (!windows_->AreWindowsHidden()) {
            window_->NativeWindow().ShowAndActivate();
        }

        return;
    case Stage::Settling:
        stage_ = Stage::Shown;
        if (window_->NativeWindow().DpiScale() != fittedScale_) {
            (void)FitContent();
        }

        return;
    case Stage::Shown:
        return;
    }
}

IntVec2 TryoutGameWindow::ContentPixels() const noexcept {
    if (!content_) {
        return {};
    }

    const ui::Geometry geometry = content_->GetGeometry();
    return SceneViewPixelSize(geometry.size, SceneViewLayoutScale(geometry));
}

IntVec2 TryoutGameWindow::ContentOffset() const noexcept {
    const Vec2 origin = content_->GetGeometry().layout.Apply(Vec2{});
    return ScaledPixels(origin.x, origin.y, 1.0f);
}

bool TryoutGameWindow::FitContent() noexcept {
    platform::Window& native = window_->NativeWindow();
    const IntVec2 size = ContentPixels();
    const IntVec2 offset = ContentOffset();
    const auto origin = native.ClientToDesktop({});
    if (!origin) {
        return false;
    }

    // 둘레의 실제 두께는 창이 놓인 모니터의 배율을 따른다. 자리는 게임 화면 칸의 것이라 그 두께가
    // 달라져도 닫을 때 적는 자리가 같다.
    IntVec2 from = origin.Value();
    if (wantedPosition_) {
        from = {wantedPosition_->x - offset.x, wantedPosition_->y - offset.y};
        // 제목 막대가 화면 위로 나가면 창을 끌 수 없다.
        const auto client = native.DesktopToClient(*wantedPosition_);
        const auto work = client ? DesktopWorkArea(native, client.Value())
                                 : Result<IntRect>::Failure(client.Error());
        if (work) {
            from.y = math::Max(from.y, work.Value().min.y);
        }
    }

    if (size == wanted_ && from == origin.Value()) {
        return false;
    }

    const IntVec2 to{from.x + math::Max(static_cast<int32>(native.Width()) + wanted_.x - size.x, 1),
                     from.y +
                         math::Max(static_cast<int32>(native.Height()) + wanted_.y - size.y, 1)};
    if (auto fitted = native.SetClientArea(IntRect{from, to}); !fitted) {
        Log::Warning(LogEditorFramework,
                     "The Tryout window could not take the size {Width}x{Height} ({Error})",
                     wanted_.x, wanted_.y, ErrorCodeName(fitted.Error()));
        return false;
    }

    return true;
}

Result<void> TryoutGameWindow::ShowTryoutView(const SharedPtr<ui::Element>& view,
                                              const SharedPtr<ui::Element>&) noexcept {
    if (auto added = content_->TryAddChild(view); !added) {
        return added;
    }

    view_ = view;
    return Result<void>::Success();
}

void TryoutGameWindow::HideTryoutView() noexcept {
    if (view_ && content_) {
        (void)content_->RemoveChild(*view_);
    }

    view_.Reset();
}

} // namespace rocks::editor
