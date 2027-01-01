// 가지를 따라 읽는 값(Docs/Design/Foliage 17.13절).
#include "PlantBranchSpots.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>

namespace rocks::plant {

namespace {

// 가지가 이보다 곧게 서 있으면 위쪽을 +Y로 본다.
constexpr float NearlyVertical = 0.999f;

// 성장 자료가 없는 가지의 방향이다.
PlantBudFrame FrameAlong(const Vec3& direction) noexcept {
    const Vec3 top =
        math::Abs(direction.z) > NearlyVertical ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(0.0f, 0.0f, 1.0f);
    PlantBudFrame frame;
    frame.apical = direction;
    frame.up = PerpendicularTo(direction, top);
    frame.axillary = Cross(frame.apical, frame.up);
    return frame;
}

PlantBranchSpot MixBranchSpots(const PlantBranchSpot& start, const PlantBranchSpot& end,
                               float amount) noexcept {
    const auto mixed = [amount](const Vec3& from, const Vec3& to) noexcept {
        return Lerp(from, to, amount).NormalizedOr(to);
    };
    PlantBranchSpot spot;
    spot.frame.apical = mixed(start.frame.apical, end.frame.apical);
    spot.frame.axillary = mixed(start.frame.axillary, end.frame.axillary);
    spot.frame.up = mixed(start.frame.up, end.frame.up);
    spot.lightOptimal = mixed(start.lightOptimal, end.lightOptimal);
    spot.lightSuboptimal = mixed(start.lightSuboptimal, end.lightSuboptimal);
    spot.position = Lerp(start.position, end.position, amount);
    spot.radius = math::Lerp(start.radius, end.radius, amount);
    spot.lengthFromRoot = math::Lerp(start.lengthFromRoot, end.lengthFromRoot, amount);
    spot.ethylene = math::Lerp(start.ethylene, end.ethylene, amount);
    spot.light = math::Lerp(start.light, end.light, amount);
    spot.health = math::Lerp(start.health, end.health, amount);
    spot.generation = math::Lerp(start.generation, end.generation, amount);
    return spot;
}

} // namespace

Vec3 PerpendicularTo(const Vec3& axis, const Vec3& vector) noexcept {
    const Vec3 rest = vector - axis * Dot(axis, vector);
    if (rest.Length() > 1.0e-4f * vector.Length()) {
        return rest.NormalizedOr(rest);
    }

    Vec3 first;
    Vec3 second;
    math::FindBestAxisVectors(axis, first, second);
    return first;
}

Result<void> PlantBranchLengths::Measure(const PlantSiteSource& source) noexcept {
    const PlantSkeleton& skeleton = source.skeleton;
    const usize count = skeleton.branches.Size();
    auto sized = along.TryResize(skeleton.points.Size());
    if (sized) {
        sized = lengths.TryResize(count);
    }

    if (sized) {
        sized = bases.TryResize(count);
    }

    if (!sized) {
        return sized;
    }

    double total = 0.0;
    longest = 0.0f;
    for (const uint32 index : source.tree.Order()) {
        const PlantBranch& branch = skeleton.branches[index];
        const Span<const uint32> points = skeleton.PointsOf(branch);
        bases[index] = 0.0f;
        if (branch.IsTrunk()) {
            along[points[0]] = 0.0f;
        } else {
            const uint32 parent = source.tree.Parent(index);
            const float before = source.tree.AttachIndex(index) == 0 ? 0.0f : along[points[0]];
            if (lengths[parent] > 0.0f) {
                bases[index] =
                    math::Clamp(PlantGradient(parent, before / lengths[parent]), 0.0f, 1.0f);
            } else {
                bases[index] = bases[parent];
            }
        }

        double length = 0.0;
        for (usize at = 1; at < points.Size(); ++at) {
            length += Distance(skeleton.points[points[at - 1]].position,
                               skeleton.points[points[at]].position);
            along[points[at]] = static_cast<float>(length);
        }

        lengths[index] = static_cast<float>(length);
        if (!math::IsFinite(lengths[index])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        longest = math::Max(longest, lengths[index]);
        total += length;
    }

    average = count > 0 ? static_cast<float>(total / static_cast<double>(count)) : 0.0f;
    return Result<void>::Success();
}

PlantBranchReader::PlantBranchReader(const PlantSiteSource& source,
                                     const PlantBranchLengths& lengths, uint32 branch) noexcept
    : source_(source), lengths_(lengths), branch_(source.skeleton.branches[branch]),
      points_(source.skeleton.PointsOf(branch_)), baseRadius_(source.baseRadii[branch]) {
}

Vec3 PlantBranchReader::DirectionOf(usize segment) const noexcept {
    const Array<PlantPoint>& points = source_.skeleton.points;
    return (points[points_[segment + 1]].position - points[points_[segment]].position)
        .NormalizedOr(Vec3());
}

PlantBudFrame PlantBranchReader::GrownFrameAt(usize at) const noexcept {
    const PlantBudDirections& ways = source_.skeleton.growth[points_[at]].directions;
    return {ways.apical, ways.axillary, ways.up};
}

PlantBranchSpot PlantBranchReader::PointAt(usize at) const noexcept {
    const PlantSkeleton& skeleton = source_.skeleton;
    const PlantPoint& point = skeleton.points[points_[at]];
    PlantBranchSpot spot;
    spot.position = point.position;
    spot.radius = at == 0 ? baseRadius_ : point.radius;
    spot.lengthFromRoot = point.lengthFromRoot;
    const bool isShared = at == 0 && !branch_.IsTrunk();
    if (!skeleton.HasGrowth()) {
        // 길이가 0인 마디를 건너뛰어 앞뒤의 방향을 찾는다.
        Vec3 direction;
        for (usize segment = at; segment + 1 < points_.Size() && direction == Vec3(); ++segment) {
            direction = DirectionOf(segment);
        }

        for (usize segment = at; segment-- > 0 && direction == Vec3();) {
            direction = DirectionOf(segment);
        }

        spot.frame = FrameAlong(direction);
        spot.generation = static_cast<float>(branch_.generation);
        return spot;
    }

    const PlantBudGrowth& growth = skeleton.growth[points_[at]];
    const PlantBudGrowth& own = isShared ? skeleton.growth[points_[1]] : growth;
    spot.frame = GrownFrameAt(isShared ? 1 : at);
    if (isShared) {
        const Vec3 direction = DirectionOf(0).NormalizedOr(spot.frame.apical);
        spot.frame = spot.frame.Turned(TurnBetween(spot.frame.apical, direction));
    }

    spot.lightOptimal = own.directions.lightOptimal;
    spot.lightSuboptimal = own.directions.lightSuboptimal;
    spot.generation = static_cast<float>(own.development.generation);
    spot.ethylene = growth.hormones.ethylene;
    spot.light = growth.light.available;
    const int32 senescence = math::Max(
        math::Max(growth.development.ageSenescence, growth.development.lightSenescence), 0);
    spot.health = (1.0f - spot.ethylene) / (1.0f + static_cast<float>(senescence));
    return spot;
}

PlantBranchSpot PlantBranchReader::SpotAt(float distance) const noexcept {
    // distance 이하인 마지막 점을 찾는다. 마지막 마디를 넘지 않는다.
    usize low = 0;
    usize high = points_.Size() - 1;
    while (high - low > 1) {
        const usize middle = low + (high - low) / 2;
        if (Along(middle) <= distance) {
            low = middle;
        } else {
            high = middle;
        }
    }

    const float start = Along(low);
    const float size = Along(low + 1) - start;
    const float fraction = size > 0.0f ? math::Clamp((distance - start) / size, 0.0f, 1.0f) : 1.0f;
    PlantBranchSpot spot = MixBranchSpots(PointAt(low), PointAt(low + 1), fraction);
    spot.segment = static_cast<uint32>(low);
    spot.fraction = fraction;
    return spot;
}

} // namespace rocks::plant
