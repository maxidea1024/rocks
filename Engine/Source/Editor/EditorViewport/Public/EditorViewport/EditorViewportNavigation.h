#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <Input/InputTypes.h>

namespace rocks::editor {

// 조작이 보는 마우스 단추다(UE 왼쪽·오른쪽·가운데).
enum class EditorViewportButton : uint8 {
    Left,
    Right,
    Middle
};

// 입력 순간의 수정키 상태다.
struct EditorViewportModifiers {
    bool control = false;
    bool shift = false;
    bool alt = false;
    // Windows 키나 Mac Cmd다.
    bool super = false;

    bool Any() const noexcept {
        return control || shift || alt || super;
    }
};

// 마우스 감도(도/픽셀 — UE MouseSensitivty)다.
inline constexpr double EditorViewportMouseSensitivity = 0.2;
// 카메라 속도 기본값과 범위다(UE FEditorViewportCameraSpeedSettings CurrentSpeed·AbsoluteMinSpeed·
// AbsoluteMaxSpeed).
inline constexpr float EditorViewportDefaultCameraSpeed = 1.0f;
inline constexpr float EditorViewportMinCameraSpeed = 0.00001f;
inline constexpr float EditorViewportMaxCameraSpeed = 10000.0f;
// 원근 휠 속도 단계 기본값과 범위다(UE MouseScrollCameraSpeed 1–8, 기본 5 — 옛 속도 테이블의 단계).
inline constexpr uint32 EditorViewportDefaultScrollSpeed = 5;
inline constexpr uint32 EditorViewportMinScrollSpeed = 1;
inline constexpr uint32 EditorViewportMaxScrollSpeed = 8;
// 원근 화각 범위(도)다(UE FOV 메뉴 [5, 170] — 비행 화각 움직임·SetFieldOfView·툴바 칸이 같이 쓴다).
inline constexpr double EditorViewportMinFov = 5.0;
inline constexpr double EditorViewportMaxFov = 170.0;

// 편집 viewport 카메라 조작이다(Docs/Design/RocksStrata 37.11절 3 — UE FEditorViewportClient의
// 끌기· orbit·휠·비행과 FEditorCameraController 물리). UI를 모르는 상태 기계라 시험이 이벤트 열로
// 돌린다. 요소(EditorViewportView)가 포인터·키·프레임 시간을 넘기고 Camera()로 view를 채운다.
//
// 좌표: 포인터 이동량은 물리 픽셀이고 창 좌표처럼 아래가 +다(안에서 UE 마우스 Y — 위 + — 로
// 바꾼다). 휠은 칸 수이고 위로 굴리면 +다.
//
// 사용 예:
//   EditorViewportNavigation navigation;
//   navigation.ButtonDown(EditorViewportButton::Right);
//   navigation.MouseMove(Vec2(10, 0), {});          // yaw += 2°
//   (void)navigation.KeyDown(input::Key::W, {});    // 오른쪽 단추를 누른 동안 비행 앞으로
//   navigation.Tick(1.0 / 60.0, {});
//   navigation.ButtonUp(EditorViewportButton::Right);
//   const bool cut = navigation.TakeCut();
class ROCKS_EDITORVIEWPORT_API EditorViewportNavigation final {
public:
    EditorViewportNavigation() noexcept = default;

    const EditorViewportCamera& Camera() const noexcept {
        return camera_;
    }

    // 카메라를 통째로 바꾼다(Frame Selected·툴바 화각·복원). 확대·화각·pitch를 범위로 자르고
    // 비행 속도를 멈춘다. 다음 view는 cut이다. 위치·회전·LookAt·화각·확대 중 유한하지 않은
    // 값이 있으면 InvalidArgument(바꾸지 않는다).
    Result<void> SetCamera(const EditorViewportCamera& camera) noexcept;
    // 보기 종류를 바꾼다(같으면 아무 일도 없다). 다음 view는 cut이다.
    void SetViewportType(EditorViewportType type) noexcept;
    // 원근 화각(도)만 바꾼다(툴바 Field of View — 37.12절 6). [5, 170]으로 자르고 화각
    // 비행·되돌림을 멈춘다. cut이 아니다. 유한하지 않으면 InvalidArgument(바꾸지 않는다).
    Result<void> SetFieldOfView(double degrees) noexcept;

    float CameraSpeed() const noexcept {
        return cameraSpeed_;
    }

    // 비행·끌기 속도다. 범위 밖은 자른다. 유한하지 않으면 InvalidArgument(바꾸지 않는다).
    Result<void> SetCameraSpeed(float speed) noexcept;

    uint32 MouseScrollCameraSpeed() const noexcept {
        return scrollSpeed_;
    }

    // 원근 휠 속도 단계다(1–8). 범위 밖은 InvalidArgument다.
    Result<void> SetMouseScrollCameraSpeed(uint32 step) noexcept;

    bool InvertMiddleMousePan() const noexcept {
        return invertMiddleMousePan_;
    }

    // 가운데 끌기 반전이다(Docs/Design/RocksStrata 37.15절 2 — UE bInvertMiddleMousePan, 기본 끔).
    // 켜면 원근 가운데 끌기(orbit 아님)의 평행 이동이 반대 방향이다. Alt + 가운데(orbit 평행
    // 이동)·왼쪽+오른쪽·직교 끌기는 그대로다. 레벨 viewport가 사용자 설정에서 넣는다.
    void SetInvertMiddleMousePan(bool invert) noexcept {
        invertMiddleMousePan_ = invert;
    }

    void ButtonDown(EditorViewportButton button) noexcept;
    void ButtonUp(EditorViewportButton button) noexcept;
    bool IsButtonDown(EditorViewportButton button) const noexcept;
    bool AnyButtonDown() const noexcept;

    // 눌린 단추로 포인터 이동을 카메라 변화로 옮긴다(단추가 없으면 아무 일도 없다).
    void MouseMove(Vec2 delta, EditorViewportModifiers modifiers) noexcept;
    // 휠이다. cursor·viewSize는 직교 포인터 고정에 쓴다(물리 픽셀, 요소 왼쪽 위 기준).
    void Wheel(float notches, Vec2 cursor, Vec2 viewSize,
               EditorViewportModifiers modifiers) noexcept;
    // 조작 키의 눌림을 기억한다(UE KeyState — 쓰지 않은 키도 기억해 뒤에 비행이 켜지면 쓴다).
    // 조작이 지금 그 키를 쓰면 참이다(비행 키는 비행 켜짐일 때, 화살표·PageUp·PageDown은 원근·
    // 수정키 없음일 때). 조작 키가 아니면 거짓이고 상태도 그대로다.
    bool KeyDown(input::Key key, EditorViewportModifiers modifiers) noexcept;
    // 키를 놓는다. 누름을 참으로 가져갔던 키면 참이다.
    bool KeyUp(input::Key key) noexcept;
    // 조작 키가 눌려 있는가다(쓰지 않은 누름 포함, 조작 키가 아니면 거짓).
    bool IsKeyDown(input::Key key) const noexcept;
    // 단추·키를 모두 놓는다(capture·초점을 잃음). 남은 비행 속도는 Tick에서 줄어든다.
    void ReleaseAll() noexcept;

    // 단추·키를 모두 놓고 비행도 바로 멈춘다. 비행하며 바꾼 화각은 비행 전 값으로 돌아간다.
    void StopFlight() noexcept;

    // 비행 입력 켜짐이다(원근, 단추 하나 이상 — 가운데는 Alt 없이, Ctrl·Alt·Shift 없음).
    bool IsFlightActive(EditorViewportModifiers modifiers) const noexcept;
    // 비행 물리를 seconds만큼 진행한다(1초로 자른다). 카메라가 바뀌면 참이다.
    bool Tick(double seconds, EditorViewportModifiers modifiers) noexcept;
    // 움직일 키(화살표·PageUp·PageDown, 또는 단추가 눌린 동안의 비행 키)가 눌렸거나 비행 속도·
    // 화각이 아직 움직이는 동안 참이다(요소가 프레임 타이머를 쥔다).
    bool NeedsTick() const noexcept;

    // 다음 view가 cut인지 읽고 지운다.
    bool TakeCut() noexcept;

    // 카메라를 바꿀 때마다 오르는 판이다.
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    void Changed() noexcept;
    void StopMotion() noexcept;
    void MovePerspective(const Vec3d& drag, double pitchDelta, double yawDelta) noexcept;
    void BeginOrbit() noexcept;
    void Orbit(double dx, double dy) noexcept;
    void MoveOrtho(double dx, double dy) noexcept;

    EditorViewportCamera camera_{};
    float cameraSpeed_ = EditorViewportDefaultCameraSpeed;
    uint32 scrollSpeed_ = EditorViewportDefaultScrollSpeed;
    // 눌린 단추(EditorViewportButton 순서 비트)다.
    uint8 buttons_ = 0;
    // 눌린 조작 키(내부 키 순서 비트)다.
    uint32 keys_ = 0;
    // 그중 누름을 조작이 가져간 키다(KeyUp이 같은 키만 가져간다).
    uint32 handledKeys_ = 0;
    // Alt orbit 끌기 중인가다(시작 때 LookAt을 앞 직선에 다시 놓는다).
    bool orbiting_ = false;
    // 가운데 끌기 반전이다(37.15절 2).
    bool invertMiddleMousePan_ = false;
    Vec3d velocity_{};
    double fovVelocity_ = 0.0;
    // 화각 되돌림의 원래 화각이다(음수면 없음 — UE OriginalFOVForRecoil).
    double recoilFov_ = -1.0;
    bool cut_ = true;
    uint64 revision_ = 0;
};

} // namespace rocks::editor
