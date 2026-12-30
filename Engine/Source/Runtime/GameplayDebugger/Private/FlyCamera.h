#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>

namespace rocks::detail {

// 자유 카메라의 한 프레임 조작이다.
struct FlyCameraInput {
    // 앞(x), 오른쪽(y), 위(z)다. 축마다 [-1, 1]이다.
    Vec3d move;
    // 이번 프레임에 바로 도는 각도(도)와, 1초에 도는 각도다. 오른쪽과 위가 +다.
    double yawDegrees = 0.0;
    double pitchDegrees = 0.0;
    double yawRate = 0.0;
    double pitchRate = 0.0;
    // 속도를 바꾸는 칸 수다. 빠르게가 +다.
    double speedSteps = 0.0;
    // 이번 프레임에 바로 바뀌는 화각(도)과, 1초에 바뀌는 화각이다. 넓게가 +다.
    double fovDegrees = 0.0;
    double fovRate = 0.0;
};

// 자유 카메라의 자리와 방향이다(Docs/Design/GameplayDebugger 5.2절). World를 모른다. 이동은 UE
// SpectatorPawnMovement와 같다. 벽에 막히지 않는다.
//
// 사용 예:
//   camera.Place(game.location, game.rotation, game.fov);
//   camera.Move(input, unscaledDeltaSeconds);   // 프레임마다
//   view.location = camera.Location();
class ROCKS_GAMEPLAYDEBUGGER_API FlyCamera {
public:
    static constexpr double MouseDegreesPerPixel = 0.175;
    static constexpr double TurnDegreesPerSecond = 45.0;
    static constexpr double FovDegreesPerPress = 1.0;
    static constexpr double FovDegreesPerSecond = 30.0;
    static constexpr double MinFov = 5.0;
    static constexpr double MaxFov = 170.0;
    static constexpr double SpeedStep = 0.5;
    static constexpr double MaxSpeedScale = 20.0;
    static constexpr double MaxPitch = 89.9;
    // 수직에 가까우면 도는 방향이 뒤집힌다.
    static constexpr double MaxOrbitPitch = 80.0;
    static constexpr double MinOrbitRadius = 30.0;
    // 멈췄다 이어진 프레임에 멀리 날아가지 않게 한다.
    static constexpr double MaxStepSeconds = 0.1;

    // 처음 상태로 돌아가 이 자리에서 시작한다. 롤은 버린다.
    void Place(const Vec3d& location, const Rotator<double>& rotation, double fov) noexcept;

    // center를 바라보며 둘레를 돈다. 너무 가까우면 최소 거리로 물러난다. 이미 돌고 있으면 새
    // 중심으로 다시 시작한다.
    void StartOrbit(const Vec3d& center) noexcept;
    // 도는 중심을 옮긴다. 카메라도 다음 Move에서 같은 만큼 따라간다.
    void MoveOrbitCenter(const Vec3d& center) noexcept;
    void StopOrbit() noexcept;

    bool IsOrbiting() const noexcept {
        return isOrbiting_;
    }

    // deltaSeconds는 느려지거나 멈추지 않는 실제 시간이다.
    void Move(const FlyCameraInput& input, double deltaSeconds) noexcept;

    const Vec3d& Location() const noexcept {
        return location_;
    }

    const Rotator<double>& Rotation() const noexcept {
        return rotation_;
    }

    // 도다.
    double Fov() const noexcept {
        return fov_;
    }

    double SpeedScale() const noexcept {
        return speedScale_;
    }

private:
    void Turn(double yaw, double pitch) noexcept;
    void Fly(const Vec3d& move, double deltaSeconds) noexcept;
    void Orbit(const Vec3d& move, double deltaSeconds) noexcept;

    Vec3d location_;
    Rotator<double> rotation_;
    double fov_ = 90.0;
    double speedScale_ = 1.0;
    // 둘레를 돌 때는 카메라의 앞, 오른쪽, 위이고 아니면 월드 축이다.
    Vec3d velocity_;
    Vec3d orbitCenter_;
    double orbitRadius_ = 0.0;
    bool isOrbiting_ = false;
};

} // namespace rocks::detail
