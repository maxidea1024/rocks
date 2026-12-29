#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RelativeTransformEdit.h"

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Object/EditObjects.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

constexpr StringView RelativeTransformField("relativeTransform");

// 돌린 자리에서 다시 계산한 값의 반올림 오차다. 위치는 cm이고 배율은 비율이다. 회전의 오차는 멀리
// 있는 끝에서 커지므로 더 작게 둔다.
constexpr double SamePositionError = 1.0e-6;
constexpr double SameScaleError = 1.0e-9;
constexpr double SameRotationError = 1.0e-12;

bool IsSameScale(double left, double right) noexcept {
    return math::Abs(left - right) <= SameScaleError * math::Max(math::Abs(left), math::Abs(right));
}

// q와 -q는 같은 회전이다.
bool IsSameRotation(const Quatd& left, const Quatd& right) noexcept {
    const double sign =
        left.x * right.x + left.y * right.y + left.z * right.z + left.w * right.w < 0.0 ? -1.0
                                                                                        : 1.0;
    return math::Abs(left.x - right.x * sign) <= SameRotationError &&
           math::Abs(left.y - right.y * sign) <= SameRotationError &&
           math::Abs(left.z - right.z * sign) <= SameRotationError &&
           math::Abs(left.w - right.w * sign) <= SameRotationError;
}

bool IsSameTransform(const Transform& left, const Transform& right) noexcept {
    return (left.translation - right.translation).Length() <= SamePositionError &&
           IsSameRotation(left.rotation, right.rotation) &&
           IsSameScale(left.scale.x, right.scale.x) && IsSameScale(left.scale.y, right.scale.y) &&
           IsSameScale(left.scale.z, right.scale.z);
}

struct RelativeTransformWrite {
    World& world;
    const Transform& relative;
};

EditWrite WriteRelativeTransform(void* user, ObjectHandle object, uint32) noexcept {
    const RelativeTransformWrite& write = *static_cast<const RelativeTransformWrite*>(user);
    auto written = write.world.With<SceneComponent>(object, [&](SceneComponent& scene) noexcept {
        return scene.SetRelativeTransform(write.relative);
    });
    return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                   : EditWrite{EditWriteState::NotWritten, false, written.Error()};
}

} // namespace

Result<void> EditRelativeTransform(World& world, ObjectHandle component,
                                   const Transform& relative) noexcept {
    auto same = world.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
        return Result<bool>::Success(IsSameTransform(scene.RelativeTransform(), relative));
    });
    if (!same) {
        return Result<void>::Failure(same.Error());
    }

    if (same.Value()) {
        return Result<void>::Success();
    }

    PathStep step;
    bool isKnown = false;
    for (const FieldSchema& field : GeneratedType<SceneComponent>::Schema().fields) {
        const Span<const char> name = EffectiveToolName(field);
        if (StringView(name.Data(), name.Size()) == RelativeTransformField) {
            step = PathStep{field.id};
            isKnown = true;
        }
    }

    if (!isKnown) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const EditItem item{PropertyPath{Span<const PathStep>(&step, 1)}, EditChangeKind::Committed};
    const EditRequest request{Span<const ObjectHandle>(&component, 1),
                              Span<const EditItem>(&item, 1), EditOrigin::Tool};
    RelativeTransformWrite write{world, relative};
    auto edited =
        EditObjects(world.Objects(), world.Access(), request, &WriteRelativeTransform, &write);
    if (!edited) {
        return Result<void>::Failure(edited.Error());
    }

    const ErrorCode error = edited.Value().firstError;
    if (edited.Value().written != 1) {
        return Result<void>::Failure(error == ErrorCode::None ? ErrorCode::InvalidArgument : error);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
