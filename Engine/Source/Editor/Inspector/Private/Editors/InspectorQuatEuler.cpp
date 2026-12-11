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

} // namespace rocks::editor
