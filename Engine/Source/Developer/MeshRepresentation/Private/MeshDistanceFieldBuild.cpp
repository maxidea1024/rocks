#include <Base/Endian.h>
#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Mesh/StaticMesh/MeshDistanceFieldLayout.h>
#include <MeshRepresentation/MeshDistanceFieldBuild.h>
#include <MeshRepresentation/TriangleBvh.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/LcgFractionStream.h>
#include <Task/ParallelFor.h>

// 메시 거리장 빌드다(Docs/Design/Renderer 37.5a절, UE BuildSignedDistanceField —
// MeshDistanceFieldUtilities.cpp).
namespace rocks {
namespace {

// 부호를 정하는 광선이다: 반구마다 7 × 7 층이다.
constexpr uint32 FieldDirectionGrid = 7;
constexpr uint32 FieldDirections = 2 * FieldDirectionGrid * FieldDirectionGrid;
// 뒷면을 맞은 광선이 이 수 이상이면 안쪽이다(전체의 1/4보다 많음).
constexpr uint32 FieldInsideHits = FieldDirections / 4 + 1;
// 시작점을 뒤로 당기는 몫이다(voxel이 정확히 놓인 삼각형도 맞는다 — 상자 메시에서 흔하다).
constexpr double FieldPullback = 1.0e-4;
// 넓이가 없는 것으로 보는 법선 길이의 제곱이다.
constexpr float FieldMinNormalSquared = 1.0e-8f;
constexpr double FieldMinHalfExtent = 1.0;
// 한 번에 계산하는 brick 수다(임시 메모리 상한 2 MiB).
constexpr usize FieldChunkBricks = 4096;
constexpr uint8 FieldFar = 255;
constexpr uint32 FieldTriangleCorners = 3;

// 메시마다 한 번 정해지는 값이다.
struct FieldScene {
    explicit FieldScene(Allocator& allocator) noexcept
        : bvh(allocator), indices(allocator), twoSided(allocator) {
    }

    TriangleBvh bvh;
    Array<uint32> indices;
    Array<uint8> twoSided;
    Vec3d directions[FieldDirections];
    // 한 면 삼각형이 하나도 없으면 안쪽이 없으므로 광선을 쏘지 않는다.
    bool anyOneSided = false;
};

// 정사각형을 원판으로, 원판을 반구로 옮기는 넓이 보존 사상이다(Shirley·Chiu 1997).
Vec3d FieldHemisphereDirection(double u, double v) noexcept {
    const double x = u * 2.0 - 1.0;
    const double y = v * 2.0 - 1.0;
    if (x == 0.0 && y == 0.0) {
        return Vec3d(0.0, 0.0, 0.0);
    }

    constexpr double quarter = math::Pi<double> / 4.0;
    const bool wide = math::Abs(x) > math::Abs(y);
    const double radius = wide ? x : y;
    const double angle = wide ? quarter * (y / x) : 2.0 * quarter - quarter * (x / y);
    const double squared = radius * radius;
    const double side = radius * math::Sqrt(2.0 - squared);
    return Vec3d(side * deterministic::Cos(angle), side * deterministic::Sin(angle), 1.0 - squared);
}

void FillFieldDirections(Vec3d (&out)[FieldDirections]) noexcept {
    render::LcgFractionStream random(0);
    uint32 next = 0;
    for (uint32 side = 0; side < 2; ++side) {
        for (uint32 x = 0; x < FieldDirectionGrid; ++x) {
            for (uint32 y = 0; y < FieldDirectionGrid; ++y) {
                const double u = (x + static_cast<double>(random.NextFraction())) /
                                 static_cast<double>(FieldDirectionGrid);
                const double v = (y + static_cast<double>(random.NextFraction())) /
                                 static_cast<double>(FieldDirectionGrid);
                Vec3d direction = FieldHemisphereDirection(u, v);
                if (side == 1) {
                    direction.z = -direction.z;
                }

                out[next++] = direction;
            }
        }
    }
}

bool ValidFieldInput(const MeshDistanceFieldInput& input) noexcept {
    const auto positive = [](float value) noexcept {
        return math::IsFinite(value) && value > 0.0f;
    };
    if (!input.bounds.IsValid() || !input.bounds.min.IsFinite() || !input.bounds.max.IsFinite() ||
        !positive(input.resolutionScale) || !positive(input.voxelDensity) ||
        input.maxMeshResolution == 0 || (input.scheduler != nullptr && input.scratch == nullptr)) {
        return false;
    }

    for (const MeshDistanceFieldSection& section : input.sections) {
        const uint64 end = static_cast<uint64>(section.firstIndex) +
                           static_cast<uint64>(section.triangleCount) * FieldTriangleCorners;
        if (end > input.indices.Size()) {
            return false;
        }
    }

    for (const uint32 index : input.indices) {
        if (index >= input.positions.Size()) {
            return false;
        }
    }

    return true;
}

Result<void> CollectFieldTriangles(const MeshDistanceFieldInput& input, FieldScene& scene,
                                   bool& mostlyTwoSided) noexcept {
    uint64 all = 0;
    uint64 twoSided = 0;
    for (const MeshDistanceFieldSection& section : input.sections) {
        const bool sectionTwoSided = input.asIfTwoSided || section.twoSided;
        all += section.triangleCount;
        twoSided += sectionTwoSided ? section.triangleCount : 0;
        for (uint32 triangle = 0; section.included && triangle < section.triangleCount;
             ++triangle) {
            const uint32* corners =
                input.indices.Data() + section.firstIndex + triangle * FieldTriangleCorners;
            const Vec3& a = input.positions[corners[0]];
            const Vec3& b = input.positions[corners[1]];
            const Vec3& c = input.positions[corners[2]];
            if (!(Cross(c - a, b - a).LengthSquared() >= FieldMinNormalSquared)) {
                continue;
            }

            if (auto added =
                    scene.indices.TryAppend(Span<const uint32>(corners, FieldTriangleCorners));
                !added) {
                return added;
            }

            if (auto added = scene.twoSided.TryPushBack(sectionTwoSided ? uint8{1} : uint8{0});
                !added) {
                return added;
            }

            scene.anyOneSided = scene.anyOneSided || !sectionTwoSided;
        }
    }

    mostlyTwoSided = input.asIfTwoSided || twoSided * 4 >= all;
    return Result<void>::Success();
}

// mip 0의 축 하나의 brick 수다.
uint32 FieldBrickCount(double size, double voxelsPerCentimeter, uint32 limit) noexcept {
    const double bricks = platform::PlatformMath::Floor(
        size * voxelsPerCentimeter / MeshDistanceFieldUniqueBrickSize + 0.5);
    return bricks >= limit ? limit : bricks <= 1.0 ? 1u : static_cast<uint32>(bricks);
}

struct FieldCells {
    uint32 x = 1;
    uint32 y = 1;
    uint32 z = 1;
};

FieldCells FieldCellsOf(const MeshDistanceFieldInput& input, const Box<double>& bounds) noexcept {
    // 작가가 배율을 키운 메시만 전체 상한을 쓴다.
    const uint32 voxels =
        input.resolutionScale <= 1.0f ? input.maxMeshResolution / 2 : input.maxMeshResolution;
    const uint32 rounded =
        (voxels + MeshDistanceFieldUniqueBrickSize / 2) / MeshDistanceFieldUniqueBrickSize;
    const uint32 limit = math::Clamp(rounded, 1u, MeshDistanceFieldMaxBricks);
    const double density =
        static_cast<double>(input.voxelDensity) * static_cast<double>(input.resolutionScale);
    const Vec3d size = bounds.Size();
    return FieldCells{FieldBrickCount(size.x, density, limit),
                      FieldBrickCount(size.y, density, limit),
                      FieldBrickCount(size.z, density, limit)};
}

Box<double> FieldFloatBox(const Box<double>& box) noexcept {
    return Box<double>(Vec3d(Vec3(box.min)), Vec3d(Vec3(box.max)));
}

// 한 면 삼각형으로 둘러싸인 점인지다. 답이 정해지면 남은 광선을 쏘지 않는다.
bool IsInsideField(const FieldScene& scene, const Vec3d& position, double band) noexcept {
    uint32 backHits = 0;
    for (uint32 index = 0; index < FieldDirections; ++index) {
        if (backHits + (FieldDirections - index) < FieldInsideHits) {
            return false;
        }

        const Vec3d& direction = scene.directions[index];
        const TriangleBvhHit hit =
            scene.bvh.ClosestHit(position - direction * (FieldPullback * band), direction * band);
        if (hit.triangle != TriangleBvhNoTriangle && hit.backFace &&
            scene.twoSided[hit.triangle] == 0) {
            ++backHits;
            if (backHits >= FieldInsideHits) {
                return true;
            }
        }
    }

    return false;
}

// brick 하나의 값을 채운다. 저장할 brick인지를 돌려준다.
bool BuildFieldBrick(const FieldScene& scene, const MeshDistanceFieldMipLayout& layout,
                     const FieldCells& cell, uint8* out) noexcept {
    const double band = layout.maxDistance / layout.meshToVolumeScale;
    const auto position = [&](uint32 x, uint32 y, uint32 z, double offset) noexcept {
        const Vec3d voxel(cell.x * static_cast<double>(MeshDistanceFieldUniqueBrickSize) + x,
                          cell.y * static_cast<double>(MeshDistanceFieldUniqueBrickSize) + y,
                          cell.z * static_cast<double>(MeshDistanceFieldUniqueBrickSize) + z);
        return layout.volume.min + (voxel + Vec3d::Splat(offset)) * layout.voxelSize;
    };

    // brick 가운데에서 표면이 반 대각선 + 폭보다 멀면 모든 voxel이 폭 밖이다.
    const double halfBrick = MeshDistanceFieldUniqueBrickSize * 0.5;
    const double reach = (band + layout.voxelSize.Length() * halfBrick) * (1.0 + 1.0e-6);
    const double reachSquared = reach * reach;
    if (scene.bvh.ClosestDistanceSquared(position(0, 0, 0, halfBrick), reachSquared) >=
        reachSquared) {
        return false;
    }

    uint8 lowest = FieldFar;
    uint8 highest = 0;
    for (uint32 z = 0; z < MeshDistanceFieldBrickSize; ++z) {
        for (uint32 y = 0; y < MeshDistanceFieldBrickSize; ++y) {
            for (uint32 x = 0; x < MeshDistanceFieldBrickSize; ++x) {
                const Vec3d point = position(x, y, z, 0.0);
                double distance = math::Sqrt(scene.bvh.ClosestDistanceSquared(point, band * band));
                if (distance < band && scene.anyOneSided && IsInsideField(scene, point, band)) {
                    distance = -distance;
                }

                const double unit = (distance / band + 1.0) * 0.5;
                const double rounded = platform::PlatformMath::Floor(unit * 255.0 + 0.5);
                const auto value = static_cast<uint8>(math::Clamp(rounded, 0.0, 255.0));
                *out++ = value;
                lowest = math::Min(lowest, value);
                highest = math::Max(highest, value);
            }
        }
    }

    return lowest < FieldFar && highest > 0;
}

struct FieldChunk {
    const FieldScene* scene = nullptr;
    const MeshDistanceFieldMipLayout* layout = nullptr;
    FieldCells cells;
    uint64 firstCell = 0;
    uint8* bricks = nullptr;
    uint8* stored = nullptr;
    usize begin = 0;
    usize end = 0;
};

// 칸 [begin, end)를 계산한다(결정적 부동소수점 환경 안에서 불린다).
void BuildFieldBricks(void* context) noexcept {
    const FieldChunk& chunk = *static_cast<const FieldChunk*>(context);
    for (usize index = chunk.begin; index < chunk.end; ++index) {
        const uint64 linear = chunk.firstCell + index;
        FieldCells cell;
        cell.x = static_cast<uint32>(linear % chunk.cells.x);
        cell.y = static_cast<uint32>(linear / chunk.cells.x % chunk.cells.y);
        cell.z = static_cast<uint32>(linear / chunk.cells.x / chunk.cells.y);
        const bool stored = BuildFieldBrick(*chunk.scene, *chunk.layout, cell,
                                            chunk.bricks + index * MeshDistanceFieldBrickBytes);
        chunk.stored[index] = stored ? 1 : 0;
    }
}

Result<void> BuildFieldMip(const MeshDistanceFieldInput& input, const FieldScene& scene,
                           const Box<double>& bounds, const FieldCells& cells,
                           MeshDistanceFieldMipData& out) noexcept {
    out.brickCountX = cells.x;
    out.brickCountY = cells.y;
    out.brickCountZ = cells.z;
    const uint64 total = static_cast<uint64>(cells.x) * cells.y * cells.z;
    if (auto sized = out.bytes.TryResize(static_cast<usize>(total) * sizeof(uint32)); !sized) {
        return sized;
    }

    Allocator& allocator = out.bytes.GetAllocator();
    Array<uint8> bricks(allocator);
    Array<uint8> stored(allocator);
    const usize chunkBricks = math::Min(static_cast<usize>(total), FieldChunkBricks);
    if (auto sized = bricks.TryResize(chunkBricks * MeshDistanceFieldBrickBytes); !sized) {
        return sized;
    }

    if (auto sized = stored.TryResize(chunkBricks); !sized) {
        return sized;
    }

    const MeshDistanceFieldMipLayout layout =
        MeshDistanceFieldMipLayoutOf(bounds, cells.x, cells.y, cells.z);
    for (uint64 first = 0; first < total; first += chunkBricks) {
        const auto count =
            static_cast<usize>(math::Min(total - first, static_cast<uint64>(chunkBricks)));
        const auto build = [&](usize begin, usize end) noexcept {
            FieldChunk chunk;
            chunk.scene = &scene;
            chunk.layout = &layout;
            chunk.cells = cells;
            chunk.firstCell = first;
            chunk.bricks = bricks.Data();
            chunk.stored = stored.Data();
            chunk.begin = begin;
            chunk.end = end;
            platform::RunWithDeterministicFloatingPoint(&BuildFieldBricks, &chunk);
        };
        if (input.scheduler == nullptr) {
            build(0, count);
        } else if (auto done = ParallelFor(*input.scheduler, *input.scratch, count, build); !done) {
            return done;
        }

        // 칸 순서대로 이어 붙이므로 결과는 나눈 방법과 무관하다.
        for (usize index = 0; index < count; ++index) {
            uint32 brick = MeshDistanceFieldEmptyBrick;
            if (stored[index] != 0) {
                brick = out.brickCount++;
                const uint8* values = bricks.Data() + index * MeshDistanceFieldBrickBytes;
                if (auto added =
                        out.bytes.TryAppend(Span<const uint8>(values, MeshDistanceFieldBrickBytes));
                    !added) {
                    return added;
                }
            }

            StoreLittleEndian(out.bytes.Data() + static_cast<usize>(first + index) * sizeof(uint32),
                              brick);
        }
    }

    return Result<void>::Success();
}

struct FieldBuildJob {
    const MeshDistanceFieldInput* input = nullptr;
    MeshDistanceFieldResult* result = nullptr;
    Result<void> done = Result<void>::Success();
};

Result<void> BuildField(const MeshDistanceFieldInput& input,
                        MeshDistanceFieldResult& result) noexcept {
    Allocator& allocator = result.mips.GetAllocator();
    FieldScene scene(allocator);
    bool mostlyTwoSided = false;
    if (auto collected = CollectFieldTriangles(input, scene, mostlyTwoSided); !collected) {
        return collected;
    }

    if (scene.indices.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto built = scene.bvh.Build(input.positions, scene.indices.View()); !built) {
        return built;
    }

    FillFieldDirections(scene.directions);

    // 평면도 두께를 갖게 한다.
    const Vec3d center = input.bounds.Center();
    const Vec3d half = input.bounds.HalfExtents();
    const Vec3d extent(math::Max(half.x, FieldMinHalfExtent), math::Max(half.y, FieldMinHalfExtent),
                       math::Max(half.z, FieldMinHalfExtent));
    Box<double> bounds = FieldFloatBox(Box<double>(center - extent, center + extent));
    if (mostlyTwoSided) {
        // 상자 면에 놓인 양면 표면에서도 기울기를 잴 자리를 둔다. 추적 비용이 늘어 이때만 넓힌다.
        const FieldCells cells = FieldCellsOf(input, bounds);
        const Vec3d voxels = Vec3d(cells.x, cells.y, cells.z) *
                             static_cast<double>(MeshDistanceFieldUniqueBrickSize);
        bounds = FieldFloatBox(bounds.ExpandedBy(bounds.Size() / voxels));
    }

    const FieldCells finest = FieldCellsOf(input, bounds);
    if (auto reserved = result.mips.TryReserve(MeshDistanceFieldMips); !reserved) {
        return reserved;
    }

    for (uint32 mip = 0; mip < MeshDistanceFieldMips; ++mip) {
        const auto divided = [mip](uint32 count) noexcept {
            return (count + (1u << mip) - 1) >> mip;
        };
        MeshDistanceFieldMipData data(allocator);
        const FieldCells cells{divided(finest.x), divided(finest.y), divided(finest.z)};
        if (auto built = BuildFieldMip(input, scene, bounds, cells, data); !built) {
            result.mips.Clear();
            return built;
        }

        (void)result.mips.TryPushBack(Move(data));
    }

    result.bounds = bounds;
    result.mostlyTwoSided = mostlyTwoSided;
    return Result<void>::Success();
}

} // namespace

Result<void> BuildMeshDistanceField(const MeshDistanceFieldInput& input,
                                    MeshDistanceFieldResult& result) noexcept {
    result.bounds = Box<double>{};
    result.mostlyTwoSided = false;
    result.mips.Clear();
    if (!ValidFieldInput(input)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    FieldBuildJob job;
    job.input = &input;
    job.result = &result;
    platform::RunWithDeterministicFloatingPoint(
        [](void* context) noexcept {
            FieldBuildJob& run = *static_cast<FieldBuildJob*>(context);
            run.done = BuildField(*run.input, *run.result);
        },
        &job);
    return Move(job.done);
}

} // namespace rocks
