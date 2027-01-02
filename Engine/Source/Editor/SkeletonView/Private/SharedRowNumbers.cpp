#include <SkeletonView/SharedRowNumbers.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>

namespace rocks::editor {

namespace shared_row_numbers_file {

// 이 차이까지는 여러 본의 값을 같은 값으로 보인다(UE FMath::IsNearlyEqual의 KINDA_SMALL_NUMBER).
constexpr double SharedTolerance = 1.0e-4;

} // namespace shared_row_numbers_file

void SharedRowNumbers::Add(const TransformRowNumbers& numbers, ui::TransformRow row) noexcept {
    for (uint32 index = 0; index < ui::TransformComponentCount; ++index) {
        const double value = numbers.components[index];
        if (!any_) {
            components_[index] = value;
            continue;
        }

        if (!components_[index].HasValue()) {
            continue;
        }

        const double gap = value - components_[index].Value();
        const double difference =
            row == ui::TransformRow::Rotation ? Rotator<double>::NormalizeAxis(gap) : gap;
        if (math::Abs(difference) > shared_row_numbers_file::SharedTolerance) {
            components_[index].Reset();
        }
    }

    any_ = true;
}

} // namespace rocks::editor
