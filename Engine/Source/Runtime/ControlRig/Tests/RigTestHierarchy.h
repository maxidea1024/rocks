#pragma once

#include <Base/Types.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigHierarchyBuilder.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <TestSupport/Test.h>

namespace rocks::rig_test {

constexpr uint32 NoElement = RigHierarchy::NoElement;

inline Transform3d At(double x, double y, double z) noexcept {
    return Transform3d(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

inline Transform3d Turned(double pitch, double yaw, double roll, double x = 0.0) noexcept {
    return Transform3d(Rotator<double>(pitch, yaw, roll).ToQuaternion(), Vec3d(x, 0.0, 0.0),
                       Vec3d::One());
}

inline bool NearRotation(const Quatd& left, const Quatd& right,
                         double tolerance = 1.0e-9) noexcept {
    return 1.0 - math::Abs(Dot(left, right)) < tolerance;
}

// 성분마다 견준다. float로 좁힌 회전은 길이가 1에서 조금 벗어나 내적으로는 견줄 수 없다.
inline bool NearRotationParts(const Quatd& left, const Quatd& right, double tolerance) noexcept {
    const double sign = Dot(left, right) < 0.0 ? -1.0 : 1.0;
    return math::Abs(left.x - sign * right.x) < tolerance &&
           math::Abs(left.y - sign * right.y) < tolerance &&
           math::Abs(left.z - sign * right.z) < tolerance &&
           math::Abs(left.w - sign * right.w) < tolerance;
}

inline bool NearTransform(const Transform3d& left, const Transform3d& right,
                          double tolerance = 1.0e-6) noexcept {
    return (left.translation - right.translation).GetAbs().MaxComponent() < tolerance &&
           (left.scale - right.scale).GetAbs().MaxComponent() < tolerance &&
           (NearRotation(left.rotation, right.rotation) ||
            NearRotationParts(left.rotation, right.rotation, tolerance));
}

inline bool IsIdentity(const Transform3d& value) noexcept {
    return value.rotation == Quatd::Identity() && value.translation == Vec3d::Zero() &&
           value.scale == Vec3d::One();
}

inline Transform3d RandomTransform(RandomStream& random) noexcept {
    const auto number = [&random](double low, double high) noexcept {
        return low + (high - low) * random.NextDouble01();
    };
    const Rotator<double> turn(number(-80.0, 80.0), number(-170.0, 170.0), number(-170.0, 170.0));
    return Transform3d(turn.ToQuaternion(),
                       Vec3d(number(-50.0, 50.0), number(-50.0, 50.0), number(-50.0, 50.0)),
                       Vec3d::Splat(number(0.5, 2.0)));
}

// 이름 풀과 계층 하나다.
struct RigScene {
    RigScene() noexcept : names(allocator), hierarchy(allocator), builder(hierarchy) {
        CHECK(names.Initialize());
    }

    Name Text(StringView text) noexcept {
        auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name();
    }

    // 예: Numbered("e", 3)은 "e3"이다.
    Name Numbered(StringView prefix, uint32 number) noexcept {
        StringBuilder<32> text(allocator);
        CHECK(text.TryAppendFormat("{}{}", prefix, number));
        return Text(text.View());
    }

    uint32 Bone(Name name, uint32 parent, const Transform3d& local) noexcept {
        return Take(builder.AddBone(name, parent, local));
    }

    uint32 Bone(StringView name, uint32 parent, const Transform3d& local) noexcept {
        return Bone(Text(name), parent, local);
    }

    uint32 Pivot(StringView name, uint32 parent, const Transform3d& local) noexcept {
        return Take(builder.AddPivot(Text(name), parent, local));
    }

    uint32 Control(StringView name, uint32 parent, RigControlType type,
                   const Transform3d& offset = Transform3d::Identity()) noexcept {
        RigControlSettings settings;
        settings.type = type;
        return Take(builder.AddControl(Text(name), parent, settings, offset));
    }

    Transform3d Local(uint32 element) const noexcept {
        return hierarchy.Transform(element, RigSpace::Local);
    }

    Transform3d Global(uint32 element) const noexcept {
        return hierarchy.Transform(element, RigSpace::Global);
    }

    SystemAllocator allocator;
    NamePool names;
    RigHierarchy hierarchy;
    RigHierarchyBuilder builder;

private:
    static uint32 Take(const Result<uint32>& added) noexcept {
        CHECK(added);
        return added ? added.Value() : 0;
    }
};

} // namespace rocks::rig_test
