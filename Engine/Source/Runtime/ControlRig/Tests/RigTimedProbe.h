#pragma once

#include "RigNodeCase.h"
#include "RigSpatialRandom.h"

#include <Base/InitializerList.h>

namespace rocks::rig_test {

// 시간에 따라 바뀌는 노드 하나를 프레임마다 돌린다. 값은 타입과 상관없이 변환 하나로 넣고 꺼낸다:
// 수와 벡터는 이동에, isFactor면 크기에, 회전은 회전에 담는다.
struct TimedProbe : RigNodeProbe {
    TimedProbe(StringView key, RigValueType any, const RigNodeSettings& settings = {},
               bool holdsFactor = false) noexcept
        : RigNodeProbe(key, any, settings), isFactor(holdsFactor) {
    }

    void Give(uint32 pin, const Transform3d& value) noexcept {
        Store(Input(pin), value);
    }

    void Give(uint32 pin, double value) noexcept {
        const RigValueSlot slot = Input(pin);
        if (slot.Type() == RigValueType::Bool) {
            slot.Get<bool>() = value != 0.0;
        } else {
            CHECK(slot.Type() == RigValueType::Float);
            slot.Get<double>() = value;
        }
    }

    Transform3d Take(uint32 pin) noexcept {
        const RigValueSlot slot = Output(pin);
        Transform3d value;
        Vec3d& place = isFactor ? value.scale : value.translation;
        switch (slot.Type()) {
        case RigValueType::Transform:
            return slot.Get<Transform3d>();
        case RigValueType::Quaternion:
            value.rotation = slot.Get<Quatd>();
            break;
        case RigValueType::Vec3:
            place = slot.Get<Vec3d>();
            break;
        default:
            platform::MemoryCopy(&place, slot.Data(),
                                 (slot.Type() == RigValueType::Vec2 ? 2 : 1) * sizeof(double));
            break;
        }

        return value;
    }

    // type에 없는 부분을 항등으로 한 것이다.
    Transform3d Only(RigValueType type, const Transform3d& value) const noexcept {
        Transform3d kept = value;
        if (type != RigValueType::Transform) {
            const uint32 count = type == RigValueType::Quaternion ? 0
                                 : type == RigValueType::Float    ? 1
                                 : type == RigValueType::Vec2     ? 2
                                                                  : 3;
            const Vec3d& given = isFactor ? value.scale : value.translation;
            const double rest = isFactor ? 1.0 : 0.0;
            const Vec3d place(count > 0 ? given.x : rest, count > 1 ? given.y : rest,
                              count > 2 ? given.z : rest);
            kept =
                Transform3d(type == RigValueType::Quaternion ? value.rotation : Quatd::Identity(),
                            isFactor ? Vec3d() : place, isFactor ? place : Vec3d::One());
        }

        return kept;
    }

    double Number(uint32 pin) noexcept {
        return Output(pin).Get<double>();
    }

    bool Flag(uint32 pin) noexcept {
        return Output(pin).Get<bool>();
    }

    void Step(double seconds) noexcept {
        input.deltaSeconds = seconds;
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
    }

    bool Fails(double seconds, RigNodeError error) noexcept {
        input.deltaSeconds = seconds;
        return IsFailure(Run(), error, RigElementKey());
    }

    // seconds를 frames개로 고르지 않게 나눠 돌린다. 1이면 한 번이다.
    void Play(double seconds, uint32 frames) noexcept {
        SpatialRandom random(frames);
        double left = seconds;
        for (uint32 frame = 1; frame < frames; ++frame) {
            const double part = left / (frames - frame + 1) * random.Between(0.3, 1.7);
            Step(part);
            left -= part;
        }

        Step(left);
    }

    bool isFactor;

private:
    void Store(const RigValueSlot& slot, const Transform3d& value) const noexcept {
        const Vec3d& place = isFactor ? value.scale : value.translation;
        switch (slot.Type()) {
        case RigValueType::Transform:
            slot.Get<Transform3d>() = value;
            break;
        case RigValueType::Quaternion:
            slot.Get<Quatd>() = value.rotation;
            break;
        case RigValueType::Vec3:
            slot.Get<Vec3d>() = place;
            break;
        default:
            platform::MemoryCopy(slot.Data(), &place,
                                 (slot.Type() == RigValueType::Vec2 ? 2 : 1) * sizeof(double));
            break;
        }
    }
};

inline Transform3d Amount(double x, double y = 0.0, double z = 0.0) noexcept {
    return Transform3d(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

inline Transform3d Factor(double x, double y = 1.0, double z = 1.0) noexcept {
    return Transform3d(Quatd::Identity(), Vec3d(), Vec3d(x, y, z));
}

inline Quatd About(const Vec3d& axis, double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(axis, degrees * Pi / 180.0);
}

inline constexpr RigValueType TimedNumberTypes[] = {RigValueType::Float, RigValueType::Vec2,
                                                    RigValueType::Vec3};
inline constexpr RigValueType TimedAllTypes[] = {RigValueType::Float, RigValueType::Vec2,
                                                 RigValueType::Vec3, RigValueType::Quaternion,
                                                 RigValueType::Transform};

} // namespace rocks::rig_test
