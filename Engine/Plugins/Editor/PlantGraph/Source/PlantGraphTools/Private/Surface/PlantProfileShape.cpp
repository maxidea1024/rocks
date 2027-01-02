// 줄기 단면(Docs/Design/Foliage 20.2절).
#include "../Graph/PlantHashPart.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PlantGraph/PlantProfile.h>
#include <PlantGraphTools/Surface/PlantProfileShape.h>

namespace rocks::plant {

Result<void> PlantProfileShape::Fill(Array<float>&& radii) noexcept {
    bool isValid = radii.Size() >= PlantProfileMinRadii;
    for (const float radius : radii) {
        isValid = isValid && math::IsFinite(radius);
    }

    if (!isValid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    radii_ = Move(radii);
    ContentHasher hasher;
    HashPlantPart(hasher, Span<const uint8>(reinterpret_cast<const uint8*>(radii_.Data()),
                                            radii_.Size() * sizeof(float)));
    hash_ = hasher.Finish();
    return Result<void>::Success();
}

float PlantProfileShape::At(double turn) const noexcept {
    const usize count = radii_.Size();
    if (count == 0) {
        return 1.0f;
    }

    const double place = (turn - math::Floor(turn)) * static_cast<double>(count);
    // 반올림으로 한 바퀴가 될 수 있다.
    const usize at = math::Min(static_cast<usize>(place), count - 1);
    const float t = static_cast<float>(place - static_cast<double>(at));
    const float before = radii_[(at + count - 1) % count];
    const float from = radii_[at];
    const float to = radii_[(at + 1) % count];
    const float after = radii_[(at + 2) % count];
    // Catmull-Rom. 접선은 이웃한 두 값의 차의 반이다.
    const float startSlope = (to - before) * 0.5f;
    const float endSlope = (after - from) * 0.5f;
    const float cubic = 2.0f * (from - to) + startSlope + endSlope;
    const float square = 3.0f * (to - from) - 2.0f * startSlope - endSlope;
    return math::Max(((cubic * t + square) * t + startSlope) * t + from, 0.0f);
}

float PlantProfileShape::Around(double turn, double spacing) const noexcept {
    const double count = static_cast<double>(radii_.Size());
    const double width = spacing * count - 1.0;
    if (radii_.IsEmpty() || width <= 0.0) {
        return At(turn);
    }

    // 값마다 적어도 두 번 읽는다.
    const uint32 reads = static_cast<uint32>(math::Ceil(width * 2.0));
    double sum = 0.0;
    for (uint32 read = 0; read < reads; ++read) {
        const double offset = (read + 0.5) / reads - 0.5;
        sum += static_cast<double>(At(turn + offset * width / count));
    }

    return static_cast<float>(sum / reads);
}

} // namespace rocks::plant
