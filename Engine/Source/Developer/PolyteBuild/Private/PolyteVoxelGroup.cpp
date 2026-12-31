#include "PolyteVoxelGroup.h"

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

#include "PolyteAttachedRoots.h"
#include "PolyteBoxPartition.h"
#include "PolyteSphereMath.h"
#include "PolyteVoxelBricks.h"
#include "PolyteVoxelCode.h"
#include "PolyteVoxelFill.h"

namespace rocks::polyte_build {

namespace {

namespace polyte_voxel_group {

// 첫 크기는 넓이로 어림한 것의 이 배다. 어림이 크면 필요보다 거칠어지므로 작게 시작한다(UE).
constexpr double FirstSizeScale = 0.75;
constexpr double SizeStep = 1.1;
// 칸이 너무 많아 세다가 그만두었거나, 일부만 재어 보고 넘친다고 본 때의 걸음이다.
constexpr double LargeSizeStep = 1.25;
constexpr uint32 MaxAttempts = 64;

// 칸 번호가 넘치지 않게 하는 한계다: 상자의 가장 긴 변의 칸 수와, 좌표의 float 간격의 배수.
constexpr double MaxCellsAcross = 32768.0;
constexpr double MinSizeInSteps = 4.0;
constexpr double FloatStep = 1.0 / 8388608.0;

constexpr usize CellsPerVoxel = 4;
constexpr usize ExtraCells = 4096;

// 이보다 적게 쏘면 우연히 놓친 칸일 수 있어 다음 단계가 다시 본다.
constexpr uint32 TrustedRays = 32;

// 칸이 많으면 이만큼에 하나만 먼저 재어, 넘칠 것이 분명한 크기를 거른다.
constexpr usize ProbeStride = 8;
constexpr usize ProbeMinCells = 512;
constexpr double ProbeMargin = 1.5;

struct BoneWeight {
    uint32 bone = 0;
    double weight = 0.0;
};

class GroupVoxelizer {
public:
    GroupVoxelizer(const GroupReductionInput& input, GroupReduction& out) noexcept
        : input_(input), set_(*input.set), settings_(*input.voxels), source_(*input.voxelSource),
          out_(out), allocator_(out.parents.clusters.GetAllocator()), voxels_(allocator_),
          dropped_(allocator_), bricks_(allocator_), parts_(allocator_), weights_(allocator_),
          row_(allocator_) {
    }

    Result<bool> Run(float limit) noexcept {
        MeasureGroup();
        if (parentCount_ >= input_.children.Size() && !input_.shrinkRoot) {
            return Result<bool>::Success(false);
        }

        // 저장하는 값이 float이므로 칸도 그 값으로 나눈다. 아니면 자리가 조금씩 어긋난다.
        double size = Stored(FirstSize());
        for (uint32 attempt = 0; attempt < MaxAttempts && size < static_cast<double>(limit) &&
                                 size < static_cast<double>(PolyteRootError);
             ++attempt) {
            auto fitted = Try(size);
            if (!fitted) {
                return Result<bool>::Failure(fitted.Error());
            }

            if (fitted.Value() == Fit::Fits) {
                if (auto appended = Append(size); !appended) {
                    return Result<bool>::Failure(appended.Error());
                }

                return Result<bool>::Success(true);
            }

            size = Stored(size * (fitted.Value() == Fit::FarTooMany ? LargeSizeStep : SizeStep));
        }

        return Result<bool>::Success(false);
    }

private:
    enum class Fit : uint8 {
        Fits,
        TooMany,
        FarTooMany
    };

    static double Stored(double size) noexcept {
        return static_cast<double>(static_cast<float>(size));
    }

    void MeasureGroup() noexcept {
        uint64 vertices = 0;
        uint64 items = 0;
        bool first = true;
        for (const uint32 child : input_.children) {
            const PolyteCluster& cluster = set_.clusters[child];
            vertices += cluster.vertexCount;
            items += cluster.triangleCount + cluster.brickCount;
            area_ += static_cast<double>(cluster.surfaceArea);
            childError_ = math::Max(childError_, static_cast<double>(cluster.lodError));
            const Vec3d low(cluster.boxMin);
            const Vec3d high(cluster.boxMax);
            boxMin_ = first ? low
                            : Vec3d(math::Min(boxMin_.x, low.x), math::Min(boxMin_.y, low.y),
                                    math::Min(boxMin_.z, low.z));
            boxMax_ = first ? high
                            : Vec3d(math::Max(boxMax_.x, high.x), math::Max(boxMax_.y, high.y),
                                    math::Max(boxMax_.z, high.z));
            first = false;
        }

        targetVoxels_ = math::Max<uint64>(vertices * 3 / 4, 1);
        const uint64 byItems = (items + 2 * input_.brickLimit - 1) / (2 * input_.brickLimit);
        const uint64 byVoxels = (targetVoxels_ + voxelLimit_ - 1) / voxelLimit_;
        parentCount_ = static_cast<uint32>(math::Max(byItems, byVoxels));
        if (input_.shrinkRoot) {
            parentCount_ = 1;
            targetVoxels_ = math::Min<uint64>(targetVoxels_, voxelLimit_);
        }
    }

    double FirstSize() const noexcept {
        const Vec3d span = boxMax_ - boxMin_;
        const double longest = math::Max(span.x, math::Max(span.y, span.z));
        const double farthest =
            math::Max(math::Max(math::Max(math::Abs(boxMin_.x), math::Abs(boxMax_.x)),
                                math::Max(math::Abs(boxMin_.y), math::Abs(boxMax_.y))),
                      math::Max(math::Abs(boxMin_.z), math::Abs(boxMax_.z)));
        const double byArea =
            math::Sqrt(area_ / static_cast<double>(targetVoxels_)) * FirstSizeScale;
        const double smallest =
            math::Max(longest / MaxCellsAcross, farthest * FloatStep * MinSizeInSteps);
        // 모든 점이 원점인 묶음도 크기를 갖게 한다.
        return math::Max(math::Max(childError_, byArea), math::Max(smallest, 1.0e-6));
    }

    Result<Fit> Failed(ErrorCode error = ErrorCode::OutOfMemory) const noexcept {
        return Result<Fit>::Failure(error);
    }

    Result<void> FillCells(VoxelFill& fill) const noexcept {
        for (usize index = 0; index < input_.children.Size(); ++index) {
            const uint32 child = input_.children[index];
            const PolyteCluster& cluster = set_.clusters[child];
            const Placement* const placement =
                input_.placements.IsEmpty() ? nullptr : input_.placements[index];
            const Span<const Vec3> positions = set_.Positions(cluster);
            const Span<const uint8> triangles = set_.Triangles(cluster);
            for (usize first = 0; first < triangles.Size() && !fill.IsFull(); first += 3) {
                if (auto added = fill.AddTriangle(positions[triangles[first]],
                                                  positions[triangles[first + 1]],
                                                  positions[triangles[first + 2]]);
                    !added) {
                    return added;
                }
            }

            const auto childSize = static_cast<double>(cluster.voxelSize);
            for (const PolyteBrick& brick : set_.Bricks(cluster)) {
                for (uint32 cell = 0; cell < 64 && !fill.IsFull(); ++cell) {
                    if ((brick.mask >> cell & 1) == 0) {
                        continue;
                    }

                    if (auto added = AddChildCell(fill, CellOf(brick, cell), childSize, placement);
                        !added) {
                        return added;
                    }
                }
            }

            for (const VoxelCell& cell : input_.dropped->Of(child)) {
                if (fill.IsFull()) {
                    break;
                }

                if (auto added = AddChildCell(fill, cell, childSize, placement); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    static Result<void> AddChildCell(VoxelFill& fill, const VoxelCell& cell, double childSize,
                                     const Placement* placement) noexcept {
        return placement != nullptr ? fill.AddPlacedCell(cell, childSize, *placement)
                                    : fill.AddCell(cell, childSize);
    }

    static VoxelCell CellOf(const PolyteBrick& brick, uint32 cell) noexcept {
        return VoxelCell{brick.x + static_cast<int32>(cell % 4),
                         brick.y + static_cast<int32>(cell / 4 % 4),
                         brick.z + static_cast<int32>(cell / 16)};
    }

    bool Thins() const noexcept {
        return settings_.rayCount > 1 && !settings_.opacity;
    }

    // 칸 일부만 재어 남을 voxel 수를 어림한다. 분명히 넘치면 참이다.
    bool ProbeOverflows(const VoxelCells& cells) const noexcept {
        if (!Thins() || cells.cells.Size() < ProbeMinCells) {
            return false;
        }

        double coverage = 0.0;
        usize probed = 0;
        for (usize at = 0; at < cells.cells.Size(); at += ProbeStride, ++probed) {
            coverage += MeasureVoxel(source_, settings_, cells.cells[at], cells.size).coverage;
        }

        const double expected =
            coverage / static_cast<double>(probed) * static_cast<double>(cells.cells.Size());
        return expected > static_cast<double>(targetVoxels_) * ProbeMargin;
    }

    Result<Fit> Try(double size) noexcept {
        voxels_.Clear();
        dropped_.Clear();
        VoxelFill fill(allocator_, size,
                       static_cast<usize>(targetVoxels_) * CellsPerVoxel + ExtraCells);
        if (auto filled = FillCells(fill); !filled) {
            return Failed(filled.Error());
        }

        if (fill.IsFull()) {
            return Result<Fit>::Success(Fit::FarTooMany);
        }

        VoxelCells cells(allocator_);
        if (auto taken = fill.TakeSorted(cells); !taken) {
            return Failed(taken.Error());
        }

        if (ProbeOverflows(cells)) {
            return Result<Fit>::Success(Fit::FarTooMany);
        }

        if (!voxels_.TryReserve(math::Max<usize>(cells.cells.Size(), 1))) {
            return Failed();
        }

        for (const VoxelCell& cell : cells.cells) {
            const VoxelMeasure measure = MeasureVoxel(source_, settings_, cell, size);
            if (measure.coverage > 0.0) {
                Voxel voxel;
                voxel.cell = cell;
                voxel.measure = measure;
                voxel.section = source_.SectionAt(measure.point);
                (void)voxels_.TryPushBack(voxel);
            } else if (settings_.rayCount < TrustedRays) {
                if (!dropped_.TryPushBack(cell)) {
                    return Failed();
                }
            }
        }

        if (voxels_.IsEmpty()) {
            KeepOne(size);
        } else if (Thins()) {
            if (auto thinned = ThinVoxels(voxels_, dropped_); !thinned) {
                return Failed(thinned.Error());
            }
        }

        if (voxels_.Size() > targetVoxels_) {
            return Result<Fit>::Success(Fit::TooMany);
        }

        if (auto built = BuildVoxelBricks(voxels_.View(), bricks_); !built) {
            return Failed(built.Error());
        }

        if (bricks_.bricks.Size() > static_cast<usize>(parentCount_) * input_.brickLimit) {
            return Result<Fit>::Success(Fit::TooMany);
        }

        auto split = SplitBricks();
        if (!split) {
            return Failed(split.Error());
        }

        return Result<Fit>::Success(split.Value() ? Fit::Fits : Fit::TooMany);
    }

    // 묶음이 화면에서 사라지지 않도록 첫 정점의 자리에 voxel 하나를 둔다. 자리는 미리 잡혀 있다.
    void KeepOne(double size) noexcept {
        const PolyteCluster& cluster = set_.clusters[input_.children[0]];
        const Vec3d place = Vec3d(set_.positions[cluster.firstVertex]) / size;
        Voxel voxel;
        voxel.cell = VoxelCell{static_cast<int32>(deterministic::Floor(place.x)),
                               static_cast<int32>(deterministic::Floor(place.y)),
                               static_cast<int32>(deterministic::Floor(place.z))};
        voxel.measure.coverage = 1.0;
        voxel.vertex = cluster.firstVertex;
        voxel.section = cluster.IsVoxels() ? set_.Bricks(cluster)[0].section
                                           : set_.TriangleSections(cluster)[0];
        (void)voxels_.TryPushBack(voxel);
    }

    static uint32 VoxelCount(const PolyteBrick& brick) noexcept {
        return static_cast<uint32>(platform::PlatformMath::PopCount64(brick.mask));
    }

    static Vec3d BrickSpan(const PolyteBrick& brick) noexcept {
        VoxelCell last;
        for (uint32 cell = 0; cell < 64; ++cell) {
            if ((brick.mask >> cell & 1) != 0) {
                last.x = math::Max(last.x, static_cast<int32>(cell % 4));
                last.y = math::Max(last.y, static_cast<int32>(cell / 4 % 4));
                last.z = math::Max(last.z, static_cast<int32>(cell / 16));
            }
        }

        return Vec3d(last.x + 1.0, last.y + 1.0, last.z + 1.0);
    }

    Result<bool> SplitBricks() noexcept {
        Array<PartitionBox> boxes(allocator_);
        if (!boxes.TryReserve(bricks_.bricks.Size())) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        for (const PolyteBrick& brick : bricks_.bricks) {
            const Vec3d low(brick.x, brick.y, brick.z);
            (void)boxes.TryPushBack(
                PartitionBox{Vec3(low), Vec3(low + BrickSpan(brick)), VoxelCount(brick)});
        }

        BoxPartitionLimits limits;
        limits.maxItems = input_.brickLimit;
        limits.maxWeight = voxelLimit_;
        limits.maxParts = parentCount_;
        return PartitionBoxes(boxes.View(), limits, parts_);
    }

    Result<void> Append(double size) noexcept {
        GroupReduction result(allocator_);
        result.parents.format = set_.format;
        const auto stored = static_cast<float>(size);
        for (uint32 part = 0; part < parts_.PartCount(); ++part) {
            if (auto appended = AppendCluster(parts_.Part(part), stored, result); !appended) {
                out_.issue = result.issue;
                return appended;
            }
        }

        if (auto shared = ShareDropped(result); !shared) {
            return shared;
        }

        result.error = stored;
        result.reduced = true;
        out_ = Move(result);
        return Result<void>::Success();
    }

    Result<void> AppendCluster(Span<const uint32> bricks, float size,
                               GroupReduction& result) noexcept {
        PolyteClusterSet& to = result.parents;
        PolyteCluster cluster;
        cluster.firstVertex = static_cast<uint32>(to.positions.Size());
        cluster.firstTriangle = static_cast<uint32>(to.triangleSections.Size());
        cluster.firstBrick = static_cast<uint32>(to.bricks.Size());
        cluster.firstVoxel = static_cast<uint32>(to.voxelShapes.Size());
        cluster.brickCount = static_cast<uint32>(bricks.Size());
        cluster.voxelSize = size;
        const auto side = static_cast<double>(size);
        Array<Vec3> corners(allocator_);
        if (!corners.TryReserve(bricks.Size() * 8)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        uint32 sections = 0;
        for (usize at = 0; at < bricks.Size(); ++at) {
            PolyteBrick brick = bricks_.bricks[bricks[at]];
            const uint32 firstVoxel = brick.firstVoxel;
            const uint32 count = VoxelCount(brick);
            const Vec3d low(brick.x, brick.y, brick.z);
            const Vec3d span = BrickSpan(brick);
            sections += at == 0 || bricks_.bricks[bricks[at - 1]].section != brick.section ? 1 : 0;
            brick.firstVoxel = cluster.vertexCount;
            cluster.edgeLength =
                math::Max(cluster.edgeLength, static_cast<float>(span.Length() * side));
            for (uint32 corner = 0; corner < 8; ++corner) {
                const Vec3d step((corner & 1) != 0 ? span.x : 0.0, (corner & 2) != 0 ? span.y : 0.0,
                                 (corner & 4) != 0 ? span.z : 0.0);
                (void)corners.TryPushBack(Vec3((low + step) * side));
            }

            weights_.Clear();
            for (uint32 index = 0; index < count; ++index) {
                const Voxel& voxel = voxels_[bricks_.voxels[firstVoxel + index]];
                if (auto appended = AppendVoxel(voxel, side, to); !appended) {
                    return appended;
                }
            }

            brick.bone = HeaviestBone();
            cluster.vertexCount += count;
            if (!to.bricks.TryPushBack(brick)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (sections > PolyteClusterMaxSections) {
            result.issue = PolyteDagIssue::TooManyMaterials;
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        cluster.boxMin = corners[0];
        cluster.boxMax = corners[0];
        for (const Vec3& corner : corners) {
            cluster.boxMin =
                Vec3(math::Min(cluster.boxMin.x, corner.x), math::Min(cluster.boxMin.y, corner.y),
                     math::Min(cluster.boxMin.z, corner.z));
            cluster.boxMax =
                Vec3(math::Max(cluster.boxMax.x, corner.x), math::Max(cluster.boxMax.y, corner.y),
                     math::Max(cluster.boxMax.z, corner.z));
        }

        cluster.sphere = EnclosePoints(corners.View());
        cluster.lodSphere = cluster.sphere;
        return to.clusters.TryPushBack(cluster);
    }

    Result<void> AppendVoxel(const Voxel& voxel, double size, PolyteClusterSet& to) noexcept {
        PolyteVoxelShape shape;
        if (voxel.vertex != Voxel::Measured) {
            const usize stride = set_.format.Stride();
            row_.Clear();
            if (!row_.TryAppend(set_.attributes.View().Slice(voxel.vertex * stride, stride))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (auto added = AddInfluences(row_.View(), 1.0); !added) {
                return added;
            }
        } else {
            if (auto read = ReadPoint(voxel.measure.point); !read) {
                return read;
            }

            if (settings_.normalDistribution) {
                const SggxLobe lobe = FitSggxLobe(voxel.measure.shape);
                const Vec3d normal = source_.NormalAt(voxel.measure.point);
                const Vec3d axis = Dot(normal, lobe.axis) < 0.0 ? -lobe.axis : lobe.axis;
                SetNormal(axis);
                shape.roughness = EncodeSggxRoughness(lobe.roughness);
            }

            if (settings_.opacity) {
                // 0은 그리지 않는다는 뜻이 되므로 1부터 적는다.
                shape.coverage = static_cast<uint8>(math::Max(
                    deterministic::RoundHalfEven(math::Min(voxel.measure.coverage, 1.0) * 255.0),
                    1.0));
            }
        }

        const Vec3d center((voxel.cell.x + 0.5) * size, (voxel.cell.y + 0.5) * size,
                           (voxel.cell.z + 0.5) * size);
        if (!to.positions.TryPushBack(Vec3(center)) || !to.attributes.TryAppend(row_.View()) ||
            !to.voxelShapes.TryPushBack(shape)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    void SetNormal(const Vec3d& normal) noexcept {
        row_[PolyteVertexFormat::NormalAt] = static_cast<float>(normal.x);
        row_[PolyteVertexFormat::NormalAt + 1] = static_cast<float>(normal.y);
        row_[PolyteVertexFormat::NormalAt + 2] = static_cast<float>(normal.z);
    }

    // 원본의 한 자리에서 속성을 읽어 row_에 둔다. 본의 영향은 weights_에 더한다.
    Result<void> ReadPoint(const SurfacePoint& point) noexcept {
        const WorkMesh& mesh = source_.MeshAt(point);
        const PolyteAttachment* const attachment = source_.AttachmentAt(point);
        const PolyteVertexFormat& format = set_.format;
        const usize stride = format.Stride();
        const uint32* corners = &mesh.indices[usize{point.triangle} * 3];
        const double weights[3] = {1.0 - point.second - point.third, point.second, point.third};
        if (auto filled = FillArray(row_, stride, 0.0f); !filled) {
            return filled;
        }

        uint32 nearest = 0;
        for (uint32 corner = 1; corner < 3; ++corner) {
            nearest = weights[corner] > weights[nearest] ? corner : nearest;
        }

        for (uint32 corner = 0; corner < 3; ++corner) {
            const Span<const float> values =
                mesh.attributes.View().Slice(corners[corner] * stride, stride);
            for (uint32 at = format.ColorAt(); at < format.AttributeCount(); ++at) {
                row_[at] = static_cast<float>(static_cast<double>(row_[at]) +
                                              static_cast<double>(values[at]) * weights[corner]);
            }

            if (attachment == nullptr) {
                if (auto added = AddInfluences(values, weights[corner]); !added) {
                    return added;
                }
            }

            // voxel의 영향은 brick의 본이 대신한다. 칸은 옳은 값으로 채워 둔다.
            for (uint32 at = format.AttributeCount(); corner == nearest && at < stride; ++at) {
                row_[at] = values[at];
            }
        }

        if (attachment != nullptr) {
            WriteAttachmentInfluences(*attachment, format, row_.View());
            if (auto added = AddInfluences(row_.View(), 1.0); !added) {
                return added;
            }
        }

        if (format.tangents) {
            row_[PolyteVertexFormat::TangentAt] = 1.0f;
            row_[PolyteVertexFormat::TangentAt + 3] = 1.0f;
        }

        SetNormal(source_.NormalAt(point));
        return Result<void>::Success();
    }

    Result<void> AddInfluences(Span<const float> values, double scale) noexcept {
        const PolyteVertexFormat& format = set_.format;
        double sum = 0.0;
        for (uint32 index = 0; index < format.influences; ++index) {
            sum += static_cast<double>(values[format.InfluenceAt(index) + 1]);
        }

        for (uint32 index = 0; index < format.influences && sum > 0.0; ++index) {
            const auto bone = static_cast<uint32>(values[format.InfluenceAt(index)]);
            const double weight =
                static_cast<double>(values[format.InfluenceAt(index) + 1]) / sum * scale;
            if (!(weight > 0.0)) {
                continue;
            }

            usize at = 0;
            while (at < weights_.Size() && weights_[at].bone != bone) {
                ++at;
            }

            if (at < weights_.Size()) {
                weights_[at].weight += weight;
            } else if (!weights_.TryPushBack(BoneWeight{bone, weight})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    uint16 HeaviestBone() const noexcept {
        BoneWeight best;
        for (const BoneWeight& item : weights_) {
            if (item.weight > best.weight ||
                (item.weight == best.weight && item.bone < best.bone)) {
                best = item;
            }
        }

        return static_cast<uint16>(best.bone);
    }

    // 뺀 칸을 상자가 가장 가까운 부모에게 나눠 준다.
    Result<void> ShareDropped(GroupReduction& result) const noexcept {
        const auto parents = static_cast<uint32>(result.parents.clusters.Size());
        Array<uint32> owners(allocator_);
        if (!owners.TryReserve(dropped_.Size()) || !result.dropped.TryReserve(dropped_.Size()) ||
            !result.droppedStarts.TryReserve(usize{parents} + 1)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const VoxelCell& cell : dropped_) {
            const auto size = static_cast<double>(result.parents.clusters[0].voxelSize);
            const Vec3d place((cell.x + 0.5) * size, (cell.y + 0.5) * size, (cell.z + 0.5) * size);
            uint32 best = 0;
            double nearest = 0.0;
            for (uint32 parent = 0; parent < parents; ++parent) {
                const PolyteCluster& cluster = result.parents.clusters[parent];
                const Vec3d low(cluster.boxMin);
                const Vec3d high(cluster.boxMax);
                const Vec3d inside(math::Clamp(place.x, low.x, high.x),
                                   math::Clamp(place.y, low.y, high.y),
                                   math::Clamp(place.z, low.z, high.z));
                const double distance = (place - inside).LengthSquared();
                if (parent == 0 || distance < nearest) {
                    best = parent;
                    nearest = distance;
                }
            }

            (void)owners.TryPushBack(best);
        }

        for (uint32 parent = 0; parent < parents; ++parent) {
            (void)result.droppedStarts.TryPushBack(static_cast<uint32>(result.dropped.Size()));
            for (usize at = 0; at < owners.Size(); ++at) {
                if (owners[at] == parent) {
                    (void)result.dropped.TryPushBack(dropped_[at]);
                }
            }
        }

        (void)result.droppedStarts.TryPushBack(static_cast<uint32>(result.dropped.Size()));
        return Result<void>::Success();
    }

    const GroupReductionInput& input_;
    const PolyteClusterSet& set_;
    const PolyteVoxelSettings& settings_;
    const VoxelSource& source_;
    GroupReduction& out_;
    Allocator& allocator_;
    Array<Voxel> voxels_;
    Array<VoxelCell> dropped_;
    VoxelBricks bricks_;
    BoxPartition parts_;
    // brick 하나의 본마다의 무게다.
    Array<BoneWeight> weights_;
    // voxel 하나의 속성이다.
    Array<float> row_;
    Vec3d boxMin_{};
    Vec3d boxMax_{};
    double area_ = 0.0;
    double childError_ = 0.0;
    // 부모 하나가 가질 수 있는 voxel 수다.
    uint32 voxelLimit_ = ClusterVoxelLimit(set_.format);
    uint64 targetVoxels_ = 1;
    uint32 parentCount_ = 1;
};

} // namespace polyte_voxel_group

} // namespace

Result<bool> VoxelizeGroup(const GroupReductionInput& input, float limit,
                           GroupReduction& out) noexcept {
    return polyte_voxel_group::GroupVoxelizer(input, out).Run(limit);
}

} // namespace rocks::polyte_build
