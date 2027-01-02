#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PolyteTessellationReference.h>
#include <Shared/PolyteTessellationLayout.h>

namespace rocks::render::polyte_tessellation {
namespace {

using polyte_layout::PolyteMaxEdgeFactor;
using polyte_layout::PolytePatchMaxFactor;
using polyte_layout::PolytePatchSplits;
using polyte_layout::PolytePatchUnit;

// patch의 세 꼭짓점을 섞는 정수 무게와 그 합이다.
struct GridWeights {
    uint32 corners[3];
    uint32 total;
};

uint32 RoundedQuotient(uint32 numerator, uint32 denominator) noexcept {
    const uint32 quotient = numerator / denominator;
    const uint32 twice = (numerator - quotient * denominator) * 2;
    const bool roundsUp = twice > denominator || (twice == denominator && (quotient & 1u) != 0);
    return quotient + (roundsUp ? 1 : 0);
}

// 딱 절반이면 가까운 끝으로 간다.
uint32 EdgeStep(uint32 place, uint32 factor, uint32 count) noexcept {
    const uint32 bias = place * 2 > count ? count : count - 1;
    return (place * factor * 2 + bias) / (count * 2);
}

GridWeights WeightsAt(uint32 row, uint32 place, const PatchFactors& factors,
                      uint32 count) noexcept {
    if (place == 0) {
        const uint32 step = EdgeStep(row, factors.edge01, count);
        return GridWeights{{factors.edge01 - step, step, 0}, factors.edge01};
    }

    if (row == count) {
        const uint32 step = EdgeStep(place, factors.edge12, count);
        return GridWeights{{0, factors.edge12 - step, step}, factors.edge12};
    }

    if (place == row) {
        const uint32 step = EdgeStep(count - row, factors.edge20, count);
        return GridWeights{{step, 0, factors.edge20 - step}, factors.edge20};
    }

    return GridWeights{{count - row, row - place, place}, count};
}

PatchPoint Mix(const PatchTriangle& patch, const GridWeights& weights) noexcept {
    uint32 x = 0;
    uint32 y = 0;
    for (uint32 corner = 0; corner < 3; ++corner) {
        x += patch.corners[corner].x * weights.corners[corner];
        y += patch.corners[corner].y * weights.corners[corner];
    }

    return PatchPoint{RoundedQuotient(x, weights.total), RoundedQuotient(y, weights.total)};
}

} // namespace

uint32 PatchPoint::Z() const noexcept {
    return PolytePatchUnit - x - y;
}

Vec3d PatchPoint::Weights() const noexcept {
    return Vec3d(x, y, Z()) / static_cast<double>(PolytePatchUnit);
}

PatchTriangle PatchTriangle::Whole() noexcept {
    return PatchTriangle{
        {PatchPoint{PolytePatchUnit, 0}, PatchPoint{0, PolytePatchUnit}, PatchPoint{0, 0}}};
}

int64 PatchTriangle::Area() const noexcept {
    const int64 x0 = corners[0].x;
    const int64 y0 = corners[0].y;
    return (corners[1].x - x0) * (corners[2].y - y0) - (corners[1].y - y0) * (corners[2].x - x0);
}

PatchTriangle MicroTriangle(const PatchTriangle& patch, const PatchFactors& factors,
                            uint32 index) noexcept {
    uint32 row = 0;
    while ((row + 1) * (row + 1) <= index) {
        ++row;
    }

    const uint32 along = index - row * row;
    const uint32 place = along / 2;
    const uint32 count = factors.Count();
    PatchTriangle triangle;
    triangle.corners[0] = Mix(patch, WeightsAt(row, place, factors, count));
    if (along % 2 == 0) {
        triangle.corners[1] = Mix(patch, WeightsAt(row + 1, place, factors, count));
        triangle.corners[2] = Mix(patch, WeightsAt(row + 1, place + 1, factors, count));
    } else {
        triangle.corners[1] = Mix(patch, WeightsAt(row + 1, place + 1, factors, count));
        triangle.corners[2] = Mix(patch, WeightsAt(row, place + 1, factors, count));
    }

    return triangle;
}

uint32 SplitCount(uint32 factor) noexcept {
    const uint32 pieces = (factor + PolytePatchMaxFactor - 1) / PolytePatchMaxFactor;
    return factor > PolytePatchMaxFactor ? math::Min(pieces, PolytePatchMaxFactor) : 1;
}

float RefitScale(float use) noexcept {
    return math::Clamp(0.5f / use, 0.125f, 0.5f);
}

uint32 EdgeFactor(const EdgeFactorView& view, const Vec3& position0, const Vec3& position1,
                  float depth0, float depth1) noexcept {
    const float nearest = math::Min(depth0, depth1);
    if (nearest > view.fadeEnd) {
        return 1;
    }

    const float pieces =
        (position0 - position1).Length() / math::Max(nearest, view.nearDepth) * view.scale;
    return static_cast<uint32>(math::Clamp(platform::PlatformMath::Ceil(pieces), 1.0f,
                                           static_cast<float>(PolyteMaxEdgeFactor)));
}

Result<void> TessellateTriangle(EdgeFactorFunction factorOf, const void* context,
                                Array<FinalPatch>& patches) noexcept {
    struct PendingPatch {
        PatchTriangle triangle;
        uint32 splits = 0;
    };

    Array<PendingPatch> pending(patches.GetAllocator());
    if (auto added = pending.TryPushBack(PendingPatch{PatchTriangle::Whole(), 0}); !added) {
        return added;
    }

    while (!pending.IsEmpty()) {
        const PendingPatch at = pending.Last();
        (void)pending.TryPopBack();
        const PatchPoint(&corners)[3] = at.triangle.corners;
        PatchFactors factors{factorOf(corners[0], corners[1], context),
                             factorOf(corners[1], corners[2], context),
                             factorOf(corners[2], corners[0], context)};
        if (factors.Count() <= PolytePatchMaxFactor || at.splits == PolytePatchSplits) {
            factors.edge01 = math::Min(factors.edge01, PolytePatchMaxFactor);
            factors.edge12 = math::Min(factors.edge12, PolytePatchMaxFactor);
            factors.edge20 = math::Min(factors.edge20, PolytePatchMaxFactor);
            if (auto added = patches.TryPushBack(FinalPatch{at.triangle, factors}); !added) {
                return added;
            }

            continue;
        }

        const PatchFactors pieces{SplitCount(factors.edge01), SplitCount(factors.edge12),
                                  SplitCount(factors.edge20)};
        for (uint32 index = 0; index < pieces.Count() * pieces.Count(); ++index) {
            const PatchTriangle piece = MicroTriangle(at.triangle, pieces, index);
            if (piece.Area() == 0) {
                continue;
            }

            if (auto added = pending.TryPushBack(PendingPatch{piece, at.splits + 1}); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

double DisplacementFade(const PolyteDisplacementRow& row, double depth) noexcept {
    const double span = math::Max(static_cast<double>(row.fadeEnd - row.fadeStart), 1.0e-6);
    return math::Clamp((row.fadeEnd - depth) / span, 0.0, 1.0);
}

double DisplacementLength(const PolyteDisplacementRow& row, double height, double fade,
                          bool isShadow) noexcept {
    const double magnitude = row.magnitude;
    const double center = row.center;
    const double whole = (math::Clamp(height, 0.0, 1.0) - center) * magnitude;
    const double faded =
        isShadow ? math::Min(-center * magnitude, (1.0 - center) * magnitude) : 0.0;
    return faded + (whole - faded) * fade;
}

Vec3d Displace(const DisplacedCorner (&corners)[3], const DisplacedPlace& place) noexcept {
    const double weights[] = {place.weights.x, place.weights.y, place.weights.z};
    Vec3d position(0.0, 0.0, 0.0);
    for (uint32 corner = 0; corner < 3; ++corner) {
        position = position + (corners[corner].position + corners[corner].normal * place.offset) *
                                  weights[corner];
    }

    return position;
}

DisplacedPlace FindDisplacedPlace(const DisplacedCorner (&corners)[3],
                                  const Vec3d& position) noexcept {
    const Vec3d origin = corners[0].position - position;
    const Vec3d edge1 = corners[1].position - corners[0].position;
    const Vec3d edge2 = corners[2].position - corners[0].position;
    const Vec3d turn1 = corners[1].normal - corners[0].normal;
    const Vec3d turn2 = corners[2].normal - corners[0].normal;
    double along1 = 1.0 / 3.0;
    double along2 = 1.0 / 3.0;
    double offset = 0.0;
    for (uint32 iteration = 0; iteration < 3; ++iteration) {
        const Vec3d normal = corners[0].normal + turn1 * along1 + turn2 * along2;
        const Vec3d side1 = edge1 + turn1 * offset;
        const Vec3d side2 = edge2 + turn2 * offset;
        const Vec3d miss = origin + edge1 * along1 + edge2 * along2 + normal * offset;
        const Vec3d across = Cross(side2, normal);
        const double volume = Dot(side1, across);
        if (volume == 0.0) {
            break;
        }

        along1 -= Dot(miss, across) / volume;
        along2 -= Dot(side1, Cross(miss, normal)) / volume;
        offset -= Dot(side1, Cross(side2, miss)) / volume;
    }

    return DisplacedPlace{Vec3d(1.0 - along1 - along2, along1, along2), offset};
}

} // namespace rocks::render::polyte_tessellation
