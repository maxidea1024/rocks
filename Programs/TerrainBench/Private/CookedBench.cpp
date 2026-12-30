#include "CookedBench.h"

#include <Compression/Compression.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Terrain/Components/TerrainCookedComponentData.h>
#include <Terrain/Components/TerrainWeightmapAllocation.h>
#include <Terrain/Edit/TerrainMergedData.h>
#include <Terrain/Render/TerrainTextureCodec.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Cook/TerrainComponentCook.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <stdio.h>

// 쿠킹한 지형 텍스처의 크기와 올리는 시간이다(Docs/Design/Terrain 12.5절).
namespace rocks::terrain_bench {

namespace {

constexpr int32 CookedSubsectionQuads = 63;
constexpr int32 CookedSubsections = 2;
constexpr int32 CookedComponentQuads = CookedSubsectionQuads * CookedSubsections;
constexpr int32 CookedComponentSide = CookedComponentQuads + 1;
constexpr int32 CookedComponentsPerSide = 8;
constexpr int32 CookedSide = CookedComponentQuads * CookedComponentsPerSide + 1;
constexpr usize CookedVertexCount = static_cast<usize>(CookedSide) * CookedSide;
constexpr usize CookedComponentVertexCount =
    static_cast<usize>(CookedComponentSide) * CookedComponentSide;
constexpr usize WeightmapChannels = 4;
constexpr double CookedActorScale = 400.0;
constexpr double CookedNanosecondsPerMillisecond = 1.0e6;
constexpr double CookedPercent = 100.0;
// 파일이 없을 때 쓰는 언덕이다(16 bit 높이와 정점당 radian).
constexpr double CookedHillAmplitude = 9000.0;
constexpr double CookedHillFrequencyX = 0.013;
constexpr double CookedHillFrequencyY = 0.009;
// 파일이 없을 때 높이 구간으로 나누는 layer 수와 경계가 섞이는 폭(16 bit 높이)이다.
constexpr usize CookedBandCount = 4;
constexpr double CookedBandBlend = 1500.0;
constexpr double CookedWeightTotal = 255.0;

bool FailCooked(const char* what, ErrorCode error) noexcept {
    printf("TerrainBench: cooked %s: %s\n", what, ErrorCodeName(error));
    return false;
}

// 재는 지형 전체다. 평면은 행 우선이다.
struct CookedTerrain {
    Array<uint16> heights{TerrainAllocator()};
    Array<uint8> normalX{TerrainAllocator()};
    Array<uint8> normalY{TerrainAllocator()};
    Array<Array<uint8>> weights{TerrainAllocator()};
    Array<AssetId> layers{TerrainAllocator()};
};

// 레벨이 올리는 component 행 하나다.
struct CookedRow {
    // 레벨 bulk가 압축한 행이다.
    Array<uint8> bulk{TerrainAllocator()};
    usize rowBytes = 0;
};

// 크기와 channel 수를 모은다.
struct CookedSizes {
    usize heightChain = 0;
    usize weightChain = 0;
    usize heightPacked = 0;
    usize weightPacked = 0;
    usize rows = 0;
    usize bulk = 0;
    usize textures = 0;
    usize channels = 0;
};

// 올리는 일의 구간이다.
enum CookedSegment : usize {
    SegmentBulk,
    SegmentRead,
    SegmentHeight,
    SegmentWeight,
    SegmentTotal,
    SegmentCount
};

// 찍는 구간 이름이다(CookedSegment 순서).
constexpr const char* SegmentNames[SegmentCount] = {"level bulk", "read row", "heightmap",
                                                    "weightmaps", "total"};

// path의 파일 전체를 읽는다. 크기가 bytes와 같아야 한다.
bool ReadPlane(StringView path, usize bytes, Array<uint8>& out) noexcept {
    bool existed = false;
    auto read = ReadWholeFile(platform::PhysicalFileSystem(), path, bytes, out, existed);
    if (!read) {
        return FailCooked("input file", read.Error());
    }

    if (!existed || out.Size() != bytes) {
        return FailCooked("input file size",
                          existed ? ErrorCode::InvalidArgument : ErrorCode::NotFound);
    }

    return true;
}

bool ReadTerrain(const CookedBenchOptions& options, CookedTerrain& terrain) noexcept {
    Array<uint8> bytes(TerrainAllocator());
    if (!ReadPlane(options.heightsPath, CookedVertexCount * sizeof(uint16), bytes)) {
        return false;
    }

    for (usize index = 0; index < CookedVertexCount; ++index) {
        terrain.heights[index] = static_cast<uint16>(
            bytes[index * 2] | (static_cast<uint32>(bytes[index * 2 + 1]) << 8));
    }

    for (const StringView path : options.weightPaths) {
        Array<uint8> plane(TerrainAllocator());
        if (!ReadPlane(path, CookedVertexCount, plane)) {
            return false;
        }

        if (!terrain.weights.TryPushBack(Move(plane))) {
            return FailCooked("weights", ErrorCode::OutOfMemory);
        }
    }

    return true;
}

// 높이 구간 band의 weight다. 이웃 구간과 CookedBandBlend 폭으로 섞이고 합은 약 255다.
uint8 BandWeight(double height, usize band) noexcept {
    const double lowest = TerrainHeightCodec::MidValue - CookedHillAmplitude;
    const double step = 2.0 * CookedHillAmplitude / static_cast<double>(CookedBandCount);
    const double start = lowest + step * static_cast<double>(band);
    const double rise = band == 0 ? 1.0 : (height - start) / CookedBandBlend + 0.5;
    const double fall =
        band + 1 == CookedBandCount ? 1.0 : (start + step - height) / CookedBandBlend + 0.5;
    const double weight = math::Clamp(math::Min(rise, fall), 0.0, 1.0);
    return static_cast<uint8>(weight * CookedWeightTotal + 0.5);
}

bool MakeTerrain(CookedTerrain& terrain) noexcept {
    for (usize band = 0; band < CookedBandCount; ++band) {
        Array<uint8> plane(TerrainAllocator());
        if (!plane.TryResize(CookedVertexCount) || !terrain.weights.TryPushBack(Move(plane))) {
            return FailCooked("weights", ErrorCode::OutOfMemory);
        }
    }

    for (int32 y = 0; y < CookedSide; ++y) {
        for (int32 x = 0; x < CookedSide; ++x) {
            const usize index = static_cast<usize>(y) * CookedSide + static_cast<usize>(x);
            const double height = TerrainHeightCodec::MidValue +
                                  CookedHillAmplitude *
                                      math::Sin(static_cast<double>(x) * CookedHillFrequencyX) *
                                      math::Cos(static_cast<double>(y) * CookedHillFrequencyY);
            terrain.heights[index] = static_cast<uint16>(height + 0.5);
            for (usize band = 0; band < CookedBandCount; ++band) {
                terrain.weights[band][index] = BandWeight(height, band);
            }
        }
    }

    return true;
}

bool PrepareTerrain(const CookedBenchOptions& options, CookedTerrain& terrain) noexcept {
    if (!terrain.heights.TryResize(CookedVertexCount) ||
        !terrain.normalX.TryResize(CookedVertexCount) ||
        !terrain.normalY.TryResize(CookedVertexCount)) {
        return FailCooked("terrain", ErrorCode::OutOfMemory);
    }

    if (!(options.heightsPath.IsEmpty() ? MakeTerrain(terrain) : ReadTerrain(options, terrain))) {
        return false;
    }

    for (usize layer = 0; layer < terrain.weights.Size(); ++layer) {
        if (!terrain.layers.TryPushBack(AssetId{Guid{1, layer + 1}})) {
            return FailCooked("layers", ErrorCode::OutOfMemory);
        }
    }

    TerrainNormalGrid grid;
    grid.width = CookedSide;
    grid.height = CookedSide;
    grid.heights = terrain.heights.View();
    grid.scale = Vec3d(CookedActorScale, CookedActorScale, CookedActorScale);
    auto computed = TerrainMerge::ComputeNormals(grid, 0, 0, CookedSide, CookedSide,
                                                 terrain.normalX.View(), terrain.normalY.View());
    return computed ? true : FailCooked("normals", computed.Error());
}

// 지형 평면에서 (cx, cy) component의 정점을 옮긴다. 0이 아닌 값이 있었는지를 anySet에 준다.
template <typename T>
bool CopyComponent(Span<const T> source, int32 cx, int32 cy, Array<T>& out, bool& anySet) noexcept {
    if (!out.TryResize(CookedComponentVertexCount)) {
        return FailCooked("component", ErrorCode::OutOfMemory);
    }

    anySet = false;
    for (int32 y = 0; y < CookedComponentSide; ++y) {
        const usize row = static_cast<usize>(cy * CookedComponentQuads + y) * CookedSide +
                          static_cast<usize>(cx * CookedComponentQuads);
        for (int32 x = 0; x < CookedComponentSide; ++x) {
            const T value = source[row + static_cast<usize>(x)];
            out[static_cast<usize>(y) * CookedComponentSide + static_cast<usize>(x)] = value;
            anySet |= value != T{};
        }
    }

    return true;
}

// (cx, cy) component의 병합 값과 자기 weightmap 배치를 만든다. 칠한 layer만 channel을 갖는다.
bool GatherComponent(const CookedTerrain& terrain, int32 cx, int32 cy, TerrainMergedData& merged,
                     Array<TerrainWeightmapAllocation>& allocations) noexcept {
    bool any = false;
    if (!CopyComponent<uint16>(terrain.heights.View(), cx, cy, merged.heights, any) ||
        !CopyComponent<uint8>(terrain.normalX.View(), cx, cy, merged.normalX, any) ||
        !CopyComponent<uint8>(terrain.normalY.View(), cx, cy, merged.normalY, any)) {
        return false;
    }

    for (usize layer = 0; layer < terrain.weights.Size(); ++layer) {
        TerrainMergedWeights weights;
        weights.layerInfo = terrain.layers[layer];
        if (!CopyComponent<uint8>(terrain.weights[layer].View(), cx, cy, weights.weights, any)) {
            return false;
        }

        if (!any) {
            continue;
        }

        TerrainWeightmapAllocation allocation(TerrainAllocator());
        allocation.textureIndex = static_cast<int32>(allocations.Size() / WeightmapChannels);
        allocation.channel = static_cast<int32>(allocations.Size() % WeightmapChannels);
        if (!allocation.layerInfo.TryAssign(terrain.layers[layer], StringView()) ||
            !allocations.TryPushBack(Move(allocation)) ||
            !merged.weights.TryPushBack(Move(weights))) {
            return FailCooked("weights", ErrorCode::OutOfMemory);
        }
    }

    return true;
}

bool CookRow(const TerrainComponentTexels& texels, const CompressionSettings& level,
             const CookedTerrain& terrain, int32 cx, int32 cy, CookedRow& row,
             CookedSizes& sizes) noexcept {
    TerrainMergedData merged;
    Array<TerrainWeightmapAllocation> allocations(TerrainAllocator());
    if (!GatherComponent(terrain, cx, cy, merged, allocations)) {
        return false;
    }

    auto cooked = TerrainComponentCook::Build(texels, merged, allocations.View());
    if (!cooked) {
        return FailCooked("component", cooked.Error());
    }

    Array<uint8> bytes(TerrainAllocator());
    if (auto written = cooked.Value().TryWrite(bytes); !written) {
        return FailCooked("row", written.Error());
    }

    if (auto packed = TryCompressAppend(level, bytes.View(), row.bulk); !packed) {
        return FailCooked("level bulk", packed.Error());
    }

    row.rowBytes = bytes.Size();
    sizes.heightChain += texels.MipChainByteSize();
    sizes.heightPacked += cooked.Value().heightmap.Size();
    for (const Array<uint8>& weightmap : cooked.Value().weightmaps) {
        sizes.weightChain += texels.MipChainByteSize();
        sizes.weightPacked += weightmap.Size();
    }

    sizes.rows += bytes.Size();
    // 압축해도 줄지 않는 행은 레벨이 원본으로 둔다.
    sizes.bulk += math::Min(row.bulk.Size(), bytes.Size());
    sizes.textures += cooked.Value().weightmaps.Size();
    sizes.channels += allocations.Size();
    return true;
}

// 행 하나를 올릴 때 하는 일을 하고 구간마다 걸린 ns를 준다. chain은 다시 쓰는 버퍼다.
bool LoadRow(const CookedRow& row, Array<uint8>& bytes, Array<uint8>& chain,
             uint64 (&spent)[SegmentCount]) noexcept {
    const uint64 start = platform::MonotonicNanoseconds();
    bytes.Clear();
    if (auto unpacked =
            TryDecompressAppend(CompressionFormat::Zstd, row.bulk.View(), row.rowBytes, bytes);
        !unpacked) {
        return FailCooked("level bulk read", unpacked.Error());
    }

    const uint64 bulkEnd = platform::MonotonicNanoseconds();
    auto cooked = TerrainCookedComponentData::TryRead(bytes.View());
    if (!cooked) {
        return FailCooked("row read", cooked.Error());
    }

    const uint64 readEnd = platform::MonotonicNanoseconds();
    if (auto height = TerrainTextureCodec::TryUnpack(cooked.Value().heightmap.View(), chain);
        !height) {
        return FailCooked("heightmap read", height.Error());
    }

    const uint64 heightEnd = platform::MonotonicNanoseconds();
    for (const Array<uint8>& weightmap : cooked.Value().weightmaps) {
        if (auto weight = TerrainTextureCodec::TryUnpack(weightmap.View(), chain); !weight) {
            return FailCooked("weightmap read", weight.Error());
        }
    }

    const uint64 weightEnd = platform::MonotonicNanoseconds();
    spent[SegmentBulk] = bulkEnd - start;
    spent[SegmentRead] = readEnd - bulkEnd;
    spent[SegmentHeight] = heightEnd - readEnd;
    spent[SegmentWeight] = weightEnd - heightEnd;
    spent[SegmentTotal] = weightEnd - start;
    return true;
}

double CookedMilliseconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) / CookedNanosecondsPerMillisecond;
}

double Ratio(usize part, usize whole) noexcept {
    return whole == 0 ? 0.0
                      : CookedPercent * static_cast<double>(part) / static_cast<double>(whole);
}

void PrintSizes(const CookedSizes& sizes) noexcept {
    printf("  heightmaps: %zu bytes, packed %zu (%.1f%%)\n", sizes.heightChain, sizes.heightPacked,
           Ratio(sizes.heightPacked, sizes.heightChain));
    printf("  weightmaps: %zu bytes, packed %zu (%.1f%%)\n", sizes.weightChain, sizes.weightPacked,
           Ratio(sizes.weightPacked, sizes.weightChain));
    printf("  rows: %zu bytes, level bulk %zu (%.1f%%)\n", sizes.rows, sizes.bulk,
           Ratio(sizes.bulk, sizes.rows));
    const usize slots = sizes.textures * WeightmapChannels;
    printf("  weightmap textures: %zu, unused channels %zu of %zu (%.1f%%)\n", sizes.textures,
           slots - sizes.channels, slots, Ratio(slots - sizes.channels, slots));
}

// component마다 라운드 가운데 중앙값을 고른 다음, 그 값들의 중앙값과 가장 큰 값을 찍는다.
bool PrintTimes(Array<uint64>& samples, usize rows, usize rounds) noexcept {
    for (usize segment = 0; segment < SegmentCount; ++segment) {
        Array<uint64> medians(TerrainAllocator());
        for (usize row = 0; row < rows; ++row) {
            Array<uint64> times(TerrainAllocator());
            for (usize round = 0; round < rounds; ++round) {
                if (!times.TryPushBack(samples[(round * rows + row) * SegmentCount + segment])) {
                    return FailCooked("samples", ErrorCode::OutOfMemory);
                }
            }

            times.Sort();
            if (!medians.TryPushBack(times[rounds / 2])) {
                return FailCooked("samples", ErrorCode::OutOfMemory);
            }
        }

        medians.Sort();
        printf("  load %s: median=%.4f ms, slowest component=%.4f ms\n", SegmentNames[segment],
               CookedMilliseconds(medians[rows / 2]), CookedMilliseconds(medians[rows - 1]));
    }

    return true;
}

} // namespace

int32 CookedBenchSide() noexcept {
    return CookedSide;
}

bool RunCookedBench(const CookedBenchOptions& options) noexcept {
    CookedTerrain terrain;
    if (!PrepareTerrain(options, terrain)) {
        return false;
    }

    auto texels = TerrainComponentTexels::Create(CookedSubsectionQuads, CookedSubsections);
    auto level = CompressionSettings::TryDefault(CompressionFormat::Zstd);
    if (!texels || !level) {
        return FailCooked("setup", texels ? level.Error() : texels.Error());
    }

    CookedSizes sizes;
    Array<CookedRow> rows(TerrainAllocator());
    const uint64 cookStart = platform::MonotonicNanoseconds();
    for (int32 cy = 0; cy < CookedComponentsPerSide; ++cy) {
        for (int32 cx = 0; cx < CookedComponentsPerSide; ++cx) {
            CookedRow row;
            if (!CookRow(texels.Value(), level.Value(), terrain, cx, cy, row, sizes)) {
                return false;
            }

            if (!rows.TryPushBack(Move(row))) {
                return FailCooked("rows", ErrorCode::OutOfMemory);
            }
        }
    }

    const uint64 cookTime = platform::MonotonicNanoseconds() - cookStart;
    Array<uint64> samples(TerrainAllocator());
    Array<uint8> bytes(TerrainAllocator());
    Array<uint8> chain(TerrainAllocator());
    for (uint32 round = 0; round < options.rounds; ++round) {
        for (const CookedRow& row : rows) {
            uint64 spent[SegmentCount] = {};
            if (!LoadRow(row, bytes, chain, spent)) {
                return false;
            }

            for (const uint64 time : spent) {
                if (!samples.TryPushBack(time)) {
                    return FailCooked("samples", ErrorCode::OutOfMemory);
                }
            }
        }
    }

    printf("cooked: %dx%d components, subsection %d quads x %d, %u rounds, cook %.3f ms\n",
           CookedComponentsPerSide, CookedComponentsPerSide, CookedSubsectionQuads,
           CookedSubsections, options.rounds, CookedMilliseconds(cookTime));
    PrintSizes(sizes);
    return PrintTimes(samples, rows.Size(), options.rounds);
}

} // namespace rocks::terrain_bench
