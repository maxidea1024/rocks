#include <EditorViewport/EditorViewportNavigation.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 편집 viewport 카메라 조작이다(Docs/Design/RocksStrata 37.11절 3). 식은 UE 5.8
// EditorViewportClient.cpp(ConvertMovementToDragRot·InputAxisForOrbit·OnDollyPerspectiveCamera·
// OnChangeCameraSpeed·OnOrthoZoom·TranslateDelta·UpdateCameraMovement)와 CameraController.cpp를
// 따른다.
namespace rocks::editor {

namespace {

// pitch 한계(도 — UE 90 - KINDA_SMALL_NUMBER)다. 정확히 ±90이면 앞·위 축이 겹친다.
constexpr double NavigationPitchLimit = 90.0 - 1.0e-4;
// orbit 중심의 최소 거리(cm — 렌더 가까운 평면과 같다)다.
constexpr double NavigationMinOrbitDistance = 10.0;
// 옛 카메라 속도 테이블(UE EditorViewportClient.cpp CameraSpeeds)과 휠
// 배수(OnDollyPerspectiveCamera)다.
constexpr double NavigationScrollSpeeds[EditorViewportMaxScrollSpeed] = {0.033, 0.1, 0.33, 1.0,
                                                                         3.0,   8.0, 16.0, 32.0};
constexpr double NavigationScrollMultiplier = 32.0;
// 비행 중 휠 한 칸의 속도 변화 비율(UE OnChangeCameraSpeed)이다.
constexpr double NavigationSpeedWheelStep = 0.1;
// 직교 휠 한 칸의 확대 비율(UE OnOrthoZoom — 1 + 25 ÷ CAMERA_ZOOM_DAMPEN, 칸마다 한 번)과 끌기
// 확대 분모(CAMERA_ZOOM_DAMPEN — 픽셀)다.
constexpr double NavigationOrthoWheelRatio = 1.0 + 25.0 / 200.0;
constexpr double NavigationOrthoZoomDampen = 200.0;
// 비행 물리(UE FEditorCameraController 기본 설정)다.
constexpr double FlightAcceleration = 20000.0;
constexpr double FlightDamping = 10.0;
constexpr double FlightMaxDampingFactor = 0.75;
constexpr double FlightMaxDeltaSeconds = 1.0;
constexpr double FlightSmallNumber = 1.0e-4;
constexpr double FlightFovAcceleration = 1200.0;
constexpr double FlightFovDamping = 10.0;
constexpr double FlightFovRecoilSpeed = 10.0;
constexpr double FlightFovRecoilSnap = 0.1;

// 조작 키의 비트 번호다.
enum class NavigationKey : uint8 {
    Forward,
    Backward,
    Right,
    Left,
    WorldUp,
    WorldDown,
    LocalUp,
    LocalDown,
    FovOut,
    FovIn,
    ArrowUp,
    ArrowDown,
    ArrowRight,
    ArrowLeft,
    PageUp,
    PageDown,
    Count
};

// 키의 조작 비트다(조작 키가 아니면 Count). W·S·D·A·E·Q·R·F·Z·C는 UE 기본 묶음
// (FViewportNavigationCommands)이다.
NavigationKey NavigationKeyOf(input::Key key) noexcept {
    switch (key) {
    case input::Key::W:
        return NavigationKey::Forward;
    case input::Key::S:
        return NavigationKey::Backward;
    case input::Key::D:
        return NavigationKey::Right;
    case input::Key::A:
        return NavigationKey::Left;
    case input::Key::E:
        return NavigationKey::WorldUp;
    case input::Key::Q:
        return NavigationKey::WorldDown;
    case input::Key::R:
        return NavigationKey::LocalUp;
    case input::Key::F:
        return NavigationKey::LocalDown;
    case input::Key::Z:
        return NavigationKey::FovOut;
    case input::Key::C:
        return NavigationKey::FovIn;
    case input::Key::Up:
        return NavigationKey::ArrowUp;
    case input::Key::Down:
        return NavigationKey::ArrowDown;
    case input::Key::Right:
        return NavigationKey::ArrowRight;
    case input::Key::Left:
        return NavigationKey::ArrowLeft;
    case input::Key::PageUp:
        return NavigationKey::PageUp;
    case input::Key::PageDown:
        return NavigationKey::PageDown;
    default:
        return NavigationKey::Count;
    }
}

constexpr uint32 NavigationKeyBit(NavigationKey key) noexcept {
    return uint32{1} << static_cast<uint32>(key);
}

// 비행 켜짐에서만 쓰는 키(W·A·S·D 묶음)인가다.
constexpr bool IsFlightKey(NavigationKey key) noexcept {
    return static_cast<uint32>(key) <= static_cast<uint32>(NavigationKey::FovIn);
}

// 비행 키 비트 묶음이다(Forward–FovIn).
constexpr uint32 NavigationFlightKeyMask = NavigationKeyBit(NavigationKey::FovIn) * 2u - 1u;

constexpr uint8 ButtonBit(EditorViewportButton button) noexcept {
    return static_cast<uint8>(1u << static_cast<uint32>(button));
}

double ClampPitch(double pitch) noexcept {
    return math::Clamp(pitch, -NavigationPitchLimit, NavigationPitchLimit);
}

double ClampOrthoZoom(double zoom) noexcept {
    return math::Clamp(zoom, EditorViewportMinOrthoZoom, EditorViewportMaxOrthoZoom);
}

bool IsFiniteTransform(const EditorViewportTransform& transform) noexcept {
    return transform.location.IsFinite() && transform.rotation.IsFinite() &&
           transform.lookAt.IsFinite();
}

// UE ShouldOrbitCamera(bUseUE3OrbitControls 끔)다 — Alt만, Ctrl·Shift 없이.
constexpr bool IsOrbitModifiers(EditorViewportModifiers modifiers) noexcept {
    return modifiers.alt && !modifiers.control && !modifiers.shift;
}

} // namespace

Result<void> EditorViewportNavigation::SetCamera(const EditorViewportCamera& camera) noexcept {
    if (!IsFiniteTransform(camera.perspective) || !IsFiniteTransform(camera.ortho) ||
        !math::IsFinite(camera.fovDegrees) || !math::IsFinite(camera.orthoZoom)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    camera_ = camera;
    camera_.orthoZoom = ClampOrthoZoom(camera_.orthoZoom);
    camera_.fovDegrees =
        math::Clamp(camera_.fovDegrees, EditorViewportMinFov, EditorViewportMaxFov);
    camera_.perspective.rotation.pitch = ClampPitch(camera_.perspective.rotation.pitch);
    orbiting_ = false;
    StopMotion();
    cut_ = true;
    Changed();
    return Result<void>::Success();
}

void EditorViewportNavigation::SetViewportType(EditorViewportType type) noexcept {
    if (camera_.type == type) {
        return;
    }

    camera_.type = type;
    orbiting_ = false;
    StopMotion();
    cut_ = true;
    Changed();
}

Result<void> EditorViewportNavigation::SetFieldOfView(double degrees) noexcept {
    if (!math::IsFinite(degrees)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fovVelocity_ = 0.0;
    recoilFov_ = -1.0;
    const double clamped = math::Clamp(degrees, EditorViewportMinFov, EditorViewportMaxFov);
    if (camera_.fovDegrees != clamped) {
        camera_.fovDegrees = clamped;
        Changed();
    }

    return Result<void>::Success();
}

Result<void> EditorViewportNavigation::SetCameraSpeed(float speed) noexcept {
    if (!math::IsFinite(speed)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    cameraSpeed_ = math::Clamp(speed, EditorViewportMinCameraSpeed, EditorViewportMaxCameraSpeed);
    return Result<void>::Success();
}

Result<void> EditorViewportNavigation::SetMouseScrollCameraSpeed(uint32 step) noexcept {
    if (step < EditorViewportMinScrollSpeed || step > EditorViewportMaxScrollSpeed) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    scrollSpeed_ = step;
    return Result<void>::Success();
}

void EditorViewportNavigation::ButtonDown(EditorViewportButton button) noexcept {
    buttons_ = static_cast<uint8>(buttons_ | ButtonBit(button));
}

void EditorViewportNavigation::ButtonUp(EditorViewportButton button) noexcept {
    buttons_ = static_cast<uint8>(buttons_ & ~ButtonBit(button));
    if (buttons_ == 0) {
        orbiting_ = false;
    }
}

bool EditorViewportNavigation::IsButtonDown(EditorViewportButton button) const noexcept {
    return (buttons_ & ButtonBit(button)) != 0;
}

bool EditorViewportNavigation::AnyButtonDown() const noexcept {
    return buttons_ != 0;
}

void EditorViewportNavigation::MouseMove(Vec2 delta, EditorViewportModifiers modifiers) noexcept {
    if (buttons_ == 0 || !math::IsFinite(delta.x) || !math::IsFinite(delta.y)) {
        return;
    }

    // UE 마우스 Y는 위가 +다.
    const double dx = delta.x;
    const double dy = -static_cast<double>(delta.y);
    if (dx == 0.0 && dy == 0.0) {
        return;
    }

    const bool left = IsButtonDown(EditorViewportButton::Left);
    const bool right = IsButtonDown(EditorViewportButton::Right);
    const bool middle = IsButtonDown(EditorViewportButton::Middle);
    if (!camera_.IsPerspective()) {
        orbiting_ = false;
        // Ctrl 끌기는 카메라를 움직이지 않는다(UE ShouldPanOrDollyCamera — 물체 회전·선택 몫).
        if (modifiers.control) {
            return;
        }

        if (left && right) {
            // 왼쪽+오른쪽 = 확대다(UE TranslateDelta·MoveViewportCamera — 픽셀 그대로, 위로 끌면
            // 확대 값이 커져 멀어진다).
            if (dy != 0.0) {
                const double ratio = 1.0 + math::Abs(dy) / NavigationOrthoZoomDampen;
                camera_.orthoZoom = ClampOrthoZoom(dy > 0.0 ? camera_.orthoZoom * ratio
                                                            : camera_.orthoZoom / ratio);
                Changed();
            }
        } else if (right) {
            MoveOrtho(dx, dy);
        }

        // 왼쪽만은 marquee 선택(ST9c)이고 가운데는 UE 직교에서 카메라를 움직이지 않는다.
        return;
    }

    if (IsOrbitModifiers(modifiers)) {
        Orbit(dx, dy);
        return;
    }

    orbiting_ = false;
    // Ctrl 끌기(Alt·Shift와 함께여도)는 카메라를 움직이지 않는다(UE ShouldPanOrDollyCamera).
    if (modifiers.control) {
        return;
    }

    const double speed = cameraSpeed_;
    const Rotator<double>& rotation = camera_.perspective.rotation;
    const double yaw = math::DegreesToRadians(rotation.yaw);
    if (left && !right) {
        // 수평 앞뒤 이동과 좌우 회전이다.
        MovePerspective(Vec3d(math::Cos(yaw) * dy, math::Sin(yaw) * dy, 0.0) * speed, 0.0,
                        dx * EditorViewportMouseSensitivity);
    } else if (middle) {
        // 카메라 기준 평행 이동이다(bWorldSpaceVerticalPan 끔). 반전 설정은 방향만 뒤집는다
        // (37.15절 2).
        const double direction = invertMiddleMousePan_ ? -1.0 : 1.0;
        MovePerspective(rotation.RotateVector(Vec3d(0.0, dx, dy)) * (speed * direction), 0.0, 0.0);
    } else if (left && right) {
        // 세계 평행 이동이다.
        MovePerspective(Vec3d(-dx * math::Sin(yaw), dx * math::Cos(yaw), dy) * speed, 0.0, 0.0);
    } else if (right) {
        // 둘러보기다.
        MovePerspective(Vec3d(), dy * EditorViewportMouseSensitivity,
                        dx * EditorViewportMouseSensitivity);
    }
}

void EditorViewportNavigation::Wheel(float notches, Vec2 cursor, Vec2 viewSize,
                                     EditorViewportModifiers modifiers) noexcept {
    if (!math::IsFinite(notches) || notches == 0.0f) {
        return;
    }

    const double steps = notches;
    if (camera_.IsPerspective()) {
        if (IsFlightActive(modifiers)) {
            // 비행 중 휠은 속도를 바꾼다(카메라는 그대로다).
            const double speed = cameraSpeed_ + cameraSpeed_ * NavigationSpeedWheelStep * steps;
            cameraSpeed_ = static_cast<float>(
                math::Clamp(speed, static_cast<double>(EditorViewportMinCameraSpeed),
                            static_cast<double>(EditorViewportMaxCameraSpeed)));
            return;
        }

        // 앞뒤 당기기다(LookAt은 그대로 — UE dolly).
        const double distance =
            steps * NavigationScrollSpeeds[scrollSpeed_ - 1] * NavigationScrollMultiplier;
        camera_.perspective.location += camera_.perspective.rotation.Vector() * distance;
        Changed();
        return;
    }

    const double oldZoom = camera_.orthoZoom;
    // 한 이벤트에 여러 칸이면 칸마다 곱한다(UE는 칸마다 OnOrthoZoom을 부른다).
    const double ratio = platform::PlatformMath::Pow(NavigationOrthoWheelRatio, math::Abs(steps));
    const double newZoom = ClampOrthoZoom(steps > 0.0 ? oldZoom / ratio : oldZoom * ratio);
    // 포인터 아래 점을 고정한다(bCenterZoomAroundCursor 기본 켬).
    if (viewSize.x > 0.0f && viewSize.y > 0.0f && math::IsFinite(cursor.x) &&
        math::IsFinite(cursor.y)) {
        const EditorViewportAxes axes = EditorViewportAxesOf(camera_.ViewRotation());
        const double unitsPerPixel = camera_.OrthoUnitsPerPixel();
        const Vec3d offset = (axes.right * (static_cast<double>(cursor.x) - viewSize.x * 0.5) +
                              axes.up * (viewSize.y * 0.5 - static_cast<double>(cursor.y))) *
                             unitsPerPixel;
        camera_.ortho.location += offset * (1.0 - newZoom / oldZoom);
    }

    camera_.orthoZoom = newZoom;
    Changed();
}

bool EditorViewportNavigation::KeyDown(input::Key key, EditorViewportModifiers modifiers) noexcept {
    const NavigationKey navigation = NavigationKeyOf(key);
    if (navigation == NavigationKey::Count) {
        return false;
    }

    // 쓰지 않는 키도 눌림 상태는 기억한다(UE Viewport KeyState — W를 누른 채 오른쪽 단추를 누르면
    // 비행이 바로 앞으로 간다).
    const uint32 bit = NavigationKeyBit(navigation);
    keys_ |= bit;
    const bool handled = IsFlightKey(navigation) ? IsFlightActive(modifiers)
                                                 : camera_.IsPerspective() && !modifiers.Any();
    if (handled) {
        handledKeys_ |= bit;
    }

    return handled;
}

bool EditorViewportNavigation::KeyUp(input::Key key) noexcept {
    const NavigationKey navigation = NavigationKeyOf(key);
    if (navigation == NavigationKey::Count) {
        return false;
    }

    // 누름을 조작이 가져간 키만 놓기도 가져간다(나머지는 다른 처리기 몫이다).
    const uint32 bit = NavigationKeyBit(navigation);
    const bool handled = (handledKeys_ & bit) != 0;
    keys_ &= ~bit;
    handledKeys_ &= ~bit;
    return handled;
}

void EditorViewportNavigation::ReleaseAll() noexcept {
    buttons_ = 0;
    keys_ = 0;
    handledKeys_ = 0;
    orbiting_ = false;
}

void EditorViewportNavigation::StopFlight() noexcept {
    ReleaseAll();
    if (recoilFov_ >= 0.0 && camera_.fovDegrees != recoilFov_) {
        camera_.fovDegrees = recoilFov_;
        Changed();
    }

    StopMotion();
}

bool EditorViewportNavigation::IsFlightActive(EditorViewportModifiers modifiers) const noexcept {
    if (!camera_.IsPerspective() || modifiers.Any()) {
        return false;
    }

    return IsButtonDown(EditorViewportButton::Left) || IsButtonDown(EditorViewportButton::Right) ||
           IsButtonDown(EditorViewportButton::Middle);
}

bool EditorViewportNavigation::Tick(double seconds, EditorViewportModifiers modifiers) noexcept {
    // 원근에서 orbit 수정키(Alt만)가 아닐 때만 돈다(UE UpdateCameraMovement — !ShouldOrbitCamera).
    if (!camera_.IsPerspective() || IsOrbitModifiers(modifiers) || !math::IsFinite(seconds)) {
        return false;
    }

    const double dt = math::Clamp(seconds, 0.0, FlightMaxDeltaSeconds);
    const bool flightInput = IsFlightActive(modifiers);
    const bool unmodified = !modifiers.Any();
    const bool flightKeys = unmodified && flightInput;
    const auto held = [this](NavigationKey key) noexcept {
        return (keys_ & NavigationKeyBit(key)) != 0;
    };

    const auto axis = [&](bool plus, bool minus) noexcept {
        return (plus ? 1.0 : 0.0) - (minus ? 1.0 : 0.0);
    };

    const double forward = axis((flightKeys && held(NavigationKey::Forward)) ||
                                    (unmodified && held(NavigationKey::ArrowUp)),
                                (flightKeys && held(NavigationKey::Backward)) ||
                                    (unmodified && held(NavigationKey::ArrowDown)));
    const double rightward = axis((flightKeys && held(NavigationKey::Right)) ||
                                      (unmodified && held(NavigationKey::ArrowRight)),
                                  (flightKeys && held(NavigationKey::Left)) ||
                                      (unmodified && held(NavigationKey::ArrowLeft)));
    const double worldUp = axis((flightKeys && held(NavigationKey::WorldUp)) ||
                                    (unmodified && held(NavigationKey::PageUp)),
                                (flightKeys && held(NavigationKey::WorldDown)) ||
                                    (unmodified && held(NavigationKey::PageDown)));
    const double localUp = axis(flightKeys && held(NavigationKey::LocalUp),
                                flightKeys && held(NavigationKey::LocalDown));
    const double zoom =
        axis(flightKeys && held(NavigationKey::FovOut), flightKeys && held(NavigationKey::FovIn));
    const bool anyImpulse =
        forward != 0.0 || rightward != 0.0 || worldUp != 0.0 || localUp != 0.0 || zoom != 0.0;

    EditorViewportTransform& transform = camera_.perspective;
    const Vec3d oldLocation = transform.location;
    const double oldFov = camera_.fovDegrees;
    const double lookDistance = (transform.lookAt - transform.location).Length();

    // 이동(UE UpdatePosition — 물리 이동).
    const Vec3d impulse = transform.rotation.RotateVector(Vec3d(forward, rightward, localUp)) +
                          Vec3d(0.0, 0.0, worldUp);
    velocity_ += impulse * (FlightAcceleration * cameraSpeed_ * dt);
    velocity_ -= velocity_ * math::Min(FlightDamping * dt, FlightMaxDampingFactor);
    if (velocity_.Length() < FlightSmallNumber) {
        velocity_ = Vec3d();
    }

    transform.location += velocity_ * dt;

    // 화각(UE UpdateFOV·ApplyRecoil).
    if (zoom != 0.0 && recoilFov_ < 0.0) {
        recoilFov_ = camera_.fovDegrees;
    }

    fovVelocity_ += zoom * FlightFovAcceleration * dt;
    fovVelocity_ -= fovVelocity_ * math::Min(FlightFovDamping * dt, FlightMaxDampingFactor);
    if (math::Abs(fovVelocity_) < FlightSmallNumber) {
        fovVelocity_ = 0.0;
    }

    camera_.fovDegrees = math::Clamp(camera_.fovDegrees + fovVelocity_ * dt, EditorViewportMinFov,
                                     EditorViewportMaxFov);
    if (recoilFov_ >= 0.0 && !anyImpulse && !flightInput) {
        fovVelocity_ = 0.0;
        const double distance = math::Abs(camera_.fovDegrees - recoilFov_);
        if (distance > FlightFovRecoilSnap) {
            const double step = distance * dt * FlightFovRecoilSpeed;
            camera_.fovDegrees += camera_.fovDegrees < recoilFov_ ? step : -step;
        } else {
            camera_.fovDegrees = recoilFov_;
            recoilFov_ = -1.0;
        }
    }

    const bool moved = !(transform.location == oldLocation);
    if (!moved && camera_.fovDegrees == oldFov) {
        return false;
    }

    if (moved) {
        // LookAt은 같은 거리로 카메라 앞에 둔다(UE MoveViewportPerspectiveCamera).
        transform.lookAt = transform.location + transform.rotation.Vector() * lookDistance;
    }

    Changed();
    return true;
}

bool EditorViewportNavigation::NeedsTick() const noexcept {
    if (!camera_.IsPerspective()) {
        return false;
    }

    // 비행 키는 단추가 눌려 비행할 수 있을 때만 깨운다(그냥 누른 W로 빈 프레임을 돌리지 않는다).
    const bool liveKeys = (keys_ & ~NavigationFlightKeyMask) != 0 ||
                          ((keys_ & NavigationFlightKeyMask) != 0 && buttons_ != 0);
    return liveKeys || !(velocity_ == Vec3d()) || fovVelocity_ != 0.0 || recoilFov_ >= 0.0;
}

bool EditorViewportNavigation::TakeCut() noexcept {
    const bool cut = cut_;
    cut_ = false;
    return cut;
}

void EditorViewportNavigation::Changed() noexcept {
    ++revision_;
}

void EditorViewportNavigation::StopMotion() noexcept {
    velocity_ = Vec3d();
    fovVelocity_ = 0.0;
    recoilFov_ = -1.0;
}

void EditorViewportNavigation::MovePerspective(const Vec3d& drag, double pitchDelta,
                                               double yawDelta) noexcept {
    EditorViewportTransform& transform = camera_.perspective;
    const double lookDistance = (transform.lookAt - transform.location).Length();
    transform.location += drag;
    transform.rotation.pitch = ClampPitch(transform.rotation.pitch + pitchDelta);
    transform.rotation.yaw = Rotator<double>::NormalizeAxis(transform.rotation.yaw + yawDelta);
    // LookAt은 같은 거리로 카메라 앞에 둔다(UE MoveViewportPerspectiveCamera).
    transform.lookAt = transform.location + transform.rotation.Vector() * lookDistance;
    Changed();
}

void EditorViewportNavigation::BeginOrbit() noexcept {
    // LookAt을 카메라 앞 직선에 다시 놓는다(앞뒤 휠이 LookAt을 지나쳐도 중심이 뒤에 생기지 않게).
    EditorViewportTransform& transform = camera_.perspective;
    const Vec3d forward = transform.rotation.Vector();
    const double distance =
        math::Max(Dot(transform.lookAt - transform.location, forward), NavigationMinOrbitDistance);
    transform.lookAt = transform.location + forward * distance;
    orbiting_ = true;
}

void EditorViewportNavigation::Orbit(double dx, double dy) noexcept {
    if (!orbiting_) {
        BeginOrbit();
    }

    const bool left = IsButtonDown(EditorViewportButton::Left);
    const bool right = IsButtonDown(EditorViewportButton::Right);
    const bool middle = IsButtonDown(EditorViewportButton::Middle);
    EditorViewportTransform& transform = camera_.perspective;
    const double distance = (transform.lookAt - transform.location).Length();
    if (right || (left && middle)) {
        // 당기기다(UE IsOrbitZoomMode — LookAt을 지나지 않는다).
        const double amount = math::Min((dx - dy) * cameraSpeed_, distance);
        transform.location += transform.rotation.Vector() * amount;
    } else if (middle) {
        // LookAt과 카메라를 카메라 축으로 옮긴다(UE IsOrbitPanMode).
        const EditorViewportAxes axes = EditorViewportAxesOf(transform.rotation);
        const Vec3d move = (axes.right * dx + axes.up * dy) * cameraSpeed_;
        transform.location += move;
        transform.lookAt += move;
    } else if (left) {
        // LookAt 둘레를 돈다(UE IsOrbitRotationMode — 위로 끌면 카메라가 아래로 돌아 올려다본다,
        // ComputeOrbitMatrix 기준. 37.11절 개정 17).
        transform.rotation.yaw = Rotator<double>::NormalizeAxis(
            transform.rotation.yaw + dx * EditorViewportMouseSensitivity);
        transform.rotation.pitch =
            ClampPitch(transform.rotation.pitch + dy * EditorViewportMouseSensitivity);
        transform.location = transform.lookAt - transform.rotation.Vector() * distance;
    } else {
        return;
    }

    Changed();
}

void EditorViewportNavigation::MoveOrtho(double dx, double dy) noexcept {
    // 화면을 잡아 끈다(UE bPanMovesCanvas — 내용이 포인터를 따라간다).
    const EditorViewportAxes axes = EditorViewportAxesOf(camera_.ViewRotation());
    camera_.ortho.location += (axes.right * -dx - axes.up * dy) * camera_.OrthoUnitsPerPixel();
    Changed();
}

bool EditorViewportNavigation::IsKeyDown(input::Key key) const noexcept {
    const NavigationKey navigation = NavigationKeyOf(key);
    return navigation != NavigationKey::Count && (keys_ & NavigationKeyBit(navigation)) != 0;
}

} // namespace rocks::editor
