#pragma once

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Float3Packed.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Renderer/RenderVolumeLightmapTable.h>
#include <StaticLighting/Volume/SampleVolumeLightmap.h>
#include <TestSupport/Test.h>

// 볼륨 라이트맵 테이블 시험의 볼륨과 CPU atlas다(Docs/Design/Renderer 30.6.13절 — 시험 지원, 공개
// 헤더가 아니다). 계획을 CPU atlas에 그대로 적용해 GPU를 흉내 낸다.
namespace rocks::volume_lightmap_table_test {

using render::GrowVolumeLightmapLayout;
using render::RenderVolumeLightmapAdd;
using render::RenderVolumeLightmapDesc;
using render::RenderVolumeLightmapId;
using render::RenderVolumeLightmapState;
using render::RenderVolumeLightmapStatus;
using render::RenderVolumeLightmapTable;
using render::RenderVolumeLightmapUse;
using render::SceneChangeList;
using render::VolumeLightmapBrickUpload;
using render::VolumeLightmapLayout;
using render::VolumeLightmapTexelWords;
using render::VolumeLightmapUploadLimits;
using render::VolumeLightmapUploadPlan;

inline constexpr IntVec3 Cells(4, 4, 4);
inline constexpr uint32 CellCount = 64;
inline constexpr double CellSize = 100.0;
inline constexpr Vec3d VolumeMin(1000.0, -200.0, 50.0);
inline constexpr uint32 LayerCount = render::RenderVolumeLightmapShLayerCount;
inline constexpr float SampleTolerance = 1e-4f;
inline constexpr VolumeLightmapUploadLimits Unlimited{2048, uint64{1} << 30, 65535};

inline RenderVolumeLightmapId Id(uint32 index, uint32 generation = 1) noexcept {
    return RenderVolumeLightmapId{SlotHandle{index, generation}};
}

inline usize Count(const IntVec3& size) noexcept {
    return static_cast<usize>(size.x) * static_cast<usize>(size.y) * static_cast<usize>(size.z);
}

inline usize IndexIn(const IntVec3& position, const IntVec3& size) noexcept {
    return static_cast<usize>((position.z * size.y + position.y) * size.x + position.x);
}

// 값이 texel마다 다른 볼륨 하나다. 조각도 자기 색인을 만들어 둔다(기준 표본용 — 덮지 않는 칸은 0).
struct Volume {
    explicit Volume(Allocator& allocator) noexcept
        : indirection(allocator), positions(allocator), ambient(allocator), colors(allocator),
          shadowing(allocator) {
    }

    bool Covers(const IntVec3& cell) const noexcept {
        return indirection[IndexIn(cell, cells) * 4 + 3] != 0;
    }

    IntVec3 cells;
    // 범위의 최솟값이다.
    Vec3d min = VolumeMin;
    Array<uint8> indirection;
    Array<IntVec3> positions;
    Array<uint8> ambient;
    Array<uint8> colors;
    Array<uint8> shadowing;
    int32 brickSize = 4;
    // 스트리밍 셀의 조각으로 넘기는가다.
    bool isCell = false;
    // 미리보기 바탕으로 넘기는가다.
    bool isPreview = false;
    IntVec3 atlas;
    RenderVolumeLightmapStatus status;
};

// seed는 볼륨마다 다른 값을 만든다. bricks는 벽돌 수이고 atlas는 가로로 셋씩 놓는다.
inline bool FillBricks(Volume& volume, uint32 seed, int32 brickSize, uint32 bricks) noexcept {
    volume.brickSize = brickSize;
    const int32 padded = brickSize + 1;
    const int32 rows = static_cast<int32>((bricks + 15) / 16);
    volume.atlas = IntVec3(16, math::Min(rows, 16), (rows + 15) / 16) * padded;
    const usize texels = Count(volume.atlas);
    if (!volume.ambient.TryResize(texels * 4) || !volume.colors.TryResize(texels * 4) ||
        !volume.shadowing.TryResize(texels)) {
        return false;
    }

    for (usize texel = 0; texel < texels; ++texel) {
        const uint32 mixed = (static_cast<uint32>(texel) + seed * 7919u) * 2654435761u;
        const uint32 bits =
            Float3Packed::FromVector(Vec3(1.0f + static_cast<float>(mixed & 255u) / 64.0f,
                                          1.0f + static_cast<float>((mixed >> 8) & 255u) / 64.0f,
                                          1.0f + static_cast<float>((mixed >> 16) & 255u) / 64.0f))
                .bits;
        for (uint32 byte = 0; byte < 4; ++byte) {
            volume.ambient[texel * 4 + byte] = static_cast<uint8>(bits >> (byte * 8));
            volume.colors[texel * 4 + byte] = static_cast<uint8>(mixed >> (byte * 8));
        }

        volume.shadowing[texel] = static_cast<uint8>(mixed >> 13);
    }

    return true;
}

inline void SetEntry(Volume& volume, const IntVec3& cell, uint32 brick, uint8 cells) noexcept {
    uint8* entry = volume.indirection.Data() + IndexIn(cell, volume.cells) * 4;
    entry[0] = static_cast<uint8>(brick % 16);
    entry[1] = static_cast<uint8>(brick / 16 % 16);
    entry[2] = static_cast<uint8>(brick / 256);
    entry[3] = cells;
}

// 크기 2 벽돌 여덟으로 덮은 바탕이다.
inline bool BuildBase(Volume& volume, uint32 seed, int32 brickSize = 4) noexcept {
    volume.cells = Cells;
    if (!volume.indirection.TryResize(CellCount * 4) || !FillBricks(volume, seed, brickSize, 8)) {
        return false;
    }

    for (int32 z = 0; z < Cells.z; ++z) {
        for (int32 y = 0; y < Cells.y; ++y) {
            for (int32 x = 0; x < Cells.x; ++x) {
                const uint32 brick = static_cast<uint32>(x / 2 + y / 2 * 2 + z / 2 * 4);
                SetEntry(volume, IntVec3(x, y, z), brick, 2);
            }
        }
    }

    return true;
}

// 격자 cells를 한 변이 brickCells칸인 벽돌로 빈틈없이 덮은 미리보기 바탕이다.
inline bool BuildPreview(Volume& volume, uint32 seed, const IntVec3& cells, int32 brickCells,
                         int32 brickSize = 4) noexcept {
    const IntVec3 bricks = cells / brickCells;
    volume.cells = cells;
    volume.isPreview = true;
    if (!volume.indirection.TryResize(Count(cells) * 4) ||
        !FillBricks(volume, seed, brickSize, static_cast<uint32>(Count(bricks)))) {
        return false;
    }

    for (usize index = 0; index < Count(cells); ++index) {
        const int32 cell = static_cast<int32>(index);
        const IntVec3 position(cell % cells.x, cell / cells.x % cells.y,
                               cell / (cells.x * cells.y));
        SetEntry(volume, position, static_cast<uint32>(IndexIn(position / brickCells, bricks)),
                 static_cast<uint8>(brickCells));
    }

    return true;
}

// 칸 [firstCell, firstCell + bricks)을 크기 1 벽돌로 덮는 조각이다.
inline bool BuildPart(Volume& volume, uint32 seed, uint32 firstCell, uint32 bricks,
                      int32 brickSize = 4) noexcept {
    volume.cells = Cells;
    if (!volume.indirection.TryResize(CellCount * 4) ||
        !FillBricks(volume, seed, brickSize, bricks)) {
        return false;
    }

    for (uint32 brick = 0; brick < bricks; ++brick) {
        const int32 cell = static_cast<int32>(firstCell + brick);
        const IntVec3 position(cell % Cells.x, cell / Cells.x % Cells.y,
                               cell / (Cells.x * Cells.y));
        if (!volume.positions.TryPushBack(position)) {
            return false;
        }

        SetEntry(volume, position, brick, 1);
    }

    return true;
}

inline Box<double> BoundsOf(const IntVec3& cells, const Vec3d& min = VolumeMin) noexcept {
    return Box<double>(min,
                       min + Vec3d(cells.x * CellSize, cells.y * CellSize, cells.z * CellSize));
}

inline RenderVolumeLightmapDesc DescOf(Volume& volume) noexcept {
    RenderVolumeLightmapDesc desc;
    desc.bounds = BoundsOf(volume.cells, volume.min);
    desc.indirectionDimensions = volume.cells;
    if (volume.positions.IsEmpty()) {
        desc.indirection = volume.indirection.View();
        desc.isPreview = volume.isPreview;
    } else {
        desc.subLevelBrickPositions = volume.positions.View();
        desc.isCell = volume.isCell;
    }

    desc.brickSize = volume.brickSize;
    desc.brickDataDimensions = volume.atlas;
    desc.ambientVector = {graphics::PixelFormat::RG11B10Ufloat, volume.ambient.View()};
    for (uint32 layer = 0; layer < LayerCount; ++layer) {
        desc.shCoefficients[layer] = {layer % 2 == 0 ? graphics::PixelFormat::BGRA8Unorm
                                                     : graphics::PixelFormat::RGBA8Unorm,
                                      volume.colors.View()};
    }

    desc.skyBentNormal = {graphics::PixelFormat::BGRA8Unorm, volume.colors.View()};
    desc.directionalLightShadowing = {graphics::PixelFormat::R8Unorm, volume.shadowing.View()};
    desc.status = &volume.status;
    return desc;
}

inline VolumeLightmapSample SampleVolume(const Volume& volume, const Vec3d& position) noexcept {
    VolumeLightmapView view;
    view.bounds = BoundsOf(volume.cells, volume.min);
    view.indirectionDimensions = volume.cells;
    view.indirection = volume.indirection.View();
    view.brickSize = volume.brickSize;
    view.brickDataDimensions = volume.atlas;
    view.ambientVector = {graphics::PixelFormat::RG11B10Ufloat, volume.ambient.View()};
    for (uint32 layer = 0; layer < LayerCount; ++layer) {
        view.shCoefficients[layer] = {layer % 2 == 0 ? graphics::PixelFormat::BGRA8Unorm
                                                     : graphics::PixelFormat::RGBA8Unorm,
                                      volume.colors.View()};
    }

    view.skyBentNormal = {graphics::PixelFormat::BGRA8Unorm, volume.colors.View()};
    view.directionalLightShadowing = {graphics::PixelFormat::R8Unorm, volume.shadowing.View()};
    return SampleVolumeLightmap(view, position);
}

// GPU 텍스처를 흉내 낸 atlas다. 층마다 byte를 따로 둔다.
struct Atlas {
    explicit Atlas(Allocator& allocator) noexcept
        : ambient(allocator),
          layers{Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
                 Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
                 Array<uint8>(allocator)},
          shadowing(allocator), indirection(allocator) {
    }

    VolumeLightmapLayout layout;
    // 마지막 프레임의 격자다. 꺼져 있으면 0이다(GPU에서는 장면 행이 준다).
    IntVec3 cells;
    Box<double> bounds;
    Array<uint8> ambient;
    Array<uint8> layers[LayerCount + 1];
    Array<uint8> shadowing;
    Array<uint32> indirection;
};

inline usize AtlasTexel(const VolumeLightmapLayout& layout, uint32 slot, uint32 texel) noexcept {
    const int32 padded = static_cast<int32>(layout.PaddedBrickSize());
    const int32 local = static_cast<int32>(texel);
    return IndexIn(layout.BrickOf(slot) * padded +
                       IntVec3(local % padded, local / padded % padded, local / (padded * padded)),
                   layout.LayerSize());
}

inline bool Allocate(Atlas& atlas, const VolumeLightmapLayout& layout) noexcept {
    const usize texels = Count(layout.LayerSize());
    atlas.layout = layout;
    bool complete =
        atlas.ambient.TryResize(texels * 4).IsOk() && atlas.shadowing.TryResize(texels).IsOk();
    for (Array<uint8>& layer : atlas.layers) {
        complete = complete && layer.TryResize(texels * 4).IsOk();
    }

    return complete;
}

// plan을 atlas에 적용한다. 할당에 실패하거나 plan이 계약을 어기면 거짓이다.
inline bool ApplyPlan(Allocator& allocator, Atlas& atlas,
                      const VolumeLightmapUploadPlan& plan) noexcept {
    if (plan.layout != atlas.layout) {
        Atlas next(allocator);
        if (!Allocate(next, plan.layout)) {
            return false;
        }

        const uint32 brickTexels = plan.layout.PaddedBrickSize() * plan.layout.PaddedBrickSize() *
                                   plan.layout.PaddedBrickSize();
        CHECK(plan.previous.IsEmpty() || plan.previous == atlas.layout);
        for (uint32 slot = 0; slot < plan.copiedSlots; ++slot) {
            for (uint32 texel = 0; texel < brickTexels; ++texel) {
                const usize from = AtlasTexel(plan.previous, slot, texel);
                const usize to = AtlasTexel(plan.layout, slot, texel);
                next.shadowing[to] = atlas.shadowing[from];
                platform::MemoryCopy(&next.ambient[to * 4], &atlas.ambient[from * 4], 4);
                for (uint32 layer = 0; layer <= LayerCount; ++layer) {
                    platform::MemoryCopy(&next.layers[layer][to * 4],
                                         &atlas.layers[layer][from * 4], 4);
                }
            }
        }

        atlas = Move(next);
    }

    for (const VolumeLightmapBrickUpload& upload : plan.uploads) {
        const uint32 brickTexels = static_cast<uint32>(upload.texels.Size() / upload.brickCount /
                                                       VolumeLightmapTexelWords);
        const uint32* words = upload.texels.Data();
        for (uint32 brick = 0; brick < upload.brickCount; ++brick) {
            for (uint32 texel = 0; texel < brickTexels; ++texel) {
                const usize to = AtlasTexel(plan.layout, upload.slots[brick], texel);
                platform::MemoryCopy(&atlas.ambient[to * 4], words, 4);
                for (uint32 layer = 0; layer <= LayerCount; ++layer) {
                    platform::MemoryCopy(&atlas.layers[layer][to * 4], words + 1 + layer, 4);
                }

                atlas.shadowing[to] = static_cast<uint8>(words[1 + LayerCount] >> 24);
                words += VolumeLightmapTexelWords;
            }
        }
    }

    if (!plan.indirection.IsEmpty()) {
        // 색인은 배치가 잡아 둔 구역에 든다.
        CHECK(plan.layout.FitsIndirection(plan.indirection.Size()));
        atlas.indirection.Clear();
        return plan.cellEdits.IsEmpty() && atlas.indirection.TryAppend(plan.indirection).IsOk();
    }

    // GPU는 쌍을 아무 순서로나 쓰므로 같은 칸이 두 번 들면 안 된다. 색인이 없는 새 텍스처에는 칸만
    // 쓸 수 없다.
    for (usize index = 0; index < plan.cellEdits.Size(); ++index) {
        const render::VolumeLightmapCellEdit& edit = plan.cellEdits[index];
        if (edit.cell >= atlas.indirection.Size() ||
            (index != 0 && edit.cell <= plan.cellEdits[index - 1].cell)) {
            return false;
        }

        atlas.indirection[edit.cell] = edit.entry;
    }

    return true;
}

inline VolumeLightmapSample SampleAtlas(const Atlas& atlas, const Vec3d& position) noexcept {
    VolumeLightmapView view;
    view.indirectionDimensions = atlas.cells;
    view.bounds = atlas.bounds;
    view.indirection = Span<const uint8>(reinterpret_cast<const uint8*>(atlas.indirection.Data()),
                                         atlas.indirection.Size() * sizeof(uint32));
    view.brickSize = static_cast<int32>(atlas.layout.brickSize);
    view.brickDataDimensions = atlas.layout.LayerSize();
    view.ambientVector = {graphics::PixelFormat::RG11B10Ufloat, atlas.ambient.View()};
    for (uint32 layer = 0; layer < LayerCount; ++layer) {
        view.shCoefficients[layer] = {graphics::PixelFormat::RGBA8Unorm,
                                      atlas.layers[layer].View()};
    }

    view.skyBentNormal = {graphics::PixelFormat::RGBA8Unorm, atlas.layers[LayerCount].View()};
    view.directionalLightShadowing = {graphics::PixelFormat::R8Unorm, atlas.shadowing.View()};
    return SampleVolumeLightmap(view, position);
}

inline bool SameSample(const VolumeLightmapSample& left,
                       const VolumeLightmapSample& right) noexcept {
    bool same = (left.skyBentNormal - right.skyBentNormal).MaxAbsComponent() <= SampleTolerance &&
                math::Abs(left.directionalLightShadowing - right.directionalLightShadowing) <=
                    SampleTolerance;
    for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
        same =
            same && (left.shCoefficients[index] - right.shCoefficients[index]).MaxAbsComponent() <=
                        SampleTolerance;
    }

    return same;
}

// 칸마다 두 점을 표본해, order에서 그 칸을 덮는 마지막 볼륨의 값과 같은지 본다. 꺼져 있으면
// 거짓이다.
inline bool MatchesLastVolume(const Atlas& atlas, Span<Volume* const> order) noexcept {
    const IntVec3 cells = atlas.cells;
    bool same = Count(cells) != 0;
    for (int32 z = 0; z < cells.z; ++z) {
        for (int32 y = 0; y < cells.y; ++y) {
            for (int32 x = 0; x < cells.x; ++x) {
                const Volume* expected = nullptr;
                for (const Volume* volume : order) {
                    expected = volume->Covers(IntVec3(x, y, z)) ? volume : expected;
                }

                for (const double inside : {0.125, 0.75}) {
                    const Vec3d position =
                        atlas.bounds.min +
                        Vec3d(x + inside, y + 1.0 - inside, z + inside) * CellSize;
                    same =
                        same && expected != nullptr &&
                        SameSample(SampleAtlas(atlas, position), SampleVolume(*expected, position));
                }
            }
        }
    }

    return same;
}

struct Fixture {
    explicit Fixture(Allocator& allocatorValue) noexcept
        : allocator(allocatorValue), table(allocatorValue), atlas(allocatorValue) {
    }

    void Apply(const SceneChangeList& changes) noexcept {
        REQUIRE(table.Reserve(changes));
        table.Apply(changes);
    }

    void Add(RenderVolumeLightmapId id, Volume& volume) noexcept {
        const RenderVolumeLightmapAdd add{id, DescOf(volume)};
        SceneChangeList changes;
        changes.volumeLightmapAdds = Span<const RenderVolumeLightmapAdd>(&add, 1);
        Apply(changes);
    }

    void Use(RenderVolumeLightmapId id, bool used) noexcept {
        const RenderVolumeLightmapUse use{id, used};
        SceneChangeList changes;
        changes.volumeLightmapUses = Span<const RenderVolumeLightmapUse>(&use, 1);
        Apply(changes);
    }

    void Remove(RenderVolumeLightmapId id) noexcept {
        SceneChangeList changes;
        changes.volumeLightmapRemoves = Span<const RenderVolumeLightmapId>(&id, 1);
        Apply(changes);
    }

    // 한 프레임을 올린다. 올린 벽돌 수다.
    uint32 Frame(const VolumeLightmapUploadLimits& limits = Unlimited) noexcept {
        VolumeLightmapUploadPlan plan(allocator);
        CHECK(table.Plan(limits, plan).IsOk());
        CHECK(ApplyPlan(allocator, atlas, plan));
        atlas.cells = table.IsEnabled() ? table.Grid().dimensions : IntVec3();
        atlas.bounds = table.Grid().bounds;
        uint32 bricks = 0;
        for (const VolumeLightmapBrickUpload& upload : plan.uploads) {
            bricks += upload.brickCount;
        }

        writtenCells = static_cast<uint32>(plan.cellEdits.Size());
        isWholeWritten = !plan.indirection.IsEmpty();
        table.Commit(plan);
        return bricks;
    }

    // 그래프가 실패한 프레임이다. 계획만 세우고 버린다.
    void LoseFrame(const VolumeLightmapUploadLimits& limits = Unlimited) noexcept {
        VolumeLightmapUploadPlan plan(allocator);
        CHECK(table.Plan(limits, plan).IsOk());
    }

    // GPU의 색인이 테이블이 합친 색인과 같은가다.
    bool MatchesIndirection() const noexcept {
        const Span<const uint32> merged = table.Indirection();
        return atlas.indirection.Size() == merged.Size() &&
               platform::MemoryCompare(atlas.indirection.Data(), merged.Data(),
                                       merged.Size() * sizeof(uint32)) == 0;
    }

    // 올리고 켠다.
    void AddUsed(RenderVolumeLightmapId id, Volume& volume) noexcept {
        Add(id, volume);
        (void)Frame();
        CHECK(volume.status.State() == RenderVolumeLightmapState::Ready);
        Use(id, true);
        (void)Frame();
    }

    Allocator& allocator;
    RenderVolumeLightmapTable table;
    Atlas atlas;
    // 마지막 Frame이 고친 칸의 수와, 색인 전체를 썼는가다.
    uint32 writtenCells = 0;
    bool isWholeWritten = false;
};

} // namespace rocks::volume_lightmap_table_test
