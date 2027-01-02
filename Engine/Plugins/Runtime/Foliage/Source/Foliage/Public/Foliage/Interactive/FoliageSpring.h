#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <Foliage/Interactive/FoliageSpringSettings.h>

namespace rocks {

// 식생 하나의 휨을 계산하는 스프링이다(Docs/Design/Foliage 14.3–14.5절). 수평으로 움직이는 점
// 하나이고, 그 점 쪽으로 식생이 눕는다. World를 모르고, 같은 입력이면 같은 답을 낸다.
//
// 사용 예:
//   const Vec2d push = FoliageSpring::TouchForce(settings, direction, 60.0, offset, 42.0);
//   spring.Advance(settings, push, deltaSeconds);
//   const Vec4 bend = spring.Bend();
//   if (spring.IsResting() && push == Vec2d::Zero()) { spring.Rest(); }
class ROCKS_FOLIAGE_API FoliageSpring {
public:
    // 한 걸음의 최대 시간과 한 번에 따라가는 최대 시간(초)이다.
    static constexpr double MaxStepSeconds = 1.0 / 60.0;
    static constexpr double MaxAdvanceSeconds = 0.25;
    // 속도의 상한(cm/s)이다.
    static constexpr double MaxSpeed = 1000.0;
    // 휨을 재는 높이(cm)다. 점이 이만큼 옮겨 가면 완전히 눕는다.
    static constexpr double BendHeight = 100.0;

    // 닿은 액터가 들어온 방향이다: 식생에서 본 수평 단위 벡터. offset은 식생의 중심에서 액터의
    // 중심까지, velocity는 액터의 속도(수평 성분)다. 액터가 가운데에 있으면 속도의 반대쪽, 속도도
    // 없으면 +X다.
    static Vec2d TouchDirection(const Vec2d& offset, const Vec2d& velocity) noexcept;

    // 닿은 액터 하나가 미는 힘이다. direction은 처음 닿았을 때의 TouchDirection이고, 떠날 때까지
    // 같은 것을 넘긴다. 반지름은 식생과 액터의 것이다. 파고든 깊이에 비례하고, 닿지 않았으면
    // 0이다.
    static Vec2d TouchForce(const FoliageSpringSettings& settings, const Vec2d& direction,
                            double plantRadius, const Vec2d& offset, double toucherRadius) noexcept;

    // 맞았을 때 속도를 바로 바꾼다. direction은 맞은 것이 날아간 방향이고 길이는 보지 않는다.
    // damage가 클수록 크게 휜다. 오류: 비유한 값, 음수 damage InvalidArgument(그대로 둔다).
    Result<void> ApplyDamage(const FoliageSpringSettings& settings, const Vec2d& direction,
                             double damage) noexcept;

    // 감쇠가 아주 큰 값(한 걸음에 속도를 다 없애는 값)이어도 흔들림이 커지지 않는다.
    // seconds만큼 움직인다. touchForce는 그동안 미는 힘(TouchForce의 합)이다. 비유한 값과 0 이하의
    // 시간은 아무 일도 하지 않는다.
    void Advance(const FoliageSpringSettings& settings, const Vec2d& touchForce,
                 double seconds) noexcept;

    // 더 움직이지 않는지다. 닿은 것이 없을 때만 뜻이 있다.
    bool IsResting() const noexcept;
    // 원래 자리에 세운다.
    void Rest() noexcept;

    // 점의 자리(cm)와 속도(cm/s)다.
    const Vec2d& Position() const noexcept {
        return position_;
    }

    const Vec2d& Velocity() const noexcept {
        return velocity_;
    }

    // 머티리얼에 넘기는 값이다: 월드 회전축(xyz, 단위 벡터)과 각도(w, 바퀴 수, 0 이하). 축을
    // 기준으로 이만큼 돌리면 점 쪽으로 눕는다. 머티리얼의 RotateAboutAxis가 받는 값 그대로다. 서
    // 있으면 (0, 0, 1, 0)이다.
    Vec4 Bend() const noexcept;

private:
    Vec2d position_;
    Vec2d velocity_;
};

} // namespace rocks
