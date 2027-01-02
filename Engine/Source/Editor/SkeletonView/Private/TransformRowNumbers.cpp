#include <SkeletonView/TransformRowNumbers.h>

#include <Core/Math/Rotator.h>

namespace rocks::editor {

namespace transform_row_numbers_file {

TransformRowNumbers ToNumbers(const Vec3d& vector) noexcept {
    return {.components = {vector.x, vector.y, vector.z}};
}

} // namespace transform_row_numbers_file

TransformRowNumbers ReadTransformRow(const Transform& transform, ui::TransformRow row) noexcept {
    switch (row) {
    case ui::TransformRow::Location:
        return transform_row_numbers_file::ToNumbers(transform.translation);
    case ui::TransformRow::Rotation: {
        const auto rotation = Rotator<double>::TryFromQuaternion(transform.rotation);
        return rotation ? TransformRowNumbers{.components = {rotation.Value().roll,
                                                             rotation.Value().pitch,
                                                             rotation.Value().yaw}}
                        : TransformRowNumbers{};
    }
    case ui::TransformRow::Scale:
        return transform_row_numbers_file::ToNumbers(transform.scale);
    case ui::TransformRow::Count:
        break;
    }

    return {};
}

} // namespace rocks::editor
