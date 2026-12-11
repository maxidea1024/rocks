#include "InspectorQuatEuler.h"

#include <Core/Math/Quaternion.h>

namespace rocks::editor {

Result<Optional<Rotator<double>>> ReadInspectorQuatEuler(const FieldHandle& handle,
                                                         Allocator& allocator) noexcept {
    using Euler = Optional<Rotator<double>>;
    double parts[InspectorQuatMemberCount] = {};
    for (uint32 index = 0; index < InspectorQuatMemberCount; ++index) {
        FieldValue value(allocator);
        auto read = handle.Child(InspectorQuatMembers[index]).Read(value);
        if (!read) {
            return Result<Euler>::Failure(read.Error());
        }

        if (read.Value() == InspectorValueState::Multiple) {
            return Result<Euler>::Success(Euler{});
        }

        const Optional<double> number = FieldNumber(value);
        if (!number) {
            return Result<Euler>::Failure(ErrorCode::TypeMismatch);
        }

        parts[index] = *number;
    }

    auto euler = Rotator<double>::TryFromQuaternion(Quatd(parts[0], parts[1], parts[2], parts[3]));
    if (!euler) {
        return Result<Euler>::Failure(euler.Error());
    }

    return Result<Euler>::Success(Euler(euler.Value()));
}

Result<CommandResult> SubmitInspectorQuatEuler(const FieldHandle& handle, ValueKind kind,
                                               const Rotator<double>& rotator,
                                               Allocator& allocator) noexcept {
    // 보이는 Euler 그대로의 확정(Enter·초점 잃음)은 쓰지 않는다 — Euler ↔ quaternion 왕복 오차로
    // 빈 undo가 쌓이지 않게 한다(같은 값 Set 생략과 같은 규칙).
    if (auto current = ReadInspectorQuatEuler(handle, allocator); current && current.Value()) {
        const Rotator<double>& shown = *current.Value();
        if (shown.pitch == rotator.pitch && shown.yaw == rotator.yaw &&
            shown.roll == rotator.roll) {
            return Result<CommandResult>::Success(CommandResult{.status = CommandStatus::Success});
        }
    }

    const Quatd quat = rotator.ToQuaternion();
    const double parts[InspectorQuatMemberCount] = {quat.x, quat.y, quat.z, quat.w};
    FieldValue values[InspectorQuatMemberCount] = {FieldValue(allocator), FieldValue(allocator),
                                                   FieldValue(allocator), FieldValue(allocator)};
    InspectorMemberValue members[InspectorQuatMemberCount];
    for (uint32 index = 0; index < InspectorQuatMemberCount; ++index) {
        if (auto converted = NumberToField(kind, parts[index], values[index]); !converted) {
            return Result<CommandResult>::Failure(converted.Error());
        }

        members[index] =
            InspectorMemberValue{.member = InspectorQuatMembers[index], .value = &values[index]};
    }

    return handle.SetMembers(members);
}

} // namespace rocks::editor
