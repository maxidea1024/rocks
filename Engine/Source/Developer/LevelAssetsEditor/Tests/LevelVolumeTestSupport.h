#pragma once

#include "LevelLightingTestSupport.h"

#include <StaticLighting/LightingPart.h>
#include <StaticLighting/Volume/PackedVolumeLayers.h>
#include <StaticLighting/Volume/VolumeBrickAtlas.h>

// 벽돌이 있는 볼륨 라이트맵을 스트리밍 레벨에 넣고, 쿠킹한 주 몫과 셀 몫을 다시 합쳐 나누기 전과
// 견주는 시험 도구다(LevelVolumeCookTests — Docs/Design/Ignis 14.17.7절). texel byte는 벽돌과 층과
// 자리로 정한 식이라, 견줄 때 원본 atlas를 읽지 않는다.
namespace rocks::level_volume_test {

using namespace level_lighting_test;

// 색인의 칸 수와 칸 하나의 크기(cm)다. 시험 격자의 셀(1000 cm) 한 변에 칸이 둘이다.
inline constexpr IntVec3 VolumeCells(32, 16, 16);
inline constexpr double VolumeCellSize = 500.0;
inline constexpr int32 VolumeBrickSize = 4;
inline constexpr int32 PaddedBrickSize = VolumeBrickSize + 1;
inline constexpr int32 TopBrickCells = VolumeBrickSize * VolumeBrickSize;
inline constexpr usize BrickTexels = 125;
inline constexpr usize ColorBytes = 4;
inline constexpr usize ShadowingLayer = PackedVolumeLayerCount - 1;
inline constexpr usize SkyLayer = PackedVolumeLayerCount - 2;

struct VolumeBrick {
    IntVec3 cell;
    int32 cells = 1;
};

inline usize CellIndex(const IntVec3& at, const IntVec3& size) noexcept {
    return static_cast<usize>((at.z * size.y + at.y) * size.x + at.x);
}

inline bool InBlock(const IntVec3& cell, const IntVec3& low, int32 size) noexcept {
    return cell.x >= low.x && cell.y >= low.y && cell.z >= low.z && cell.x < low.x + size &&
           cell.y < low.y + size && cell.z < low.z + size;
}

// 구운 볼륨 항목 하나다. instance가 비면 색인을 가진 바탕이고, 아니면 고운 벽돌만 있다.
struct VolumeSource {
    explicit VolumeSource(Allocator& allocator) noexcept : bricks(allocator) {
    }

    template <class Predicate>
    void Add(int32 cells, const Predicate& isWanted) noexcept {
        for (int32 z = 0; z < VolumeCells.z; z += cells) {
            for (int32 y = 0; y < VolumeCells.y; y += cells) {
                for (int32 x = 0; x < VolumeCells.x; x += cells) {
                    if (isWanted(IntVec3(x, y, z))) {
                        CHECK(bricks.TryPushBack(VolumeBrick{IntVec3(x, y, z), cells}));
                    }
                }
            }
        }
    }

    // 벽돌 brick의 texel이 층 layer에 가진 byte다. 색 층은 형식과 상관없이 r, g, b, a 순이다.
    uint8 ByteAt(usize brick, usize layer, usize texel, usize channel) const noexcept {
        return static_cast<uint8>(seed * 131 + brick * 29 + layer * 53 + texel * 7 + channel * 17 +
                                  brick * texel);
    }

    static usize TexelBytes(usize layer) noexcept {
        return layer == ShadowingLayer ? 1 : ColorBytes;
    }

    bool IsBgra(usize layer) const noexcept {
        return layer != 0 && layer != ShadowingLayer && color == graphics::PixelFormat::BGRA8Unorm;
    }

    Guid instance{};
    uint32 seed = 1;
    bool hasSky = true;
    // 거짓이면 바탕이어도 색인 대신 고운 벽돌의 자리만 둔다.
    bool hasIndex = true;
    graphics::PixelFormat color = graphics::PixelFormat::BGRA8Unorm;
    // 바탕과 다르면 합칠 수 없는 격자다.
    double cellSize = VolumeCellSize;
    Array<VolumeBrick> bricks;
};

// source의 층 하나의 byte다.
inline Array<uint8> LayerBytesOf(const VolumeSource& source, const IntVec3& atlas,
                                 usize layer) noexcept {
    const IntVec3 texels = atlas * PaddedBrickSize;
    const usize texelBytes = VolumeSource::TexelBytes(layer);
    Array<uint8> bytes(source.bricks.GetAllocator());
    CHECK(bytes.TryResize(CellIndex(IntVec3(0, 0, texels.z), texels) * texelBytes));
    for (usize brick = 0; brick < source.bricks.Size(); ++brick) {
        const IntVec3 low =
            VolumeBrickAtlasSlot(atlas, static_cast<uint32>(brick)) * PaddedBrickSize;
        for (usize texel = 0; texel < BrickTexels; ++texel) {
            const auto at = static_cast<int32>(texel);
            const IntVec3 offset(at % PaddedBrickSize, at / PaddedBrickSize % PaddedBrickSize,
                                 at / (PaddedBrickSize * PaddedBrickSize));
            uint8* const out = bytes.Data() + CellIndex(low + offset, texels) * texelBytes;
            for (usize channel = 0; channel < texelBytes; ++channel) {
                const usize stored = source.IsBgra(layer) && channel < 3 ? 2 - channel : channel;
                out[stored] = source.ByteAt(brick, layer, texel, channel);
            }
        }
    }

    return bytes;
}

// 벽돌 하나뿐인 셀의 이은 byte다. 층의 형식은 source와 같다.
inline Array<uint8> PackedBrickBytes(const VolumeSource& source, usize brick) noexcept {
    Array<uint8> bytes(source.bricks.GetAllocator());
    for (usize layer = 0; layer < PackedVolumeLayerCount; ++layer) {
        const usize texelBytes = VolumeSource::TexelBytes(layer);
        for (usize texel = 0; texel < BrickTexels && (layer != SkyLayer || source.hasSky);
             ++texel) {
            for (usize place = 0; place < texelBytes; ++place) {
                const usize channel = source.IsBgra(layer) && place < 3 ? 2 - place : place;
                CHECK(bytes.TryPushBack(source.ByteAt(brick, layer, texel, channel)));
            }
        }
    }

    return bytes;
}

// source의 자료를 level의 조명 자료 패키지에 두고 entry를 채운다.
inline bool MakeEntry(LitLevel& level, const VolumeSource& source,
                      VolumeLightmapEntry& entry) noexcept {
    const IntVec3 atlas = VolumeBrickAtlasSize(static_cast<uint32>(source.bricks.Size()));
    const Vec3d low(0.0, 0.0, 0.0);
    VolumeLightmapData& data = entry.data;
    entry.levelInstance = source.instance;
    data.bounds = Box<double>(low, low + Vec3d(VolumeCells.x * source.cellSize,
                                               VolumeCells.y * source.cellSize,
                                               VolumeCells.z * source.cellSize));
    data.indirectionDimensions = VolumeCells;
    data.brickSize = VolumeBrickSize;
    data.brickDataDimensions = atlas * PaddedBrickSize;
    for (usize layer = 0; layer < PackedVolumeLayerCount; ++layer) {
        if (layer == SkyLayer && !source.hasSky) {
            continue;
        }

        auto staged = level.Stage(LayerBytesOf(source, atlas, layer).View());
        if (!staged) {
            return false;
        }

        VolumeLightmapLayer& target = PackedVolumeLayer(data, layer);
        target.data = staged.Value();
        target.pixelFormat =
            static_cast<uint8>(layer == 0                ? graphics::PixelFormat::RG11B10Ufloat
                               : layer == ShadowingLayer ? graphics::PixelFormat::R8Unorm
                                                         : source.color);
    }

    if (source.instance != Guid{} || !source.hasIndex) {
        for (const VolumeBrick& brick : source.bricks) {
            if (!data.subLevelBrickPositions.TryPushBack(brick.cell)) {
                return false;
            }
        }

        return true;
    }

    Array<uint8> indirection(source.bricks.GetAllocator());
    if (!indirection.TryResize(CellIndex(IntVec3(0, 0, VolumeCells.z), VolumeCells) * ColorBytes)) {
        return false;
    }

    for (usize number = 0; number < source.bricks.Size(); ++number) {
        const VolumeBrick& brick = source.bricks[number];
        const IntVec3 slot = VolumeBrickAtlasSlot(atlas, static_cast<uint32>(number));
        for (int32 z = 0; z < brick.cells; ++z) {
            for (int32 y = 0; y < brick.cells; ++y) {
                for (int32 x = 0; x < brick.cells; ++x) {
                    uint8* const texel =
                        indirection.Data() +
                        CellIndex(brick.cell + IntVec3(x, y, z), VolumeCells) * ColorBytes;
                    texel[0] = static_cast<uint8>(slot.x);
                    texel[1] = static_cast<uint8>(slot.y);
                    texel[2] = static_cast<uint8>(slot.z);
                    texel[3] = static_cast<uint8>(brick.cells);
                }
            }
        }
    }

    auto staged = level.Stage(indirection.View());
    if (!staged) {
        return false;
    }

    data.indirection.pixelFormat = static_cast<uint8>(graphics::PixelFormat::RGBA8Uint);
    data.indirection.data = staged.Value();
    return true;
}

// level의 조명 자료의 볼륨을 sources(instance의 GuidLess 순)로 바꾸고 저장한다.
inline bool SetVolumes(LitLevel& level, Span<const VolumeSource* const> sources) noexcept {
    Array<VolumeLightmapEntry> entries(level.scene.env.allocator);
    for (const VolumeSource* source : sources) {
        VolumeLightmapEntry entry(level.scene.env.allocator);
        if (!MakeEntry(level, *source, entry) || !entries.TryPushBack(Move(entry))) {
            return false;
        }
    }

    return level.EditLighting([&](LevelLightingData& data, ObjectHandle) noexcept {
        data.volumes = Move(entries);
        return data.Validate().IsOk();
    }) && level.Save(LightingId);
}

// 쿠킹한 볼륨 항목 하나와 그 층의 byte다.
struct CookedVolume {
    explicit CookedVolume(Allocator& allocator) noexcept
        : entry(allocator), bytes(allocator), indirection(allocator) {
    }

    // 벽돌 자리 slot이 source의 벽돌 brick과 texel마다 같은지다.
    bool HasBrick(const IntVec3& slot, const VolumeSource& source, usize brick) const noexcept {
        const VolumeLightmapData& data = entry.data;
        const IntVec3& texels = data.brickDataDimensions;
        const IntVec3 low = slot * PaddedBrickSize;
        if (low.x >= texels.x || low.y >= texels.y || low.z >= texels.z) {
            return false;
        }

        bool isSame = true;
        for (usize layer = 0; layer < PackedVolumeLayerCount && isSame; ++layer) {
            const VolumeLightmapLayer& own = PackedVolumeLayer(data, layer);
            const bool isMissing = layer == SkyLayer && !source.hasSky;
            if (own.IsEmpty()) {
                isSame = isMissing;
                continue;
            }

            const usize texelBytes = VolumeSource::TexelBytes(layer);
            const bool isBgra = own.Format() == graphics::PixelFormat::BGRA8Unorm;
            // 하늘 층이 없는 항목은 가림 없는 위쪽이다.
            const uint8 open[ColorBytes] = {128, 128, 255, 255};
            for (usize texel = 0; texel < BrickTexels; ++texel) {
                const auto at = static_cast<int32>(texel);
                const IntVec3 offset(at % PaddedBrickSize, at / PaddedBrickSize % PaddedBrickSize,
                                     at / (PaddedBrickSize * PaddedBrickSize));
                const uint8* const stored =
                    bytes[layer].Data() + CellIndex(low + offset, texels) * texelBytes;
                for (usize channel = 0; channel < texelBytes; ++channel) {
                    const usize place = isBgra && channel < 3 ? 2 - channel : channel;
                    isSame = isSame && stored[place] == (isMissing ? open[channel]
                                                                   : source.ByteAt(brick, layer,
                                                                                   texel, channel));
                }
            }
        }

        return isSame;
    }

    VolumeLightmapEntry entry;
    // 층마다의 byte다. 없는 층은 비어 있다.
    Array<Array<uint8>> bytes;
    Array<uint8> indirection;
};

// 쿠킹한 레벨의 볼륨 전부다.
class CookedVolumes {
public:
    explicit CookedVolumes(Allocator& allocator) noexcept
        : main(allocator), cells(allocator), records(allocator), allocator_(allocator) {
    }

    // 주 몫과 모든 셀 몫의 볼륨을 읽는다.
    bool Read(CookedStreamingLevel& level) noexcept {
        if (level.asset == nullptr) {
            return false;
        }

        const LevelAsset& asset = *level.asset;
        LightingPart part(allocator_);
        if (!ReadPart(level, asset.lightingPart, asset.lightingCodec, asset.lightingRawBytes,
                      asset.lightingBulk.View(), part)) {
            return false;
        }

        for (VolumeLightmapEntry& entry : part.volumes) {
            CookedVolume volume(allocator_);
            volume.entry = Move(entry);
            const VolumeLightmapLayer& indirection = volume.entry.data.indirection;
            if (!indirection.IsEmpty() && !ReadBulk(level, indirection.data, volume.indirection)) {
                return false;
            }

            for (usize layer = 0; layer < PackedVolumeLayerCount; ++layer) {
                const VolumeLightmapLayer& own = PackedVolumeLayer(volume.entry.data, layer);
                Array<uint8> bytes(allocator_);
                if ((!own.IsEmpty() && !ReadBulk(level, own.data, bytes)) ||
                    !volume.bytes.TryPushBack(Move(bytes))) {
                    return false;
                }
            }

            if (!main.TryPushBack(Move(volume))) {
                return false;
            }
        }

        for (const StreamingCellRecord& cell : asset.streamingCells) {
            if (!cell.lightingVolume.IsEmpty() && !ReadCell(level, cell)) {
                return false;
            }
        }

        return true;
    }

    static bool ReadPart(CookedStreamingLevel& level, const BulkDataRef& data, WorldBodyCodec codec,
                         uint64 rawBytes, Span<const BulkDataRef> bulk,
                         LightingPart& out) noexcept {
        Array<uint8> bytes(level.env.allocator);
        return !data.IsEmpty() &&
               CookedBulkBytes(level.env, *level.registry, level.loaded, level.cook.sink.Bytes(),
                               level.cook.sidecar.Bytes(), data, codec, rawBytes, bytes,
                               level.inPackage) &&
               ReadLightingPart(bytes.View(), bulk, out).IsOk();
    }

    // 주 몫에 남은 항목이다.
    Array<CookedVolume> main;
    // 벽돌이 있는 셀의 몫과, 그 셀 기록이다. 순서가 같다.
    Array<CookedVolume> cells;
    Array<const StreamingCellRecord*> records;

private:
    static bool ReadBulk(CookedStreamingLevel& level, const BulkDataRef& data,
                         Array<uint8>& out) noexcept {
        return CookedBulkBytes(level.env, *level.registry, level.loaded, level.cook.sink.Bytes(),
                               level.cook.sidecar.Bytes(), data, WorldBodyCodec::None, 0, out,
                               level.inPackage);
    }

    bool ReadCell(CookedStreamingLevel& level, const StreamingCellRecord& cell) noexcept {
        LightingPart part(allocator_);
        Array<uint8> packed(allocator_);
        if (!ReadPart(level, cell.lightingPart, cell.lightingCodec, cell.lightingRawBytes,
                      Span<const BulkDataRef>(&cell.lightingVolume, 1), part) ||
            part.volumes.Size() != 1 || part.packedVolume != cell.lightingVolume ||
            !ReadBulk(level, cell.lightingVolume, packed)) {
            return false;
        }

        CookedVolume volume(allocator_);
        volume.entry = Move(part.volumes[0]);
        usize offset = 0;
        for (usize layer = 0; layer < PackedVolumeLayerCount; ++layer) {
            const auto size =
                static_cast<usize>(PackedVolumeLayer(volume.entry.data, layer).data.rawBytes);
            Array<uint8> bytes(allocator_);
            if (offset + size > packed.Size() ||
                !bytes.TryAppend(packed.View().Slice(offset, size)) ||
                !volume.bytes.TryPushBack(Move(bytes))) {
                return false;
            }

            offset += size;
        }

        return offset == packed.Size() && cells.TryPushBack(Move(volume)) &&
               records.TryPushBack(&cell);
    }

    Allocator& allocator_;
};

// 벽돌의 중심이 든 시험 격자의 칸 번호다.
inline int64 StreamingCellOf(int32 cell) noexcept {
    return static_cast<int64>((cell + 0.5) * VolumeCellSize / CellSize);
}

// 색인의 칸마다, 합친 결과에 있어야 하는 벽돌이다.
struct ExpectedBrick {
    const VolumeSource* source = nullptr;
    usize brick = 0;
};

// 렌더러처럼 바탕의 색인에 셀 몫을 덮은 것이 나누기 전과 같은지 본다. sources는 이기는 것이 뒤에
// 오고, isLoaded(셀 기록)가 거짓인 셀은 올리지 않은 것이라 그 자리에 부모가 보여야 한다. 셀의
// 자리도 함께 본다.
template <class Predicate>
void CheckMerged(const CookedVolumes& cooked, Span<const VolumeSource* const> sources,
                 const Predicate& isLoaded) noexcept {
    SystemAllocator allocator;
    REQUIRE((!cooked.main.IsEmpty() && !cooked.main[0].indirection.IsEmpty()));
    const usize count = CellIndex(IntVec3(0, 0, VolumeCells.z), VolumeCells);
    struct Found {
        const CookedVolume* volume = nullptr;
        IntVec3 slot;
    };
    Array<Found> found(allocator);
    Array<ExpectedBrick> coarse(allocator);
    Array<ExpectedBrick> fine(allocator);
    REQUIRE((found.TryResize(count) && coarse.TryResize(count) && fine.TryResize(count) &&
             cooked.main[0].indirection.Size() == count * ColorBytes));
    for (const VolumeSource* source : sources) {
        for (usize number = 0; number < source->bricks.Size(); ++number) {
            const VolumeBrick& brick = source->bricks[number];
            Array<ExpectedBrick>& target = brick.cells > 1 ? coarse : fine;
            for (int32 z = 0; z < brick.cells; ++z) {
                for (int32 y = 0; y < brick.cells; ++y) {
                    for (int32 x = 0; x < brick.cells; ++x) {
                        target[CellIndex(brick.cell + IntVec3(x, y, z), VolumeCells)] = {source,
                                                                                         number};
                    }
                }
            }
        }
    }

    const CookedVolume& base = cooked.main[0];
    for (usize cell = 0; cell < count; ++cell) {
        const uint8* const texel = base.indirection.Data() + cell * ColorBytes;
        found[cell] = {&base, IntVec3(texel[0], texel[1], texel[2])};
        const VolumeBrick& brick = coarse[cell].source->bricks[coarse[cell].brick];
        CHECK(texel[3] == brick.cells);
    }

    for (usize index = 0; index < cooked.cells.Size(); ++index) {
        const CookedVolume& volume = cooked.cells[index];
        const StreamingCellRecord& record = *cooked.records[index];
        const VolumeLightmapData& data = volume.entry.data;
        CHECK((record.spatial && record.hierarchyLevel == 0 && record.layers.IsEmpty()));
        CHECK((data.bounds.min == base.entry.data.bounds.min &&
               data.bounds.max == base.entry.data.bounds.max &&
               data.indirectionDimensions == VolumeCells && data.brickSize == VolumeBrickSize));
        for (usize number = 0; number < data.subLevelBrickPositions.Size(); ++number) {
            const IntVec3& cell = data.subLevelBrickPositions[number];
            const usize at = CellIndex(cell, VolumeCells);
            CHECK((number == 0 ||
                   CellIndex(data.subLevelBrickPositions[number - 1], VolumeCells) < at));
            CHECK((record.x == StreamingCellOf(cell.x) && record.y == StreamingCellOf(cell.y)));
            CHECK((record.contentMin.x <= cell.x * VolumeCellSize &&
                   record.contentMax.x >= (cell.x + 1) * VolumeCellSize));
            // 고운 벽돌은 한 셀에만 있다.
            CHECK((fine[at].source != nullptr && found[at].volume == &base));
            if (isLoaded(record)) {
                found[at] = {&volume,
                             VolumeBrickAtlasSlot(data.brickDataDimensions / PaddedBrickSize,
                                                  static_cast<uint32>(number))};
            } else {
                fine[at] = {};
            }
        }
    }

    bool isSame = true;
    for (usize cell = 0; cell < count; ++cell) {
        const ExpectedBrick& expected = fine[cell].source != nullptr ? fine[cell] : coarse[cell];
        isSame = isSame &&
                 found[cell].volume->HasBrick(found[cell].slot, *expected.source, expected.brick);
    }

    CHECK(isSame);
}

inline void CheckWhole(const CookedVolumes& cooked,
                       Span<const VolumeSource* const> sources) noexcept {
    CheckMerged(cooked, sources, [](const StreamingCellRecord&) noexcept { return true; });
}

} // namespace rocks::level_volume_test
