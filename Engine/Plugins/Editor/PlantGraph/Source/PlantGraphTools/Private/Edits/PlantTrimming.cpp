// Carve, Remove Branches, Simplify 노드의 계산이다(Docs/Design/Foliage 15.4절 — UE PVCarve,
// PVRemoveBranches, PVSimplifyPlantSkeleton).
#include "PlantMeasures.h"

#include <Base/InitializerList.h>
#include <Core/Math/Intersection.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PlantGraphTools/Edits/PlantSkeletonEdits.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonRemoval.h>

namespace rocks::plant {

namespace {

// 자른 자리로 옮긴 점은 앞 점에서 적어도 마디의 이만큼 떨어진다(UE와 같다).
constexpr float LeastCutFraction = 0.1f;
// 자를 값의 비교에 두는 여유다(UE와 같다).
constexpr float CarveTolerance = 0.0001f;

// 뺄 점과 가지의 표시다.
struct PlantRemovalMarks {
    explicit PlantRemovalMarks(Allocator& allocator) noexcept
        : points(allocator), branches(allocator) {
    }

    Result<void> Begin(const PlantSkeleton& skeleton) noexcept {
        auto sized = points.TryResize(skeleton.points.Size());
        return sized ? branches.TryResize(skeleton.branches.Size()) : Move(sized);
    }

    Array<bool> points;
    Array<bool> branches;
};

float CarveValue(const PlantPoint& point, PlantCarveBasis basis) noexcept {
    switch (basis) {
    case PlantCarveBasis::Height:
        return point.position.z;
    case PlantCarveBasis::Radius:
        // 가는 쪽이 큰 값이다.
        return -point.radius;
    case PlantCarveBasis::LengthFromRoot:
    case PlantCarveBasis::FromBottom:
        break;
    }

    return point.lengthFromRoot;
}

// 두 점 사이의 점이다. 번호와 성장 자료는 to의 것이다.
PlantPoint PointBetween(const PlantPoint& from, const PlantPoint& to, float fraction) noexcept {
    PlantPoint made = to;
    made.position = Lerp(from.position, to.position, fraction);
    made.radius = math::Lerp(from.radius, to.radius, fraction);
    made.lengthFromRoot = math::Lerp(from.lengthFromRoot, to.lengthFromRoot, fraction);
    made.lengthFromSeed = math::Lerp(from.lengthFromSeed, to.lengthFromSeed, fraction);
    return made;
}

// 끝부터 자르기다. source는 자르기 전이고 skeleton을 고친다.
class TopCarver {
public:
    TopCarver(const PlantCarveSettings& settings, const PlantSkeletonTree& tree,
              const PlantSkeleton& source, PlantSkeleton& skeleton,
              PlantRemovalMarks& marks) noexcept
        : tree_(tree), source_(source), skeleton_(skeleton), marks_(marks), basis_(settings.basis),
          cut_(1.0f - settings.carve) {
    }

    void Carve() noexcept {
        range_ = Interval<float>(Value(0), Value(0));
        for (const PlantPoint& point : source_.points) {
            const float value = CarveValue(point, basis_);
            range_.min = math::Min(range_.min, value);
            range_.max = math::Max(range_.max, value);
        }

        // 잰 값이 모두 같으면 자를 기준이 없다.
        if (range_.min == range_.max) {
            return;
        }

        for (const uint32 index : tree_.Order()) {
            CarveBranch(index);
        }
    }

private:
    float Value(uint32 point) const noexcept {
        return CarveValue(source_.points[point], basis_);
    }

    float Fraction(uint32 point) const noexcept {
        return FractionWithin(range_, Value(point));
    }

    void CarveBranch(uint32 index) noexcept {
        const PlantBranch& branch = source_.branches[index];
        const Span<const uint32> points = source_.PointsOf(branch);
        usize cutAt = 1;
        while (cutAt < points.Size() && Fraction(points[cutAt]) < cut_ + CarveTolerance) {
            ++cutAt;
        }

        if (cutAt >= points.Size()) {
            return;
        }

        // cutAt의 점은 자른 자리로 옮겨 남긴다. 거기부터 붙어 있던 가지는 뺀다.
        for (const uint32 child : tree_.Children(index)) {
            if (tree_.AttachIndex(child) >= cutAt) {
                marks_.branches[child] = true;
            }
        }

        for (usize at = cutAt + 1; at < points.Size(); ++at) {
            marks_.points[points[at]] = true;
        }

        const uint32 before = points[cutAt - 1];
        const uint32 last = points[cutAt];
        const Interval<float> step(Fraction(before), Fraction(last));
        const float fraction = math::Clamp(FractionWithin(step, cut_), LeastCutFraction, 1.0f);
        skeleton_.points[last] =
            PointBetween(source_.points[before], source_.points[last], fraction);
        ShrinkRadius(points, cutAt, branch.IsTrunk(),
                     (static_cast<float>(cutAt) + fraction) / static_cast<float>(points.Size()));
    }

    // 남은 점의 굵기를 남은 점 수의 비율로 줄인다.
    void ShrinkRadius(Span<const uint32> points, usize last, bool isTrunk, float ratio) noexcept {
        const float base = source_.points[points[0]].radius;
        const float tip = source_.points[points[last]].radius;
        const float newTip = skeleton_.points[points[last]].radius * ratio;
        for (usize at = isTrunk ? 0 : 1; at <= last; ++at) {
            const float fraction =
                FractionWithin(Interval<float>(tip, base), source_.points[points[at]].radius);
            skeleton_.points[points[at]].radius = math::Lerp(newTip, base * ratio, fraction);
        }
    }

    const PlantSkeletonTree& tree_;
    const PlantSkeleton& source_;
    PlantSkeleton& skeleton_;
    PlantRemovalMarks& marks_;
    PlantCarveBasis basis_;
    float cut_;
    Interval<float> range_;
};

// 밑동부터 자르기에서 식물 하나가 옮겨 가는 만큼이다.
struct BottomCut {
    float drop = 0.0f;
    float length = 0.0f;
    float seedLength = 0.0f;
};

// 줄기의 아래를 자르고 새 밑동이 된 점을 옮긴다. 돌려주는 값은 남은 점이 함께 움직일 만큼이다.
BottomCut CarveTrunk(const PlantSkeletonTree& tree, uint32 trunk, float carve,
                     PlantSkeleton& skeleton, PlantRemovalMarks& marks) noexcept {
    const Span<const uint32> points = skeleton.PointsOf(skeleton.branches[trunk]);
    const float from = skeleton.points[points[0]].lengthFromRoot;
    const float to = skeleton.points[points[points.Size() - 1]].lengthFromRoot;
    const float cut = math::Lerp(from, to, carve);
    usize next = 0;
    while (next < points.Size() && skeleton.points[points[next]].lengthFromRoot < cut) {
        ++next;
    }

    if (next == 0 || next == points.Size()) {
        return {};
    }

    const usize base = next - 1;
    for (const uint32 child : tree.Children(trunk)) {
        if (tree.AttachIndex(child) <= base) {
            marks.branches[child] = true;
        }
    }

    for (usize at = 0; at < base; ++at) {
        marks.points[points[at]] = true;
    }

    const PlantPoint& above = skeleton.points[points[next]];
    PlantPoint& kept = skeleton.points[points[base]];
    const Interval<float> step(kept.lengthFromRoot, above.lengthFromRoot);
    const float fraction = math::Clamp(FractionWithin(step, cut), LeastCutFraction, 1.0f);
    const float ground = skeleton.points[points[0]].position.z;
    const uint32 number = kept.budNumber;
    kept = PointBetween(kept, above, fraction);
    kept.budNumber = number;
    return {.drop = kept.position.z - ground,
            .length = kept.lengthFromRoot,
            .seedLength = kept.lengthFromSeed};
}

Result<void> CarveFromBottom(float carve, const PlantSkeletonTree& tree, PlantSkeleton& skeleton,
                             PlantRemovalMarks& marks) noexcept {
    Array<BottomCut> cuts(skeleton.points.GetAllocator());
    if (auto sized = cuts.TryResize(skeleton.branches.Size()); !sized) {
        return sized;
    }

    for (const uint32 index : tree.Order()) {
        const PlantBranch& branch = skeleton.branches[index];
        cuts[index] = branch.IsTrunk() ? CarveTrunk(tree, index, carve, skeleton, marks)
                                       : cuts[tree.Parent(index)];
        const Span<const uint32> points = skeleton.PointsOf(branch);
        for (usize at = branch.IsTrunk() ? 0 : 1; at < points.Size(); ++at) {
            PlantPoint& point = skeleton.points[points[at]];
            point.position.z -= cuts[index].drop;
            point.lengthFromRoot = math::Max(point.lengthFromRoot - cuts[index].length, 0.0f);
            point.lengthFromSeed = math::Max(point.lengthFromSeed - cuts[index].seedLength, 0.0f);
        }
    }

    return Result<void>::Success();
}

// 가지의 값이다. 길이와 굵기는 그 식물의 가장 큰 값으로 나누기 전이다.
float RemovalValue(const PlantSkeleton& skeleton, const PlantSkeletonTree& tree, uint32 index,
                   uint32 root, PlantRemoveBasis basis) noexcept {
    const PlantBranch& branch = skeleton.branches[index];
    const Span<const uint32> points = skeleton.PointsOf(branch);
    const uint32 last = points[points.Size() - 1];
    switch (basis) {
    case PlantRemoveBasis::Length:
        return skeleton.points[last].lengthFromRoot - skeleton.points[points[0]].lengthFromRoot;
    case PlantRemoveBasis::Radius:
        return BranchBaseRadius(skeleton, tree, index);
    case PlantRemoveBasis::Light:
        // 끝 점은 아직 빛을 재지 않은 새 눈이다.
        return skeleton.growth[points[points.Size() - 2]].light.branch;
    case PlantRemoveBasis::Age: {
        const int32 rootAge = skeleton.growth[root].development.branchAge;
        // 나이를 모르는 식물은 빼지 않는다.
        return rootAge > 0 ? static_cast<float>(skeleton.growth[last].development.branchAge) /
                                 static_cast<float>(rootAge)
                           : 1.0f;
    }
    case PlantRemoveBasis::Generation:
        break;
    }

    return 1.0f / static_cast<float>(branch.generation);
}

// 선분 하나의 안쪽에서 가장 멀리 벗어난 점이다.
struct WidestPoint {
    usize at = 0;
    float distanceSquared = 0.0f;
};

WidestPoint FindWidest(const PlantSkeleton& skeleton, Span<const uint32> points, usize first,
                       usize last) noexcept {
    WidestPoint widest;
    const Segment<float> line(skeleton.points[points[first]].position,
                              skeleton.points[points[last]].position);
    for (usize at = first + 1; at < last; ++at) {
        auto distance = TryDistanceSquared(line, skeleton.points[points[at]].position);
        if (distance && distance.Value() > widest.distanceSquared) {
            widest = {at, distance.Value()};
        }
    }

    return widest;
}

// 가지 안에서 이어진 점의 구간이다. 두 끝을 포함한다.
struct PointRun {
    usize first = 0;
    usize last = 0;
};

// 가지 안에서 갈라지는 점으로 나눈 구간마다 visit(PointRun)을 부른다.
template <class Visit>
void ForEachPlantSegment(const PlantSkeletonTree& tree, uint32 branch, usize pointCount,
                         Visit&& visit) noexcept {
    usize first = 0;
    for (const uint32 child : tree.Children(branch)) {
        if (const usize at = tree.AttachIndex(child); at > first) {
            visit(PointRun{first, at});
            first = at;
        }
    }

    if (pointCount - 1 > first) {
        visit(PointRun{first, pointCount - 1});
    }
}

// 구간 하나에서 벗어남이 tolerance 안쪽인 점을 표시한다(Douglas-Peucker). 구간을 쌓아 두고 나눈다.
Result<void> MarkStraightPoints(const PlantSkeleton& skeleton, Span<const uint32> points,
                                PointRun whole, float toleranceSquared, Array<PointRun>& waiting,
                                Array<bool>& removed) noexcept {
    waiting.Clear();
    if (auto added = waiting.TryPushBack(whole); !added) {
        return added;
    }

    while (!waiting.IsEmpty()) {
        const PointRun piece = waiting.TryPopBack().Value();
        const WidestPoint widest = FindWidest(skeleton, points, piece.first, piece.last);
        if (widest.distanceSquared <= toleranceSquared) {
            for (usize at = piece.first + 1; at < piece.last; ++at) {
                removed[points[at]] = true;
            }

            continue;
        }

        auto added = waiting.TryPushBack(PointRun{piece.first, widest.at});
        if (added) {
            added = waiting.TryPushBack(PointRun{widest.at, piece.last});
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CarvePlant(const PlantCarveSettings& settings, const PlantSkeletonTree& tree,
                        PlantSkeleton& skeleton) noexcept {
    if (settings.carve == 0.0f || skeleton.points.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& allocator = skeleton.points.GetAllocator();
    PlantRemovalMarks marks(allocator);
    PlantSkeleton made(allocator);
    if (auto begun = marks.Begin(skeleton); !begun) {
        return begun;
    }

    if (auto copied = made.CopyFrom(skeleton); !copied) {
        return copied;
    }

    if (settings.basis == PlantCarveBasis::FromBottom) {
        if (auto carved = CarveFromBottom(settings.carve, tree, made, marks); !carved) {
            return carved;
        }
    } else {
        TopCarver(settings, tree, skeleton, made, marks).Carve();
    }

    auto removed = RemoveFromPlantSkeleton(made, tree, marks.points.View(), marks.branches.View());
    if (removed) {
        skeleton = Move(made);
    }

    return removed;
}

Result<void> RemovePlantBranches(const PlantRemoveBranchesSettings& settings,
                                 const PlantSkeletonTree& tree, PlantSkeleton& skeleton) noexcept {
    const PlantRemoveBasis basis = settings.basis;
    if (skeleton.points.IsEmpty()) {
        return Result<void>::Success();
    }

    if ((basis == PlantRemoveBasis::Light || basis == PlantRemoveBasis::Age) &&
        !skeleton.HasGrowth()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Allocator& allocator = skeleton.points.GetAllocator();
    PlantRemovalMarks marks(allocator);
    Array<uint32> trunks(allocator);
    Array<float> values(allocator);
    Array<float> largest(allocator);
    auto begun = marks.Begin(skeleton);
    for (Array<float>* rows : {&values, &largest}) {
        if (begun) {
            begun = rows->TryResize(skeleton.branches.Size());
        }
    }

    if (begun) {
        begun = trunks.TryResize(skeleton.branches.Size());
    }

    if (!begun) {
        return begun;
    }

    for (const uint32 index : tree.Order()) {
        const bool isTrunk = skeleton.branches[index].IsTrunk();
        const uint32 trunk = isTrunk ? index : trunks[tree.Parent(index)];
        trunks[index] = trunk;
        if (isTrunk) {
            continue;
        }

        const uint32 root = skeleton.PointsOf(skeleton.branches[trunk])[0];
        // 붙은 점은 부모의 것이라, 점이 그것뿐인 가지에는 세대 말고 잴 것이 없다.
        const bool hasOwnPoint = skeleton.branches[index].pointCount > 1;
        values[index] = hasOwnPoint || basis == PlantRemoveBasis::Generation
                            ? RemovalValue(skeleton, tree, index, root, basis)
                            : 0.0f;
        largest[trunk] = math::Max(largest[trunk], values[index]);
    }

    const bool isRatio = basis == PlantRemoveBasis::Length || basis == PlantRemoveBasis::Radius;
    for (usize index = 0; index < values.Size(); ++index) {
        const float whole = isRatio ? largest[trunks[index]] : 1.0f;
        // 식물의 모든 값이 0이면 견줄 것이 없다.
        marks.branches[index] = !skeleton.branches[index].IsTrunk() && whole > 0.0f &&
                                values[index] / whole < settings.threshold;
    }

    return RemoveFromPlantSkeleton(skeleton, tree, marks.points.View(), marks.branches.View());
}

Result<void> SimplifyPlant(const PlantSimplifySettings& settings, const PlantSkeletonTree& tree,
                           PlantSkeleton& skeleton) noexcept {
    if (settings.amount == 0.0f || skeleton.points.IsEmpty()) {
        return Result<void>::Success();
    }

    float widest = 0.0f;
    for (const uint32 index : tree.Order()) {
        const Span<const uint32> points = skeleton.PointsOf(skeleton.branches[index]);
        ForEachPlantSegment(tree, index, points.Size(), [&](PointRun run) noexcept {
            widest = math::Max(widest,
                               FindWidest(skeleton, points, run.first, run.last).distanceSquared);
        });
    }

    Allocator& allocator = skeleton.points.GetAllocator();
    PlantRemovalMarks marks(allocator);
    Array<PointRun> waiting(allocator);
    auto marked = marks.Begin(skeleton);
    const float toleranceSquared = settings.amount * settings.amount * widest;
    for (const uint32 index : tree.Order()) {
        const Span<const uint32> points = skeleton.PointsOf(skeleton.branches[index]);
        ForEachPlantSegment(tree, index, points.Size(), [&](PointRun run) noexcept {
            if (marked) {
                marked = MarkStraightPoints(skeleton, points, run, toleranceSquared, waiting,
                                            marks.points);
            }
        });
    }

    if (!marked) {
        return marked;
    }

    return RemoveFromPlantSkeleton(skeleton, tree, marks.points.View(), marks.branches.View());
}

} // namespace rocks::plant
