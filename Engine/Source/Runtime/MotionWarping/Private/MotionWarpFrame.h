#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <MotionWarping/MotionWarpInput.h>

namespace rocks {

// 한 번의 진행에서 조각마다 옮겨 가는 메시의 World 자리다. 앞 조각의 움직임이 막히지 않았다고
// 본다. 컴포넌트 공간의 움직임이 World에서 얼마인지는 진행을 시작한 변환으로 잰다. 이동 컴포넌트가
// 조각을 모두 이어 붙인 움직임을 그 변환으로 옮기기 때문이다(ConvertRootMotionToWorld).
class MotionWarpFrame {
public:
    explicit MotionWarpFrame(const MotionWarpInput& input) noexcept;

    // 조각 하나만큼 옮긴다.
    void Advance(const Transform3f& piece) noexcept;

    // 고치지 않은 조각 하나만큼 옮긴다. 가는 쪽으로 돌아 있는 몸을 따라 간다.
    void AdvanceWithBody(const Transform3f& piece) noexcept;

    // 지금까지 이어 붙인 움직임이다(컴포넌트 공간).
    Transform3f Motion() const noexcept {
        return Transform3f(Quat(WithTurn(turnedToward_)), Vec3(moved_), Vec3::One());
    }

    // --- 가는 쪽으로 돌린 각(3.8절) ---

    // 몸이 바탕 방향에서 up을 축으로 돌아 있는 각이다(라디안). 아래의 자리와 방향은 모두 바탕
    // 방향의 것이고, Motion만 이 각을 더한다.
    double TurnedToward() const noexcept {
        return turnedToward_;
    }

    void SetTurnedToward(double radians) noexcept {
        turnedToward_ = radians;
    }

    // 진행을 시작한 방향에 radians가 이미 들어 있다. 처음에 한 번만 부른다.
    void StartTurnedToward(double radians) noexcept;

    // 돌아 있던 각을 바탕 방향에 넣는다. 몸은 그대로다.
    void KeepTurnedToward() noexcept;

    // 지금 메시의 World 자리와 방향이다.
    Vec3d Location() const noexcept {
        return location_ + rotation_.RotateVector(scale_ * moved_);
    }

    Quatd Rotation() const noexcept {
        return rotation_ * turned_;
    }

    // 지금 Actor의 World 자리와 방향이다. 메시와 함께 움직인다.
    Vec3d ActorLocation() const noexcept {
        return Location() + Rotation().RotateVector(actorOffset_);
    }

    Quatd ActorRotation() const noexcept {
        return Rotation() * meshFromActor_.Conjugate();
    }

    // Actor에서 본 메시의 회전이다(Docs/Design/MotionWarping 3.2절의 B).
    const Quatd& MeshFromActor() const noexcept {
        return meshFromActor_;
    }

    const Vec3d& Scale() const noexcept {
        return scale_;
    }

    // 메시의 자리에서 본 Actor의 자리다. 메시의 축이고 scale을 곱하지 않은 World 길이다.
    const Vec3d& ActorFromMesh() const noexcept {
        return actorOffset_;
    }

    const Vec3d& Up() const noexcept {
        return up_;
    }

    // 지금 메시의 공간에서 잰 이동과 World의 이동을 바꾼다. scale이 0인 축은 World에서 움직일 수
    // 없으므로 0이다.
    Vec3d ToWorld(const Vec3d& translation) const noexcept {
        return rotation_.RotateVector(scale_ * turned_.RotateVector(translation));
    }

    Vec3d ToComponent(const Vec3d& translation) const noexcept {
        return turned_.UnrotateVector(inverseScale_ * rotation_.UnrotateVector(translation));
    }

    // World 이동의 높이 성분을 뺀다.
    Vec3d WithoutHeight(const Vec3d& translation) const noexcept {
        return translation - up_ * Dot(translation, up_);
    }

    // rotation인 Actor가 앞으로 보는 수평 방향이다(단위 벡터). 앞이 바로 위면 오른쪽 축에서
    // 구한다.
    Vec3d HorizontalForward(const Quatd& rotation) const noexcept;

    // 맞출 때 재는 이동이다. 구간이 높이를 맞추지 않거나 이동 컴포넌트가 높이를 쓰지 않으면 뺀다.
    Vec3d Measured(const Vec3d& translation, bool ignoresHeight) const noexcept {
        return ignoresHeight || !appliesHeight_ ? WithoutHeight(translation) : translation;
    }

private:
    // 바탕 방향에서 up을 축으로 radians만큼 더 돈 방향이다(컴포넌트 공간).
    Quatd WithTurn(double radians) const noexcept;

    Vec3d location_;
    Quatd rotation_;
    Vec3d scale_;
    Vec3d inverseScale_;
    Quatd meshFromActor_;
    Vec3d actorOffset_;
    Vec3d up_;
    bool appliesHeight_ = true;
    // 지금까지의 움직임이다(컴포넌트 공간).
    Vec3d moved_;
    Quatd turned_ = Quatd::Identity();
    double turnedToward_ = 0.0;
};

// 길이가 0이면 항등이다.
Quatd NormalizedRotation(const Quatd& rotation) noexcept;

} // namespace rocks
