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
// 묶음을 나눠 담는 일의 크기와 수의 한도다. 일마다 가장 거친 벽돌 수만큼의 표가 들어 수를 묶는다.
constexpr uint64 MinimumChunkClusters = 1024;
constexpr uint64 MaximumChunks = 64;
// 상자의 꼭짓점과 삼각형을 float로 따로 옮겨 생기는 차이의 비율이다.
constexpr double TransformSlack = 2.0e-6;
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

double LargestOf(const Vec3& value) noexcept {
    return math::Max(math::Abs(double{value.x}),
                     math::Max(math::Abs(double{value.y}), math::Abs(double{value.z})));
}

// 라이트맵이 있는 표면이다. 나머지는 볼륨에서 빛을 받는다.
bool HasLightmap(const BakeInstance& instance, const BakeMesh& mesh) noexcept {
    return instance.lightmapResolution != 0 && !mesh.lightmapUvs.IsEmpty();
}

// 벽돌 안에서 거리를 재는 자리와 자리마다 가장 가까운 삼각형까지의 거리의 제곱이다.
struct NearestPoints {
    BakeBox points;
    double squared[BakeBox::CornerCount];
};

double MeanOf(const NearestPoints& nearest) noexcept {
    double sum = 0.0;
    for (const double squared : nearest.squared) {
        sum += math::Sqrt(squared);
    }

    return sum / BakeBox::CornerCount;
}

constexpr uint32 ChildIndex(int32 x, int32 y, int32 z) noexcept {
    return static_cast<uint32>(x + BakeVolumeBrickSize * (y + BakeVolumeBrickSize * z));
}

} // namespace BakeVolumeRefiner_cpp

BakeVolumeRefiner::BakeVolumeRefiner(const BakeScene& scene, Allocator& allocator) noexcept
    : scene_(&scene), allocator_(&allocator), importance_(allocator), lights_(allocator),
      densities_(allocator), clusters_(allocator), chunks_(allocator), refs_(allocator),
      firstRef_(allocator), parts_(allocator), middles_(allocator) {
}

ErrorCode BakeVolumeRefiner::Prepare(BakeWorkSplitter& splitter) noexcept {
    if (const ErrorCode error = MeasureBakeImportanceBox(*scene_, *allocator_, range_);
        error != ErrorCode::None) {
        return error;
    }

    BakeBox shapes;
    for (const BakeImportanceVolume& volume : scene_->importanceVolumes) {
        const BakeBox box = BakeShapeBox(volume.shape);
        shapes.Add(box.low);
        shapes.Add(box.high);
        if (!importance_.TryPushBack(box)) {
            return ErrorCode::OutOfMemory;
        }
    }

    // 볼륨이 없거나 크기가 0이면 MeasureBakeImportanceBox처럼 자동으로 만든 범위를 쓴다.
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

    for (const BakeDensityVolume& volume : scene_->densityVolumes) {
        if (!densities_.TryPushBack(Density{&volume, BakeShapeBox(volume.shape)})) {
            return ErrorCode::OutOfMemory;
        }
    }

    const ErrorCode error = BuildClusters(splitter);
    return error == ErrorCode::None ? ListChunks() : error;
}

ErrorCode BakeVolumeRefiner::BuildClusters(BakeWorkSplitter& splitter) noexcept {
    const usize count = scene_->meshes.Size();
    Array<uint8> isUsed(*allocator_);
    if (!isUsed.TryResize(count) || !clusters_.TryReserve(count)) {
        return ErrorCode::OutOfMemory;
    }

    for (usize mesh = 0; mesh < count; ++mesh) {
        (void)clusters_.TryEmplaceBack(*allocator_);
    }

    for (const BakeInstance& instance : scene_->instances) {
        if (instance.lod == 0 && HasBakeInstanceFlag(instance, BakeInstanceFlags::CastShadow)) {
            isUsed[instance.mesh] = 1;
        }
    }

    return splitter.ForEach(count, [&](usize mesh) noexcept {
        return isUsed[mesh] != 0 ? clusters_[mesh].Build(scene_->meshes[mesh]) : ErrorCode::None;
    });
}

uint32 BakeVolumeRefiner::OccludingClusters(uint32 instance, uint32 section) const noexcept {
    const BakeInstance& owner = scene_->instances[instance];
    if (owner.lod != 0 || !HasBakeInstanceFlag(owner, BakeInstanceFlags::CastShadow)) {
        return 0;
    }

    const uint32 combo = scene_->instanceMaterials[owner.firstMaterial + section];
    return IsTranslucentBakeBlend(scene_->materialSurfaces[combo].blendMode)
               ? 0
               : clusters_[owner.mesh].CountOf(section);
}

ErrorCode BakeVolumeRefiner::ListChunks() noexcept {
    using namespace BakeVolumeRefiner_cpp;
    const auto forEachSection = [&](const auto& visit) noexcept {
        for (uint32 instance = 0; instance < scene_->instances.Size(); ++instance) {
            const BakeMesh& mesh = scene_->meshes[scene_->instances[instance].mesh];
            for (uint32 section = 0; section < mesh.sections.Size(); ++section) {
                visit(instance, section, OccludingClusters(instance, section));
            }
        }
    };

    uint64 total = 0;
    forEachSection([&](uint32, uint32, uint32 count) noexcept { total += count; });
    const uint64 size = math::Max(MinimumChunkClusters, total / MaximumChunks + 1);
    // 작은 인스턴스가 많아도 일이 늘지 않게 앞의 일을 채운 뒤 새로 시작한다.
    uint64 room = 0;
    bool isListed = true;
    forEachSection([&](uint32 instance, uint32 section, uint32 count) noexcept {
        for (uint32 first = 0; first < count && isListed;) {
            if (room == 0) {
                isListed =
                    static_cast<bool>(chunks_.TryPushBack(Chunk{instance, section, first, 0}));
                room = size;
                continue;
            }

            const uint32 taken = static_cast<uint32>(math::Min<uint64>(room, count - first));
            chunks_[chunks_.Size() - 1].count += taken;
            room -= taken;
            first += taken;
        }
    });
    return isListed ? ErrorCode::None : ErrorCode::OutOfMemory;
}

template <class Visit>
void BakeVolumeRefiner::ForEachCluster(const Chunk& chunk, const Visit& visit) const noexcept {
    uint32 remaining = chunk.count;
    uint32 section = chunk.section;
    uint32 first = chunk.cluster;
    for (uint32 instance = chunk.instance; remaining > 0; ++instance) {
        const uint32 mesh = scene_->instances[instance].mesh;
        for (; section < scene_->meshes[mesh].sections.Size() && remaining > 0; ++section) {
            const uint32 count = OccludingClusters(instance, section);
            for (uint32 index = first; index < count && remaining > 0; ++index) {
                visit(Ref{instance, clusters_[mesh].FirstOf(section) + index});
                --remaining;
            }

            first = 0;
        }

        section = 0;
    }
}

template <class Visit>
void BakeVolumeRefiner::ForEachTriangle(const Ref& ref, const Visit& visit) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    const BakeInstance& instance = scene_->instances[ref.instance];
    for (const uint32 firstIndex : clusters_[instance.mesh].TrianglesOf(ref.cluster)) {
        const Triangle triangle = ReadTriangle(instance, firstIndex);
        if (triangle.area > MinimumArea) {
            visit(triangle);
        }
    }
}

BakeBox BakeVolumeRefiner::ClusterBox(const Ref& ref) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    const BakeInstance& instance = scene_->instances[ref.instance];
    const BakeBox& local = clusters_[instance.mesh].At(ref.cluster).box;
    const BakeTransform& transform = instance.localToWorld;
    const Vec3d far(math::Max(math::Abs(local.low.x), math::Abs(local.high.x)),
                    math::Max(math::Abs(local.low.y), math::Abs(local.high.y)),
                    math::Max(math::Abs(local.low.z), math::Abs(local.high.z)));
    const double slack = (LargestOf(transform.axisX) * far.x + LargestOf(transform.axisY) * far.y +
                          LargestOf(transform.axisZ) * far.z + LargestOf(transform.translation)) *
                         TransformSlack;
    BakeBox box = TransformBakeBox(transform, local);
    box.low = box.low - Vec3d(slack, slack, slack);
    box.high = box.high + Vec3d(slack, slack, slack);
    return box;
}

BakeVolumeRefiner::Triangle BakeVolumeRefiner::ReadTriangle(const BakeInstance& instance,
                                                            uint32 firstIndex) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    const BakeMesh& mesh = scene_->meshes[instance.mesh];
    const uint32 corners[] = {mesh.indices[firstIndex], mesh.indices[firstIndex + 1],
                              mesh.indices[firstIndex + 2]};
    Triangle out;
    out.a = Vec3d(TransformBakePoint(instance.localToWorld, mesh.positions[corners[0]]));
    out.b = Vec3d(TransformBakePoint(instance.localToWorld, mesh.positions[corners[1]]));
    out.c = Vec3d(TransformBakePoint(instance.localToWorld, mesh.positions[corners[2]]));
    out.area = Cross(out.b - out.a, out.c - out.a).Length() * 0.5;
    out.level = instance.level;
    if (!HasLightmap(instance, mesh) || !(out.area > 0.0)) {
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

ErrorCode BakeVolumeRefiner::Bin(const BakeVolumeGrid& grid, BakeWorkSplitter& splitter) noexcept {
    using namespace BakeVolumeRefiner_cpp;
    grid_ = grid;
    const usize count = TopCount();
    // 일마다 가장 거친 벽돌에 담을 수다. 나중에는 담을 자리다.
    Array<uint64> places(*allocator_);
    firstRef_.Clear();
    if (!firstRef_.TryResize(count + 1) || !places.TryResize(count * chunks_.Size())) {
        return ErrorCode::OutOfMemory;
    }

    const double cellEdge =
        grid.cellSize * BakeVolumeBrickSize * BakeVolumeBrickCells(BakeVolumeCoarsestStep - 1);
    const double topEdge = cellEdge * BakeVolumeBrickSize;
    // 묶음이 넓힌 칸에 닿을 수 있는 가장 거친 벽돌마다 부른다.
    const auto forEachTop = [&](const Ref& ref, const auto& visit) noexcept {
        const BakeInstance& instance = scene_->instances[ref.instance];
        const double expansion = HasLightmap(instance, scene_->meshes[instance.mesh])
                                     ? LightmappedExpansion
                                     : UnmappedExpansion;
        const CellBounds bounds = CellBoundsOf(ClusterBox(ref), expansion * cellEdge, grid.minimum,
                                               topEdge, grid.topBricks);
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

    const ErrorCode counted = splitter.ForEach(chunks_.Size(), [&](usize chunk) noexcept {
        uint64* const row = places.Data() + chunk * count;
        ForEachCluster(chunks_[chunk], [&](const Ref& ref) noexcept {
            forEachTop(ref, [&](usize top) noexcept { ++row[top]; });
        });
        return ErrorCode::None;
    });
    if (counted != ErrorCode::None) {
        return counted;
    }

    // 벽돌마다 일의 순서로 이으면 목록의 순서가 스레드 수와 관계없이 같다.
    uint64 total = 0;
    for (usize top = 0; top < count; ++top) {
        firstRef_[top] = total;
        for (usize chunk = 0; chunk < chunks_.Size(); ++chunk) {
            uint64& place = places[chunk * count + top];
            const uint64 size = place;
            place = total;
            total += size;
        }
    }

    firstRef_[count] = total;
    refs_.Clear();
    if (!refs_.TryResize(static_cast<usize>(total))) {
        return ErrorCode::OutOfMemory;
    }

    return splitter.ForEach(chunks_.Size(), [&](usize chunk) noexcept {
        uint64* const row = places.Data() + chunk * count;
        ForEachCluster(chunks_[chunk], [&](const Ref& ref) noexcept {
            forEachTop(ref, [&](usize top) noexcept {
                refs_[static_cast<usize>(row[top])] = ref;
                ++row[top];
            });
        });
        return ErrorCode::None;
    });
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

Span<const BakeVolumeRefiner::Ref> BakeVolumeRefiner::MiddleRefs(usize middle) const noexcept {
    const Middle& at = middles_[middle];
    const Part& part = parts_[at.top];
    const usize first = part.firstRef[at.index];
    return part.refs.View().Slice(first, part.firstRef[at.index + 1] - first);
}

ErrorCode BakeVolumeRefiner::RefineTops(BakeWorkSplitter& splitter) noexcept {
    const usize count = TopCount();
    parts_.Clear();
    middles_.Clear();
    if (!parts_.TryReserve(count)) {
        return ErrorCode::OutOfMemory;
    }

    for (usize top = 0; top < count; ++top) {
        (void)parts_.TryEmplaceBack(*allocator_);
    }

    const ErrorCode error =
        splitter.ForEach(count, [&](usize top) noexcept { return RefineTop(top); });
    if (error != ErrorCode::None) {
        return error;
    }

    for (uint32 top = 0; top < count; ++top) {
        for (uint32 index = 0; index < parts_[top].bricks.Size(); ++index) {
            if (!middles_.TryPushBack(Middle{top, index})) {
                return ErrorCode::OutOfMemory;
            }
        }
    }

    return ErrorCode::None;
}

ErrorCode BakeVolumeRefiner::RefineTop(usize top) noexcept {
    const Span<const Ref> refs = RefsOf(top);
    Part& part = parts_[top];
    // 묶음마다 닿은 칸의 bit다.
    Array<uint64> reached(*allocator_);
    if (!part.firstRef.TryPushBack(usize{0}) || !reached.TryResize(refs.Size())) {
        return ErrorCode::OutOfMemory;
    }

    return ForEachChild(
        TopCell(top), BakeVolumeCoarsestStep, refs,
        [&](usize index, const Triangle&, uint64 cells) noexcept { reached[index] |= cells; },
        [&](const BakeVolumeBrick& child, Decision, uint32 childIndex) noexcept {
            for (usize index = 0; index < refs.Size(); ++index) {
                if ((reached[index] >> childIndex & 1u) != 0 &&
                    !part.refs.TryPushBack(refs[index])) {
                    return ErrorCode::OutOfMemory;
                }
            }

            return part.bricks.TryPushBack(child) && part.firstRef.TryPushBack(part.refs.Size())
                       ? ErrorCode::None
                       : ErrorCode::OutOfMemory;
        });
}

ErrorCode BakeVolumeRefiner::Refine(usize middle, Array<BakeVolumeBrick>& out) const noexcept {
    return ForEachChild(
        MiddleAt(middle).cell, 1, MiddleRefs(middle),
        [](usize, const Triangle&, uint64) noexcept {},
        [&](const BakeVolumeBrick& child, Decision, uint32) noexcept {
            return out.TryPushBack(child) ? ErrorCode::None : ErrorCode::OutOfMemory;
        });
}

ErrorCode BakeVolumeRefiner::Measure(usize middle, Array<BakeVolumeDistance>& out) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    // 벽돌 안의 자리 (¼, ¾)³에서 잰다.
    const double edge = grid_.cellSize * BakeVolumeBrickSize;
    const Vec3d inset(edge * 0.25, edge * 0.25, edge * 0.25);
    const IntVec3 cell = MiddleAt(middle).cell;
    NearestPoints nearest[BakeVolumeBrickPoints];
    for (int32 z = 0; z < BakeVolumeBrickSize; ++z) {
        for (int32 y = 0; y < BakeVolumeBrickSize; ++y) {
            for (int32 x = 0; x < BakeVolumeBrickSize; ++x) {
                const Vec3d low = grid_.PointAt((cell + IntVec3(x, y, z)) * BakeVolumeBrickSize);
                NearestPoints& at = nearest[ChildIndex(x, y, z)];
                at.points = BakeBox{low + inset, low + inset * 3.0, false};
                for (double& squared : at.squared) {
                    squared = Unlimited;
                }
            }
        }
    }

    uint64 found = 0;
    return ForEachChild(
        cell, 1, MiddleRefs(middle),
        [&](usize, const Triangle& triangle, uint64 cells) noexcept {
            found |= cells;
            for (uint32 child = 0; child < BakeVolumeBrickPoints && cells >> child != 0; ++child) {
                if ((cells >> child & 1u) == 0) {
                    continue;
                }

                NearestPoints& at = nearest[child];
                for (uint32 corner = 0; corner < BakeBox::CornerCount; ++corner) {
                    const Vec3d point = at.points.CornerAt(corner);
                    const Vec3d closest =
                        detail::ClosestOnTriangle(point, triangle.a, triangle.b, triangle.c);
                    at.squared[corner] =
                        math::Min(at.squared[corner], (closest - point).LengthSquared());
                }
            }
        },
        [&](const BakeVolumeBrick& child, Decision decision, uint32 childIndex) noexcept {
            const double distance = decision == Decision::Forced      ? 0.0
                                    : (found >> childIndex & 1u) != 0 ? MeanOf(nearest[childIndex])
                                                                      : Unlimited;
            return out.TryPushBack(BakeVolumeDistance{child.cell, distance})
                       ? ErrorCode::None
                       : ErrorCode::OutOfMemory;
        });
}

template <class Touch, class Visit>
ErrorCode BakeVolumeRefiner::ForEachChild(const IntVec3& cell, uint32 step, Span<const Ref> refs,
                                          const Touch& touch, const Visit& visit) const noexcept {
    using namespace BakeVolumeRefiner_cpp;
    const uint32 childStep = step - 1;
    const int32 childCells = BakeVolumeBrickCells(childStep);
    const double edge = grid_.cellSize * BakeVolumeBrickSize * childCells;
    const Vec3d low = grid_.PointAt(cell * BakeVolumeBrickSize);
    uint64 touched = 0;
    uint32 owners[BakeVolumeBrickPoints];
    for (uint32& owner : owners) {
        owner = NumericLimits<uint32>::Max();
    }

    for (usize index = 0; index < refs.Size(); ++index) {
        ForEachTriangle(refs[index], [&](const Triangle& triangle) noexcept {
            const uint64 cells = CellsReached(triangle, low, edge);
            if (cells == 0) {
                return;
            }

            touched |= cells;
            touch(index, triangle, cells);
            for (uint32 child = 0; child < BakeVolumeBrickPoints && cells >> child != 0; ++child) {
                if ((cells >> child & 1u) != 0) {
                    owners[child] = math::Min(owners[child], triangle.level);
                }
            }
        });
    }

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
                if (const ErrorCode error = visit(child, decision, childIndex);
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
    for (const Density& density : densities_) {
        const BakeDensityVolume& volume = *density.volume;
        if (!DoBoxesTouch(density.box, box) || !TouchesShape(volume.shape, box)) {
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

} // namespace rocks::ignis
