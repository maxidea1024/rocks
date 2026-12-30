#pragma once

#include <Animation/AttributeRootMotion.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 자세의 속성이 적은 root의 움직임을 모아 두었다가 시간을 진행할 때
// 낸다(Docs/Design/MotionWarping 4.6절). attributeRootMotion을 켠 메시만 만든다. WorldIntegration
// 비공개 타입이다.
//
// 사용 예:
//   motion.AddTime(delta);                        // 그래프를 갱신할 때마다
//   motion.TakePose(&moved);                      // 자세를 계산할 때마다. 속성이 없으면 nullptr
//   if (motion.IsMoving()) {                      // 다음 프레임에 시간을 진행할 때
//       Apply(motion.Advance(AttributeRootMotion::Velocity, delta));
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class SkeletalMeshAttributeMotion {
public:
    // 갱신을 건너뛰어 모인 시간이 이보다 길면 끊긴 것으로 본다. 자세가 이만큼 오지 않아도 멈춘다.
    static constexpr double MaxPendingSeconds = 0.5;

    // 앞 자세 뒤로 재생을 갱신한 시간(초)을 더한다. 재생 속도는 곱하지 않는다.
    void AddTime(double seconds) noexcept;

    // 방금 계산한 자세의 이동량이다. 속성이 없으면 nullptr이고 멈춘다. 앞 자세 뒤로 재생을 갱신한
    // 시간이 없으면 같은 자세를 다시 계산한 것이므로 보지 않는다. 계약: 이동은 유한하고 회전은
    // 정규화되어 있다. scale은 보지 않는다.
    void TakePose(const Transform3f* delta) noexcept;

    // 낼 움직임이 있는지다. 제자리에 있는 움직임도 센다.
    bool IsMoving() const noexcept {
        return isMoving_;
    }

    // seconds 동안의 움직임이다. 자세가 오래 오지 않았으면 이번 것이 마지막이다. 계약: IsMoving이
    // 참이고 mode가 Off가 아니다.
    Transform3f Advance(AttributeRootMotion mode, double seconds) noexcept;

    // 모은 것을 모두 잊는다.
    void Stop() noexcept;

    // 쓸 수 없는 값을 알릴 차례인지다. 처음 한 번만 참이다.
    bool TakeInvalidReport() noexcept {
        const bool isFirst = !isInvalidReported_;
        isInvalidReported_ = true;
        return isFirst;
    }

private:
    RootMotionAccumulator waiting_;
    // 초마다 움직이는 양이다. 회전은 축에 각(라디안)을 곱한 것이다.
    Vec3d velocity_;
    Vec3d turnRate_;
    double pendingSeconds_ = 0.0;
    double silentSeconds_ = 0.0;
    bool isMoving_ = false;
    // 마지막 자세의 움직임을 아직 내지 않았다.
    bool isFresh_ = false;
    bool isInvalidReported_ = false;
};

} // namespace rocks
