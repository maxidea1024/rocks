#include "BakeVolumeRefiner.h"

#include <Base/NumericLimits.h>
#include <Core/Math/IntersectionDetail.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Scene/BakeBlendMode.h>

#include "../Scene/BakeImportanceBox.h"
#include "BakeBoxTriangle.h"

namespace rocks::ignis {

namespace BakeVolumeRefiner_cpp {

// 칸을 넓히는 비율이다. 라이트맵이 있는 표면은 곁만, 없는 표면은 볼륨에서 빛을 받으므로 더 넓게
// 본다(UE AdaptiveVolumetricLightmap.cpp).
constexpr double LightmappedExpansion = 0.1;
constexpr double UnmappedExpansion = 0.25;
// 광원을 볼 때 칸의 반 변을 넓히는 비율이다.
constexpr double LightExpansion = 0.1;
// 이보다 밝은 광원의 곁을 세분한다(UE LightBrightnessSubdivideThreshold).
constexpr float LightThreshold = 0.3f;
// 이보다 작은 삼각형(cm²)은 넓이가 없다고 본다.
constexpr double MinimumArea = 1.0e-5;
constexpr double Unlimited = NumericLimits<double>::Max();
// 칸의 범위를 구할 때의 여유다. 겹침은 분리축 판정이 정하므로 반올림만 덮으면 된다.
constexpr double RangeSlack = 1.0e-3;
constexpr uint32 TestPointCount = 4;
constexpr double TestPoints[TestPointCount][3] = {
    {0.25, 0.25, 0.25}, {0.75, 0.75, 0.25}, {0.75, 0.25, 0.75}, {0.25, 0.75, 0.75}};

// 정수 구간이다. 비었으면 last가 first보다 작다.
struct Range {
    int32 first = 0;
    int32 last = -1;
};

// [low, high]에 닿는 칸 가운데 0..count에 드는 것이다. low와 high는 칸 단위다.
Range CellRange(double low, double high, int32 count) noexcept {
    const double first = math::Floor(low - RangeSlack);
    const double last = math::Floor(high + RangeSlack);
    if (!(first < count) || !(last >= 0.0)) {
        return Range{};
    }

    return Range{static_cast<int32>(math::Max(first, 0.0)),
                 static_cast<int32>(math::Min(last, static_cast<double>(count - 1)))};
}

struct CellBounds {
    Range x;
    Range y;
    Range z;
};

BakeBox BoxOf(const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept {
    BakeBox box;
    box.Add(a);
    box.Add(b);
    box.Add(c);
    return box;
}

CellBounds CellBoundsOf(const BakeBox& box, double margin, const Vec3d& low, double edge,
                        const IntVec3& count) noexcept {
    return CellBounds{CellRange((box.low.x - margin - low.x) / edge,
                                (box.high.x + margin - low.x) / edge, count.x),
                      CellRange((box.low.y - margin - low.y) / edge,
                                (box.high.y + margin - low.y) / edge, count.y),
                      CellRange((box.low.z - margin - low.z) / edge,
                                (box.high.z + margin - low.z) / edge, count.z)};
}

bool DoBoxesTouch(const BakeBox& left, const BakeBox& right) noexcept {
    return left.low.x <= right.high.x && right.low.x <= left.high.x && left.low.y <= right.high.y &&
           right.low.y <= left.high.y && left.low.z <= right.high.z && right.low.z <= left.high.z;
}

Vec3d TestPointOf(const BakeBox& box, uint32 index) noexcept {
    const Vec3d size = box.high - box.low;
    return box.low + Vec3d(size.x * TestPoints[index][0], size.y * TestPoints[index][1],
                           size.z * TestPoints[index][2]);
}

bool IsInside(const VolumeShape& shape, const Vec3d& point) noexcept {
    auto distance = TryDistanceToVolume(shape, point);
    return distance && distance.Value() <= 0.0;
}

bool TouchesShape(const VolumeShape& shape, const BakeBox& box) noexcept {
    for (uint32 index = 0; index < TestPointCount; ++index) {
        if (IsInside(shape, TestPointOf(box, index))) {
            return true;
        }
    }

    return false;
}

constexpr uint32 ChildIndex(int32 x, int32 y, int32 z) noexcept {
    return static_cast<uint32>(x + BakeVolumeBrickSize * (y + BakeVolumeBrickSize * z));
}

} // namespace BakeVolumeRefiner_cpp

BakeVolumeRefiner::BakeVolumeRefiner(const BakeScene& scene, Allocator& allocator) noexcept
    : scene_(&scene), allocator_(&allocator), importance_(allocator), lights_(allocator),
      refs_(allocator), firstRef_(allocator) {
}

ErrorCode BakeVolumeRefiner::Prepare() noexcept {
    range_ = BakeImportanceBox(*scene_);
    BakeBox shapes;
    for (const BakeImportanceVolume& volume : scene_->importanceVolumes) {
        const BakeBox box = BakeShapeBox(volume.shape);
        shapes.Add(box.low);
        shapes.Add(box.high);
        if (!importance_.TryPushBack(box)) {
            return ErrorCode::OutOfMemory;
        }
    }

    // 볼륨이 없거나 크기가 0이면 BakeImportanceBox처럼 자동으로 만든 범위를 쓴다.
    if (shapes.isEmpty || !((shapes.high - shapes.low).LengthSquared() > 0.0)) {
        importance_.Clear();
        if (!importance_.TryPushBack(range_)) {
            return ErrorCode::OutOfMemory;
        }
    }

    for (const BakeLight& light : scene_->lights) {
        if (light.mobility != BakeLightMobility::Static ||
            light.type == BakeLightType::Directional) {
            continue;
        }

        if (!lights_.TryPushBack(
                Light{&light, MakeBakeLightEmitter(light), BakeLightSphere(light).radius})) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

template <class Visit>
void BakeVolumeRefiner::ForEachTriangle(const Visit& visit) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    for (uint32 number = 0; number < scene_->instances.Size(); ++number) {
        const BakeInstance& instance = scene_->instances[number];
        if (instance.lod != 0 || !HasBakeInstanceFlag(instance, BakeInstanceFlags::CastShadow)) {
            continue;
        }

        const BakeMesh& mesh = scene_->meshes[instance.mesh];
        for (usize section = 0; section < mesh.sections.Size(); ++section) {
            const uint32 combo = scene_->instanceMaterials[instance.firstMaterial + section];
            if (IsTranslucentBakeBlend(scene_->materialSurfaces[combo].blendMode)) {
                continue;
            }

            for (uint32 index = 0; index < mesh.sections[section].triangleCount; ++index) {
                const Ref ref{number, mesh.sections[section].firstIndex + index * 3};
                const Triangle triangle = ReadTriangle(ref);
                if (triangle.area > MinimumArea) {
                    visit(ref, triangle);
                }
            }
        }
    }
}

BakeVolumeRefiner::Triangle BakeVolumeRefiner::ReadTriangle(const Ref& ref) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    const BakeInstance& instance = scene_->instances[ref.instance];
    const BakeMesh& mesh = scene_->meshes[instance.mesh];
    const uint32 corners[] = {mesh.indices[ref.firstIndex], mesh.indices[ref.firstIndex + 1],
                              mesh.indices[ref.firstIndex + 2]};
    Triangle out;
    out.a = Vec3d(TransformBakePoint(instance.localToWorld, mesh.positions[corners[0]]));
    out.b = Vec3d(TransformBakePoint(instance.localToWorld, mesh.positions[corners[1]]));
    out.c = Vec3d(TransformBakePoint(instance.localToWorld, mesh.positions[corners[2]]));
    out.area = Cross(out.b - out.a, out.c - out.a).Length() * 0.5;
    out.level = instance.level;
    if (instance.lightmapResolution == 0 || mesh.lightmapUvs.IsEmpty() || !(out.area > 0.0)) {
        out.expansion = UnmappedExpansion;
        out.texelDensity = Unlimited;
        return out;
    }

    const Vec2 uvA = mesh.lightmapUvs[corners[0]];
    const Vec2 uvB = mesh.lightmapUvs[corners[1]];
    const Vec2 uvC = mesh.lightmapUvs[corners[2]];
    const double uvArea = math::Abs((double{uvB.x} - uvA.x) * (double{uvC.y} - uvA.y) -
                                    (double{uvC.x} - uvA.x) * (double{uvB.y} - uvA.y)) *
                          0.5;
    const double resolution = instance.lightmapResolution;
    out.expansion = LightmappedExpansion;
    out.texelDensity = 2.0 * uvArea * resolution * resolution / out.area;
    return out;
}

ErrorCode BakeVolumeRefiner::Bin(const BakeVolumeGrid& grid) noexcept {
    using namespace BakeVolumeRefiner_cpp;
    grid_ = grid;
    const usize count = TopCount();
    firstRef_.Clear();
    if (!firstRef_.TryResize(count + 1)) {
        return ErrorCode::OutOfMemory;
    }

    const double cellEdge =
        grid.cellSize * BakeVolumeBrickSize * BakeVolumeBrickCells(BakeVolumeCoarsestStep - 1);
    const double topEdge = cellEdge * BakeVolumeBrickSize;
    // 삼각형이 넓힌 칸에 닿을 수 있는 가장 거친 벽돌마다 부른다.
    const auto forEachTop = [&](const Triangle& triangle, const auto& visit) noexcept {
        const CellBounds bounds =
            CellBoundsOf(BoxOf(triangle.a, triangle.b, triangle.c), triangle.expansion * cellEdge,
                         grid.minimum, topEdge, grid.topBricks);
        for (int32 z = bounds.z.first; z <= bounds.z.last; ++z) {
            for (int32 y = bounds.y.first; y <= bounds.y.last; ++y) {
                for (int32 x = bounds.x.first; x <= bounds.x.last; ++x) {
                    visit(static_cast<usize>(x) +
                          static_cast<usize>(grid.topBricks.x) *
                              (static_cast<usize>(y) +
                               static_cast<usize>(grid.topBricks.y) * static_cast<usize>(z)));
                }
            }
        }
    };

    ForEachTriangle([&](const Ref&, const Triangle& triangle) noexcept {
        forEachTop(triangle, [&](usize top) noexcept { ++firstRef_[top]; });
    });

    uint64 total = 0;
    for (uint64& first : firstRef_) {
        const uint64 size = first;
        first = total;
        total += size;
    }

    refs_.Clear();
    if (!refs_.TryResize(static_cast<usize>(total))) {
        return ErrorCode::OutOfMemory;
    }

    // 채우는 동안 시작이 끝으로 밀리므로 마지막에 한 칸씩 되돌린다.
    ForEachTriangle([&](const Ref& ref, const Triangle& triangle) noexcept {
        forEachTop(triangle, [&](usize top) noexcept {
            refs_[static_cast<usize>(firstRef_[top])] = ref;
            ++firstRef_[top];
        });
    });
    for (usize top = count; top > 0; --top) {
        firstRef_[top] = firstRef_[top - 1];
    }

    firstRef_[0] = 0;
    return ErrorCode::None;
}

usize BakeVolumeRefiner::TopCount() const noexcept {
    return static_cast<usize>(grid_.topBricks.x) * static_cast<usize>(grid_.topBricks.y) *
           static_cast<usize>(grid_.topBricks.z);
}

IntVec3 BakeVolumeRefiner::TopCell(usize top) const noexcept {
    const usize width = static_cast<usize>(grid_.topBricks.x);
    const usize height = static_cast<usize>(grid_.topBricks.y);
    return IntVec3(static_cast<int32>(top % width), static_cast<int32>(top / width % height),
                   static_cast<int32>(top / (width * height))) *
           BakeVolumeBrickCells(BakeVolumeCoarsestStep);
}

Span<const BakeVolumeRefiner::Ref> BakeVolumeRefiner::RefsOf(usize top) const noexcept {
    const usize first = static_cast<usize>(firstRef_[top]);
    return refs_.View().Slice(first, static_cast<usize>(firstRef_[top + 1]) - first);
}

ErrorCode BakeVolumeRefiner::Refine(usize top, uint32 finestStep,
                                    Array<BakeVolumeBrick>& out) const noexcept {
    return RefineBrick(TopCell(top), BakeVolumeCoarsestStep, RefsOf(top),
                       Output{&out, nullptr, finestStep});
}

ErrorCode BakeVolumeRefiner::Measure(usize top, Array<BakeVolumeDistance>& out) const noexcept {
    return RefineBrick(TopCell(top), BakeVolumeCoarsestStep, RefsOf(top), Output{nullptr, &out, 0});
}

ErrorCode BakeVolumeRefiner::RefineBrick(const IntVec3& cell, uint32 step, Span<const Ref> refs,
                                         const Output& output) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    const uint32 childStep = step - 1;
    const int32 childCells = BakeVolumeBrickCells(childStep);
    const double edge = grid_.cellSize * BakeVolumeBrickSize * childCells;
    const Vec3d low = grid_.PointAt(cell * BakeVolumeBrickSize);
    // 삼각형마다 닿은 칸의 bit다.
    Array<uint64> reached(*allocator_);
    if (!reached.TryResize(refs.Size())) {
        return ErrorCode::OutOfMemory;
    }

    uint64 touched = 0;
    uint32 owners[BakeVolumeBrickPoints];
    for (uint32& owner : owners) {
        owner = NumericLimits<uint32>::Max();
    }

    for (usize index = 0; index < refs.Size(); ++index) {
        const Triangle triangle = ReadTriangle(refs[index]);
        const uint64 cells = CellsReached(triangle, low, edge);
        reached[index] = cells;
        touched |= cells;
        for (uint32 child = 0; child < BakeVolumeBrickPoints && cells >> child != 0; ++child) {
            if ((cells >> child & 1u) != 0) {
                owners[child] = math::Min(owners[child], triangle.level);
            }
        }
    }

    Array<Ref> childRefs(*allocator_);
    for (int32 z = 0; z < BakeVolumeBrickSize; ++z) {
        for (int32 y = 0; y < BakeVolumeBrickSize; ++y) {
            for (int32 x = 0; x < BakeVolumeBrickSize; ++x) {
                const uint32 childIndex = ChildIndex(x, y, z);
                const Vec3d childLow = low + Vec3d(x * edge, y * edge, z * edge);
                const BakeBox box{childLow, childLow + Vec3d(edge, edge, edge), false};
                const Decision decision = Decide(box, childStep, (touched >> childIndex & 1u) != 0);
                if (decision == Decision::Keep) {
                    continue;
                }

                // 더 거친 벽돌은 늘 주 Level의 것이다.
                const bool hasOwner = childStep == 0 && decision == Decision::Geometry;
                const BakeVolumeBrick child{cell + IntVec3(x, y, z) * childCells, childStep,
                                            hasOwner ? owners[childIndex] : 0u};
                if (const ErrorCode error =
                        Emit(child, decision, refs, reached.View(), childIndex, output);
                    error != ErrorCode::None) {
                    return error;
                }

                if (childStep <= output.finestStep) {
                    continue;
                }

                childRefs.Clear();
                for (usize index = 0; index < refs.Size(); ++index) {
                    if ((reached[index] >> childIndex & 1u) != 0 &&
                        !childRefs.TryPushBack(refs[index])) {
                        return ErrorCode::OutOfMemory;
                    }
                }

                if (const ErrorCode error =
                        RefineBrick(child.cell, childStep, childRefs.View(), output);
                    error != ErrorCode::None) {
                    return error;
                }
            }
        }
    }

    return ErrorCode::None;
}

uint64 BakeVolumeRefiner::CellsReached(const Triangle& triangle, const Vec3d& low,
                                       double edge) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    // 표본 간격보다 성긴 라이트맵이다. 곁의 공간도 자세할 까닭이 없다.
    const double spacing = edge / BakeVolumeBrickSize;
    if (triangle.texelDensity * spacing * spacing < 1.0) {
        return 0;
    }

    const double margin = triangle.expansion * edge;
    const CellBounds bounds =
        CellBoundsOf(BoxOf(triangle.a, triangle.b, triangle.c), margin, low, edge,
                     IntVec3(BakeVolumeBrickSize, BakeVolumeBrickSize, BakeVolumeBrickSize));
    const double half = edge * 0.5 + margin;
    uint64 cells = 0;
    for (int32 z = bounds.z.first; z <= bounds.z.last; ++z) {
        for (int32 y = bounds.y.first; y <= bounds.y.last; ++y) {
            for (int32 x = bounds.x.first; x <= bounds.x.last; ++x) {
                const Vec3d center =
                    low + Vec3d((x + 0.5) * edge, (y + 0.5) * edge, (z + 0.5) * edge);
                if (DoesBakeTriangleReachBox(triangle.a, triangle.b, triangle.c, center,
                                             Vec3d(half, half, half))) {
                    cells |= uint64{1} << ChildIndex(x, y, z);
                }
            }
        }
    }

    return cells;
}

BakeVolumeRefiner::Decision BakeVolumeRefiner::Decide(const BakeBox& box, uint32 childStep,
                                                      bool hasGeometry) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    bool isImportant = false;
    for (const BakeBox& importance : importance_) {
        isImportant = isImportant || DoBoxesTouch(importance, box);
    }

    if (!isImportant) {
        return Decision::Keep;
    }

    uint32 minimum = 0;
    uint32 maximum = BakeDensityVolumeMaxMipLevel;
    bool isLimited = false;
    for (const BakeDensityVolume& volume : scene_->densityVolumes) {
        if (!TouchesShape(volume.shape, box)) {
            continue;
        }

        minimum =
            isLimited ? math::Min(minimum, volume.allowedMipLevelMin) : volume.allowedMipLevelMin;
        maximum =
            isLimited ? math::Min(maximum, volume.allowedMipLevelMax) : volume.allowedMipLevelMax;
        isLimited = true;
    }

    if (isLimited && childStep < minimum) {
        return Decision::Keep;
    }

    if (isLimited && childStep >= maximum) {
        return Decision::Forced;
    }

    if (hasGeometry) {
        return Decision::Geometry;
    }

    return IsLit(box) ? Decision::Light : Decision::Keep;
}

bool BakeVolumeRefiner::IsLit(const BakeBox& box) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    const Vec3d half = (box.high - box.low) * 0.5;
    const Vec3d margin = half * LightExpansion;
    const BakeBox expanded{box.low - margin, box.high + margin, false};
    const double cellRadius = half.Length();
    for (const Light& light : lights_) {
        if (!DoesBakeLightReachBox(*light.light, expanded)) {
            continue;
        }

        if (light.radius < cellRadius) {
            return true;
        }

        for (uint32 index = 0; index < TestPointCount; ++index) {
            if (EstimateBakeLight(light.emitter, Vec3(TestPointOf(box, index)),
                                  BakeLightUse::Direct) > LightThreshold) {
                return true;
            }
        }
    }

    return false;
}

ErrorCode BakeVolumeRefiner::Emit(const BakeVolumeBrick& child, Decision decision,
                                  Span<const Ref> refs, Span<const uint64> reached,
                                  uint32 childIndex, const Output& output) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    if (output.bricks != nullptr) {
        return output.bricks->TryPushBack(child) ? ErrorCode::None : ErrorCode::OutOfMemory;
    }

    if (child.step != 0) {
        return ErrorCode::None;
    }

    const double distance =
        decision == Decision::Forced ? 0.0 : MeanDistance(child.cell, refs, reached, childIndex);
    return output.distances->TryPushBack(BakeVolumeDistance{child.cell, distance})
               ? ErrorCode::None
               : ErrorCode::OutOfMemory;
}

double BakeVolumeRefiner::MeanDistance(const IntVec3& cell, Span<const Ref> refs,
                                       Span<const uint64> reached, uint32 child) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    // 벽돌 안의 자리 (¼, ¾)³에서 잰다.
    constexpr uint32 PointCount = BakeBox::CornerCount;
    const double edge = grid_.cellSize * BakeVolumeBrickSize;
    const Vec3d low = grid_.PointAt(cell * BakeVolumeBrickSize);
    const Vec3d inset(edge * 0.25, edge * 0.25, edge * 0.25);
    const BakeBox points{low + inset, low + inset * 3.0, false};
    double nearest[PointCount];
    for (double& distance : nearest) {
        distance = Unlimited;
    }

    bool isFound = false;
    for (usize index = 0; index < refs.Size(); ++index) {
        if ((reached[index] >> child & 1u) == 0) {
            continue;
        }

        isFound = true;
        const Triangle triangle = ReadTriangle(refs[index]);
        for (uint32 point = 0; point < PointCount; ++point) {
            const Vec3d at = points.CornerAt(point);
            const Vec3d closest = detail::ClosestOnTriangle(at, triangle.a, triangle.b, triangle.c);
            nearest[point] = math::Min(nearest[point], (closest - at).LengthSquared());
        }
    }

    if (!isFound) {
        return Unlimited;
    }

    double sum = 0.0;
    for (const double squared : nearest) {
        sum += math::Sqrt(squared);
    }

    return sum / PointCount;
}

} // namespace rocks::ignis
