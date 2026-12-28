#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Float3Packed.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/RenderVolumeLightmapTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLaneScenes.h>
#include <Renderer/VolumeLightmapSamples.h>
#include <StaticLighting/Volume/SampleVolumeLightmap.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

#include "../../RenderBase/Tests/RecordingDevice.h"

// 볼륨 라이트맵 테이블 시험이다(Docs/Design/Renderer 30.6.13절 RS7e4 — 테이블). 계획을 CPU atlas에
// 그대로 적용해 GPU를 흉내 내고, 합친 색인으로 표본한 값을 볼륨마다 따로 표본한 값과 견준다.
using namespace rocks;

namespace volume_lightmap_table_tests_file {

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

namespace {

constexpr IntVec3 Cells(4, 4, 4);
constexpr uint32 CellCount = 64;
constexpr double CellSize = 100.0;
constexpr Vec3d VolumeMin(1000.0, -200.0, 50.0);
constexpr uint32 LayerCount = render::RenderVolumeLightmapShLayerCount;
constexpr float SampleTolerance = 1e-4f;
constexpr VolumeLightmapUploadLimits Unlimited{2048, uint64{1} << 30, 65535};

RenderVolumeLightmapId Id(uint32 index, uint32 generation = 1) noexcept {
    return RenderVolumeLightmapId{SlotHandle{index, generation}};
}

usize Count(const IntVec3& size) noexcept {
    return static_cast<usize>(size.x) * static_cast<usize>(size.y) * static_cast<usize>(size.z);
}

usize IndexIn(const IntVec3& position, const IntVec3& size) noexcept {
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
    Array<uint8> indirection;
    Array<IntVec3> positions;
    Array<uint8> ambient;
    Array<uint8> colors;
    Array<uint8> shadowing;
    int32 brickSize = 4;
    IntVec3 atlas;
    RenderVolumeLightmapStatus status;
};

// seed는 볼륨마다 다른 값을 만든다. bricks는 벽돌 수이고 atlas는 가로로 셋씩 놓는다.
bool FillBricks(Volume& volume, uint32 seed, int32 brickSize, uint32 bricks) noexcept {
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

void SetEntry(Volume& volume, const IntVec3& cell, uint32 brick, uint8 cells) noexcept {
    uint8* entry = volume.indirection.Data() + IndexIn(cell, volume.cells) * 4;
    entry[0] = static_cast<uint8>(brick % 16);
    entry[1] = static_cast<uint8>(brick / 16 % 16);
    entry[2] = static_cast<uint8>(brick / 256);
    entry[3] = cells;
}

// 크기 2 벽돌 여덟으로 덮은 바탕이다.
bool BuildBase(Volume& volume, uint32 seed, int32 brickSize = 4) noexcept {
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

// 칸 [firstCell, firstCell + bricks)을 크기 1 벽돌로 덮는 조각이다.
bool BuildPart(Volume& volume, uint32 seed, uint32 firstCell, uint32 bricks,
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

Box<double> BoundsOf(const IntVec3& cells) noexcept {
    return Box<double>(
        VolumeMin, VolumeMin + Vec3d(cells.x * CellSize, cells.y * CellSize, cells.z * CellSize));
}

RenderVolumeLightmapDesc DescOf(Volume& volume) noexcept {
    RenderVolumeLightmapDesc desc;
    desc.bounds = BoundsOf(volume.cells);
    desc.indirectionDimensions = volume.cells;
    if (volume.positions.IsEmpty()) {
        desc.indirection = volume.indirection.View();
    } else {
        desc.subLevelBrickPositions = volume.positions.View();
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

VolumeLightmapSample SampleVolume(const Volume& volume, const Vec3d& position) noexcept {
    VolumeLightmapView view;
    view.bounds = BoundsOf(volume.cells);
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
    Array<uint8> ambient;
    Array<uint8> layers[LayerCount + 1];
    Array<uint8> shadowing;
    Array<uint32> indirection;
};

usize AtlasTexel(const VolumeLightmapLayout& layout, uint32 slot, uint32 texel) noexcept {
    const int32 padded = static_cast<int32>(layout.PaddedBrickSize());
    const int32 local = static_cast<int32>(texel);
    return IndexIn(layout.BrickOf(slot) * padded +
                       IntVec3(local % padded, local / padded % padded, local / (padded * padded)),
                   layout.LayerSize());
}

bool Allocate(Atlas& atlas, const VolumeLightmapLayout& layout) noexcept {
    const usize texels = Count(layout.LayerSize());
    atlas.layout = layout;
    bool complete =
        atlas.ambient.TryResize(texels * 4).IsOk() && atlas.shadowing.TryResize(texels).IsOk();
    for (Array<uint8>& layer : atlas.layers) {
        complete = complete && layer.TryResize(texels * 4).IsOk();
    }

    return complete;
}

bool ApplyPlan(Allocator& allocator, Atlas& atlas, const VolumeLightmapUploadPlan& plan) noexcept {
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
        atlas.indirection.Clear();
        return atlas.indirection.TryAppend(plan.indirection).IsOk();
    }

    return true;
}

VolumeLightmapSample SampleAtlas(const Atlas& atlas, const Vec3d& position) noexcept {
    VolumeLightmapView view;
    view.indirectionDimensions = atlas.layout.indirectionDimensions;
    view.bounds = BoundsOf(view.indirectionDimensions);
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

bool SameSample(const VolumeLightmapSample& left, const VolumeLightmapSample& right) noexcept {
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

// 칸마다 두 점을 표본해, order에서 그 칸을 덮는 마지막 볼륨의 값과 같은지 본다.
bool MatchesLastVolume(const Atlas& atlas, Span<Volume* const> order) noexcept {
    const IntVec3 cells = atlas.layout.indirectionDimensions;
    bool same = true;
    for (int32 z = 0; z < cells.z; ++z) {
        for (int32 y = 0; y < cells.y; ++y) {
            for (int32 x = 0; x < cells.x; ++x) {
                const Volume* expected = nullptr;
                for (const Volume* volume : order) {
                    expected = volume->Covers(IntVec3(x, y, z)) ? volume : expected;
                }

                for (const double inside : {0.125, 0.75}) {
                    const Vec3d position =
                        VolumeMin + Vec3d(x + inside, y + 1.0 - inside, z + inside) * CellSize;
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
        uint32 bricks = 0;
        for (const VolumeLightmapBrickUpload& upload : plan.uploads) {
            bricks += upload.brickCount;
        }

        table.Commit(plan);
        return bricks;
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
};

} // namespace

TEST(Renderer_VolumeLightmapLayoutGrowsWithinTheDeviceLimit) {
    const auto grow = [](const VolumeLightmapLayout& current, uint32 brickSize, uint32 bricks,
                         uint32 limit) noexcept {
        return GrowVolumeLightmapLayout(current, brickSize, Cells, bricks, limit);
    };
    const auto first = grow({}, 4, 10, 2048);
    REQUIRE(first.IsOk());
    CHECK(first.Value().bricks == IntVec3(32, 32, 1));
    CHECK(first.Value().LayerSize() == IntVec3(160, 160, 5));
    CHECK(first.Value().IndirectionFirstZ() == 35 && first.Value().IndirectionDepth() == 1);
    CHECK(first.Value().StackSize() == IntVec3(160, 160, 36));
    CHECK(first.Value().BrickOf(1023) == IntVec3(31, 31, 0));
    // z를 지금의 1.5배와 필요한 수 가운데 큰 값으로 늘린다.
    VolumeLightmapLayout tall = first.Value();
    tall.bricks.z = 10;
    CHECK(grow(tall, 4, 10 * 1024 + 1, 2048).Value().bricks == IntVec3(32, 32, 15));
    CHECK(grow(tall, 4, 20 * 1024, 2048).Value().bricks == IntVec3(32, 32, 20));
    CHECK(grow(tall, 4, 100, 2048).Value() == tall);
    // 상한 2048의 z 한도는 (2048 − 1) ÷ 35 = 58이다. 넘으면 x를 먼저 두 배로 한다.
    CHECK(grow(tall, 4, 58 * 1024, 2048).Value().bricks == IntVec3(32, 32, 58));
    CHECK(grow(tall, 4, 58 * 1024 + 1, 2048).Value().bricks == IntVec3(64, 32, 30));
    CHECK(grow(tall, 4, 120 * 1024, 2048).Value().bricks == IntVec3(64, 64, 30));
    // 상한 256에서는 벽돌 크기 4가 51개, 8이 28개까지다.
    CHECK(grow({}, 4, 51 * 51 * 7, 256).Value().bricks == IntVec3(51, 51, 7));
    CHECK(grow({}, 4, 51 * 51 * 7 + 1, 256).Error() == ErrorCode::CapacityExceeded);
    CHECK(grow({}, 8, 1, 256).Value().bricks == IntVec3(28, 28, 1));
    // 색인이 z를 차지하면 x를 늘려 자리를 만든다. 200³칸은 160²texel에 313장이라 들지 않고
    // 255 × 160에는 197장이라 벽돌 한 장이 남는다. 256³칸은 가장 넓혀도 259장이다.
    const auto deep = GrowVolumeLightmapLayout({}, 4, IntVec3(200, 200, 200), 1, 256);
    REQUIRE(deep.IsOk());
    CHECK(deep.Value().bricks == IntVec3(51, 32, 1) && deep.Value().StackSize().z == 232);
    CHECK(GrowVolumeLightmapLayout({}, 4, IntVec3(256, 256, 256), 1, 256).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(grow({}, 0, 1, 256).Error() == ErrorCode::InvalidArgument);
    CHECK(grow({}, 4, 0, 256).Error() == ErrorCode::InvalidArgument);
}

// 조각 셋을 여섯 순서로 켜고 여섯 순서로 뺀다. 칸 8–31을 서로 겹쳐 덮는다.
TEST(Renderer_VolumeLightmapMergeDoesNotDependOnHistory) {
    SystemAllocator allocator;
    constexpr uint32 PartCount = 3;
    constexpr uint32 Orders[6][PartCount] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2},
                                             {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    Volume base(allocator);
    REQUIRE(BuildBase(base, 1));
    for (const auto& addOrder : Orders) {
        for (const auto& removeOrder : Orders) {
            Volume parts[PartCount] = {Volume(allocator), Volume(allocator), Volume(allocator)};
            REQUIRE(BuildPart(parts[0], 2, 8, 16) && BuildPart(parts[1], 3, 16, 16) &&
                    BuildPart(parts[2], 4, 12, 9));
            Fixture fixture(allocator);
            fixture.AddUsed(Id(0), base);
            Array<Volume*> used(allocator);
            REQUIRE(used.TryPushBack(&base).IsOk());
            CHECK(MatchesLastVolume(fixture.atlas, used.View()));
            for (const uint32 part : addOrder) {
                fixture.AddUsed(Id(part + 1), parts[part]);
                REQUIRE(used.TryPushBack(&parts[part]).IsOk());
                CHECK(MatchesLastVolume(fixture.atlas, used.View()));
            }

            for (const uint32 part : removeOrder) {
                fixture.Remove(Id(part + 1));
                CHECK(fixture.Frame() == 0);
                usize index = 0;
                while (used[index] != &parts[part]) {
                    ++index;
                }

                REQUIRE(used.TryRemoveAt(index, 1).IsOk());
                CHECK(MatchesLastVolume(fixture.atlas, used.View()));
            }

            CHECK(fixture.table.UsedSlotCount() == 8);
            CHECK(fixture.table.ContractViolations() == 0);
        }
    }
}

TEST(Renderer_VolumeLightmapUploadsWithinTheBudgetBeforeReady) {
    SystemAllocator allocator;
    Volume base(allocator);
    REQUIRE(BuildBase(base, 1));
    Fixture fixture(allocator);
    fixture.Add(Id(0), base);
    // 벽돌보다 작은 한도에서도 하나는 올린다.
    constexpr VolumeLightmapUploadLimits OneBrick{2048, 1, 65535};
    for (uint32 frame = 0; frame < 7; ++frame) {
        CHECK(fixture.Frame(OneBrick) == 1);
        CHECK(base.status.State() == RenderVolumeLightmapState::Uploading);
        CHECK(fixture.table.PendingBrickCount() == 7 - frame);
    }

    // 준비되기 전의 켜기는 받지 않는다.
    fixture.Use(Id(0), true);
    CHECK(fixture.table.ContractViolations() == 1 && !fixture.table.IsEnabled());
    CHECK(fixture.Frame(OneBrick) == 1);
    CHECK(base.status.State() == RenderVolumeLightmapState::Ready);
    // 준비돼도 스스로 켜지 않는다.
    CHECK(fixture.Frame(OneBrick) == 0);
    CHECK(!fixture.table.IsEnabled() && fixture.table.Indirection().IsEmpty());
    fixture.Use(Id(0), true);
    CHECK(fixture.Frame() == 0 && fixture.table.IsEnabled());
    CHECK(fixture.table.Bounds().min == VolumeMin);
    Volume* const order[] = {&base};
    CHECK(MatchesLastVolume(fixture.atlas, order));
    fixture.Use(Id(0), false);
    CHECK(fixture.Frame() == 0);
    CHECK(!fixture.table.IsEnabled() && fixture.table.Indirection().IsEmpty());
}

// 표본 구의 벽돌 목록이다(Docs/Design/Ignis 14.19.5절). 조각이 바탕 벽돌의 첫 칸, 가운데 칸, 전부,
// 여러 벽돌을 덮어도 바탕의 벽돌은 목록에 남고, 보이는 표본은 칸마다 한 벌이다.
TEST(Renderer_VolumeLightmapSampleBricksFollowTheUsedVolumes) {
    SystemAllocator allocator;
    constexpr uint32 BaseBricks = 8;
    constexpr uint32 BrickSamples = 64;
    // 바탕의 벽돌은 한 변이 두 칸이라 칸 하나에 표본 여덟이 놓인다.
    constexpr uint32 BaseCellSamples = 8;
    struct Range {
        uint32 firstCell;
        uint32 cells;
    };

    const auto countShown = [](RenderVolumeLightmapTable& table,
                               Span<const render::VolumeLightmapSampleBrick> bricks) noexcept {
        uint32 shown = 0;
        const int32 size = static_cast<int32>(table.Layout().brickSize);
        for (const render::VolumeLightmapSampleBrick& brick : bricks) {
            for (int32 sample = 0; sample < size * size * size; ++sample) {
                const IntVec3 local(sample % size, sample / size % size, sample / size / size);
                shown += render::ShowsVolumeLightmapSample(table.Indirection(), table.Layout(),
                                                           brick, local)
                             ? 1u
                             : 0u;
            }
        }

        return shown;
    };
    for (const Range range : {Range{0, 1}, Range{1, 1}, Range{0, 22}, Range{0, CellCount}}) {
        Volume base(allocator);
        Volume part(allocator);
        REQUIRE((BuildBase(base, 1) && BuildPart(part, 2, range.firstCell, range.cells)));
        Fixture fixture(allocator);
        CHECK(fixture.table.SampleBricks().Value().IsEmpty());
        fixture.AddUsed(Id(0), base);
        auto bricks = fixture.table.SampleBricks();
        REQUIRE((bricks && bricks.Value().Size() == BaseBricks));
        for (uint32 index = 0; index < BaseBricks; ++index) {
            const uint32 cell = index % 2 * 2 + index / 2 % 2 * 8 + index / 4 * 32;
            const render::VolumeLightmapSampleBrick expected{cell,
                                                             fixture.table.Indirection()[cell]};
            CHECK((bricks.Value()[index] == expected && expected.Cells() == 2));
        }

        CHECK(countShown(fixture.table, bricks.Value()) == BaseBricks * BrickSamples);

        // 켜지 않은 조각은 목록에 없다.
        fixture.Add(Id(1), part);
        (void)fixture.Frame();
        CHECK(fixture.table.SampleBricks().Value().Size() == BaseBricks);
        fixture.Use(Id(1), true);
        (void)fixture.Frame();
        bricks = fixture.table.SampleBricks();
        REQUIRE((bricks && bricks.Value().Size() == BaseBricks + range.cells));
        for (uint32 index = 0; index < range.cells; ++index) {
            const uint32 cell = range.firstCell + index;
            const render::VolumeLightmapSampleBrick expected{cell,
                                                             fixture.table.Indirection()[cell]};
            CHECK((bricks.Value()[BaseBricks + index] == expected && expected.Cells() == 1));
        }

        CHECK(countShown(fixture.table, bricks.Value()) ==
              range.cells * BrickSamples + (CellCount - range.cells) * BaseCellSamples);

        fixture.Use(Id(1), false);
        (void)fixture.Frame();
        bricks = fixture.table.SampleBricks();
        REQUIRE((bricks && bricks.Value().Size() == BaseBricks));
        CHECK(countShown(fixture.table, bricks.Value()) == BaseBricks * BrickSamples);
        fixture.Use(Id(0), false);
        (void)fixture.Frame();
        CHECK(fixture.table.SampleBricks().Value().IsEmpty());
    }
}

// 구운 바탕은 고운 벽돌이 거친 벽돌의 칸을 덮는다. 첫 칸이 덮인 거친 벽돌도 목록에 있고, 남은 칸의
// 표본이 보인다.
TEST(Renderer_VolumeLightmapSampleBricksKeepPartlyCoveredCoarseBricks) {
    SystemAllocator allocator;
    // 한 변이 네 칸인 벽돌 하나를 칸 0, 21, 63에서 고운 벽돌이 덮는다.
    constexpr uint32 FineCells[] = {0, 21, 63};
    constexpr uint32 FineCount = 3;
    constexpr uint32 FineSamples = 64;
    Volume base(allocator);
    base.cells = Cells;
    REQUIRE((base.indirection.TryResize(CellCount * 4) && FillBricks(base, 1, 4, FineCount + 1)));
    for (uint32 cell = 0; cell < CellCount; ++cell) {
        SetEntry(base,
                 IntVec3(static_cast<int32>(cell % 4), static_cast<int32>(cell / 4 % 4),
                         static_cast<int32>(cell / 16)),
                 0, 4);
    }

    for (uint32 fine = 0; fine < FineCount; ++fine) {
        const uint32 cell = FineCells[fine];
        SetEntry(base,
                 IntVec3(static_cast<int32>(cell % 4), static_cast<int32>(cell / 4 % 4),
                         static_cast<int32>(cell / 16)),
                 fine + 1, 1);
    }

    Fixture fixture(allocator);
    fixture.AddUsed(Id(0), base);
    const auto bricks = fixture.table.SampleBricks();
    REQUIRE((bricks && bricks.Value().Size() == FineCount + 1));
    uint32 coarseCount = 0;
    uint32 shown = 0;
    for (const render::VolumeLightmapSampleBrick& brick : bricks.Value()) {
        if (brick.Cells() == 4) {
            ++coarseCount;
            CHECK((brick == render::VolumeLightmapSampleBrick{0, fixture.table.Indirection()[1]}));
        }

        for (int32 sample = 0; sample < 64; ++sample) {
            const IntVec3 local(sample % 4, sample / 4 % 4, sample / 16);
            shown += render::ShowsVolumeLightmapSample(fixture.table.Indirection(),
                                                       fixture.table.Layout(), brick, local)
                         ? 1u
                         : 0u;
        }
    }

    // 거친 벽돌의 표본은 칸마다 하나다.
    CHECK(coarseCount == 1);
    CHECK(shown == FineCount * FineSamples + (CellCount - FineCount));
}

// 표본 구의 자리와 크기다. 멀어지면 화면의 최소 크기를 지키고 방향 없는 값으로 옮긴다.
TEST(Renderer_VolumeLightmapSampleSpheresKeepAMinimumScreenSize) {
    VolumeLightmapLayout layout;
    layout.brickSize = 4;
    layout.indirectionDimensions = Cells;
    constexpr uint32 TwoCells = 2u << 24;
    // 첫 칸이 (2, 0, 0)인 두 칸짜리 벽돌이다.
    const render::VolumeLightmapSampleBrick brick{2, TwoCells};
    const IntVec3 sample(1, 2, 3);
    const Vec3d center = VolumeMin + Vec3d(2.5, 1.0, 1.5) * CellSize;
    const auto sphereAt = [&](const render::VolumeLightmapSampleView& view) noexcept {
        return render::ReferenceVolumeLightmapSampleSphere(BoundsOf(Cells), layout, brick, sample,
                                                           view, {});
    };
    // 벽돌의 크기 200 cm × 0.01이다.
    constexpr double Radius = 2.0;
    constexpr double Tolerance = 1.0e-6;
    const auto near1 = sphereAt({center - Vec3d(100.0, 0.0, 0.0), 1.0, false});
    CHECK((near1.center - center).Length() < Tolerance);
    CHECK((math::Abs(near1.radius - Radius) < Tolerance && near1.directional == 1.0));

    // 화면에서 2 ÷ 10000이라 최소 크기 0.001 × √2로 커진다.
    const auto distant = sphereAt({center - Vec3d(0.0, 1.0e4, 0.0), 1.0, false});
    CHECK(math::Abs(distant.radius - 10.0 * math::Sqrt(2.0)) < 1.0e-5);
    CHECK(math::Abs(distant.directional - 0.01) < Tolerance);

    // 화각이 좁으면 같은 거리에서도 크게 보인다.
    const auto zoomed = sphereAt({center - Vec3d(0.0, 1.0e4, 0.0), 100.0, false});
    CHECK((math::Abs(zoomed.radius - Radius) < Tolerance && zoomed.directional == 1.0));

    // 직교 view는 거리를 보지 않는다.
    const auto flat = sphereAt({center - Vec3d(1.0e6, 0.0, 0.0), 1.0e-3, true});
    CHECK(math::Abs(flat.radius - Radius) < Tolerance);
    CHECK(math::Abs(flat.directional - 0.19) < 1.0e-5);
}

// 벽돌 크기 1에 자리 1024개로 시작해 z를 늘린다. 기록하지 못한 계획은 다음 프레임에 그대로 온다.
TEST(Renderer_VolumeLightmapGrowthMovesUploadedBricks) {
    SystemAllocator allocator;
    constexpr IntVec3 WideCells(16, 16, 8);
    constexpr uint32 PartBricks = 1500;
    Volume base(allocator);
    base.cells = WideCells;
    REQUIRE(base.indirection.TryResize(Count(WideCells) * 4) && FillBricks(base, 1, 1, 1));
    for (usize cell = 0; cell < Count(WideCells); ++cell) {
        base.indirection[cell * 4 + 3] = 16;
    }

    Volume part(allocator);
    part.cells = WideCells;
    REQUIRE(part.indirection.TryResize(Count(WideCells) * 4) && FillBricks(part, 2, 1, PartBricks));
    for (uint32 brick = 0; brick < PartBricks; ++brick) {
        const int32 cell = static_cast<int32>(brick);
        const IntVec3 position(cell % 16, cell / 16 % 16, cell / 256);
        REQUIRE(part.positions.TryPushBack(position).IsOk());
        SetEntry(part, position, brick, 1);
    }

    Fixture fixture(allocator);
    fixture.AddUsed(Id(0), base);
    CHECK(fixture.table.Layout().bricks == IntVec3(32, 32, 1));
    fixture.Add(Id(1), part);
    VolumeLightmapUploadPlan lost(allocator);
    REQUIRE(fixture.table.Plan(Unlimited, lost).IsOk());
    CHECK(lost.copiedSlots == 1 && lost.previous.bricks == IntVec3(32, 32, 1));
    CHECK(part.status.State() == RenderVolumeLightmapState::Uploading);
    CHECK(fixture.Frame() == PartBricks);
    CHECK(part.status.State() == RenderVolumeLightmapState::Ready);
    CHECK(fixture.table.Layout().bricks == IntVec3(32, 32, 2));
    Volume* const order[] = {&base, &part};
    CHECK(MatchesLastVolume(fixture.atlas, Span<Volume* const>(order, 1)));
    fixture.Use(Id(1), true);
    CHECK(fixture.Frame() == 0);
    CHECK(MatchesLastVolume(fixture.atlas, order));
}

TEST(Renderer_VolumeLightmapCapacityRejectsWholeVolumes) {
    SystemAllocator allocator;
    // 상한 36: 벽돌 크기 4는 축마다 일곱, z는 하나라 자리가 49개다.
    constexpr VolumeLightmapUploadLimits Small{36, uint64{1} << 30, 65535};
    Volume base(allocator);
    Volume fits(allocator);
    Volume tooMany(allocator);
    REQUIRE(BuildBase(base, 1) && BuildPart(fits, 2, 0, 41) && BuildPart(tooMany, 3, 0, 1));
    Fixture fixture(allocator);
    fixture.Add(Id(0), base);
    CHECK(fixture.Frame(Small) == 8);
    fixture.Use(Id(0), true);
    fixture.Add(Id(1), fits);
    CHECK(fixture.Frame(Small) == 41);
    fixture.Add(Id(2), tooMany);
    CHECK(fixture.Frame(Small) == 0);
    CHECK(tooMany.status.State() == RenderVolumeLightmapState::Rejected &&
          tooMany.status.Reason() == ErrorCode::CapacityExceeded);
    // 거부된 조각은 바탕을 건드리지 않고, 제거는 위반이 아니다.
    CHECK(fixture.table.IsEnabled() && fixture.table.UsedSlotCount() == 49);
    fixture.Remove(Id(2));
    CHECK(fixture.table.ContractViolations() == 0);

    // 바탕도 일부만 넣지 않는다.
    Volume large(allocator);
    REQUIRE(BuildBase(large, 5));
    Fixture small(allocator);
    small.Add(Id(0), large);
    CHECK(small.Frame({10, 1, 1}) == 0);
    CHECK(large.status.Reason() == ErrorCode::CapacityExceeded);
    CHECK(small.table.Layout().IsEmpty() && small.table.UsedSlotCount() == 0);

    // 색인은 버퍼 하나에 들어야 한다.
    Volume wide(allocator);
    REQUIRE(BuildBase(wide, 6));
    Fixture buffers(allocator);
    VolumeLightmapUploadLimits limits = Unlimited;
    limits.bufferBytes = CellCount * 4 - 1;
    buffers.Add(Id(0), wide);
    CHECK(buffers.Frame(limits) == 0);
    CHECK(wide.status.Reason() == ErrorCode::CapacityExceeded);
    limits.bufferBytes = CellCount * 4;
    Volume exact(allocator);
    REQUIRE(BuildBase(exact, 7));
    buffers.Add(Id(1), exact);
    CHECK(buffers.Frame(limits) == 8);
    CHECK(exact.status.State() == RenderVolumeLightmapState::Ready);
}

// 텍스처를 잃으면 켜진 볼륨과 반쯤 올린 볼륨이 모두 꺼지고, 새 볼륨은 처음부터 다시 받는다.
TEST(Renderer_VolumeLightmapLostTexturesRejectEveryVolume) {
    SystemAllocator allocator;
    constexpr VolumeLightmapUploadLimits OneBrick{2048, 1, 65535};
    Volume base(allocator);
    Volume part(allocator);
    Volume partial(allocator);
    Volume next(allocator);
    REQUIRE(BuildBase(base, 1) && BuildPart(part, 2, 0, 4) && BuildPart(partial, 3, 8, 4) &&
            BuildBase(next, 4));
    Fixture fixture(allocator);
    fixture.AddUsed(Id(0), base);
    fixture.AddUsed(Id(1), part);
    fixture.Add(Id(2), partial);
    CHECK(fixture.Frame(OneBrick) == 1);

    // 장치가 더 올리지 못하면 올리는 중인 것만 거부한다.
    fixture.table.RejectUploading(ErrorCode::Unsupported, "test");
    CHECK(partial.status.Reason() == ErrorCode::Unsupported);
    CHECK(fixture.table.IsEnabled() && fixture.table.UsedSlotCount() == 12);
    CHECK(fixture.table.PendingBrickCount() == 0);
    CHECK(fixture.Frame() == 0);
    Volume* const kept[] = {&base, &part};
    CHECK(MatchesLastVolume(fixture.atlas, kept));

    fixture.table.RejectAll(ErrorCode::DependencyFailed, "test");
    CHECK(base.status.Reason() == ErrorCode::DependencyFailed &&
          part.status.Reason() == ErrorCode::DependencyFailed);
    CHECK(!fixture.table.IsEnabled() && fixture.table.UsedSlotCount() == 0);
    CHECK(fixture.Frame() == 0);
    CHECK(fixture.table.Layout().IsEmpty() && fixture.table.Indirection().IsEmpty());
    // 거부를 아직 못 본 켜기와 끄기는 위반이 아니다.
    fixture.Use(Id(0), true);
    fixture.Use(Id(0), false);
    CHECK(fixture.table.ContractViolations() == 0 && !fixture.table.IsEnabled());

    // 거부된 id가 남아 있어도 새 바탕을 받는다.
    fixture.AddUsed(Id(3), next);
    Volume* const order[] = {&next};
    CHECK(MatchesLastVolume(fixture.atlas, order));
    fixture.Remove(Id(1));
    fixture.Remove(Id(0));
    CHECK(fixture.table.ContractViolations() == 0 && fixture.table.IsEnabled());
}

TEST(Renderer_VolumeLightmapReplacesTheBaseInOnePacket) {
    SystemAllocator allocator;
    Volume base(allocator);
    Volume part(allocator);
    Volume next(allocator);
    REQUIRE(BuildBase(base, 1) && BuildPart(part, 2, 0, 16) && BuildBase(next, 3, 2));
    Fixture fixture(allocator);
    fixture.AddUsed(Id(0), base);
    fixture.AddUsed(Id(1), part);
    // 조각이 남은 바탕은 빼지 않는다.
    fixture.Remove(Id(0));
    CHECK(fixture.table.ContractViolations() == 1 && fixture.table.IsEnabled());
    // 목록의 순서와 관계없이 조각, 바탕 순으로 빼고 새 바탕을 받는다.
    const RenderVolumeLightmapId removes[] = {Id(0), Id(1)};
    const RenderVolumeLightmapAdd add{Id(0, 2), DescOf(next)};
    SceneChangeList changes;
    changes.volumeLightmapRemoves = removes;
    changes.volumeLightmapAdds = Span<const RenderVolumeLightmapAdd>(&add, 1);
    CHECK(render::HasSceneChanges(changes));
    fixture.Apply(changes);
    CHECK(fixture.table.ContractViolations() == 1 && !fixture.table.IsEnabled());
    CHECK(fixture.Frame() == 8);
    CHECK(next.status.State() == RenderVolumeLightmapState::Ready);
    CHECK(fixture.table.Layout().brickSize == 2);
    fixture.Use(Id(0, 2), true);
    CHECK(fixture.Frame() == 0);
    Volume* const order[] = {&next};
    CHECK(MatchesLastVolume(fixture.atlas, order));
    fixture.Remove(Id(0, 2));
    VolumeLightmapUploadPlan plan(allocator);
    REQUIRE(fixture.table.Plan(Unlimited, plan).IsOk());
    CHECK(plan.layout.IsEmpty() && plan.uploads.IsEmpty() && plan.indirection.IsEmpty());
    // 지난 id는 위반이다.
    fixture.Remove(Id(0, 2));
    fixture.Add(Id(0, 2), next);
    CHECK(fixture.table.ContractViolations() == 3);
}

TEST(Renderer_VolumeLightmapRejectsInvalidVolumes) {
    SystemAllocator allocator;
    Volume base(allocator);
    Volume part(allocator);
    REQUIRE(BuildBase(base, 1) && BuildPart(part, 2, 0, 4));
    CHECK(RenderVolumeLightmapTable::ValidateDesc(DescOf(base)) == nullptr);
    CHECK(RenderVolumeLightmapTable::ValidateDesc(DescOf(part)) == nullptr);
    using Change = void (*)(RenderVolumeLightmapDesc&);
    const Change baseChanges[] = {
        [](RenderVolumeLightmapDesc& desc) { desc.bounds.max.x = desc.bounds.min.x; },
        [](RenderVolumeLightmapDesc& desc) { desc.indirectionDimensions.y = 0; },
        [](RenderVolumeLightmapDesc& desc) { desc.indirectionDimensions.z = 3; },
        [](RenderVolumeLightmapDesc& desc) { desc.brickSize = 0; },
        [](RenderVolumeLightmapDesc& desc) { desc.brickSize = 9; },
        [](RenderVolumeLightmapDesc& desc) { desc.brickDataDimensions.x -= 1; },
        [](RenderVolumeLightmapDesc& desc) { desc.ambientVector.texels = {}; },
        [](RenderVolumeLightmapDesc& desc) { desc.shCoefficients[5].texels = {}; },
        [](RenderVolumeLightmapDesc& desc) {
            desc.shCoefficients[0].format = graphics::PixelFormat::R8Unorm;
        },
        [](RenderVolumeLightmapDesc& desc) {
            desc.skyBentNormal.texels = desc.skyBentNormal.texels.Left(4);
        },
        [](RenderVolumeLightmapDesc& desc) {
            desc.directionalLightShadowing.format = graphics::PixelFormat::RGBA8Unorm;
        },
        [](RenderVolumeLightmapDesc& desc) { desc.indirection = {}; },
    };
    for (const Change change : baseChanges) {
        RenderVolumeLightmapDesc desc = DescOf(base);
        change(desc);
        CHECK(RenderVolumeLightmapTable::ValidateDesc(desc) != nullptr);
    }

    // 하늘과 그림자 층은 없어도 된다.
    RenderVolumeLightmapDesc open = DescOf(base);
    open.skyBentNormal = {};
    open.directionalLightShadowing = {};
    CHECK(RenderVolumeLightmapTable::ValidateDesc(open) == nullptr);
    // 칸 수 0과 atlas 밖의 벽돌이다.
    const uint8 cells = base.indirection[3];
    base.indirection[3] = 0;
    CHECK(RenderVolumeLightmapTable::ValidateDesc(DescOf(base)) != nullptr);
    base.indirection[3] = cells;
    base.indirection[1] = 200;
    CHECK(RenderVolumeLightmapTable::ValidateDesc(DescOf(base)) != nullptr);
    base.indirection[1] = 0;
    part.positions[1] = IntVec3(4, 0, 0);
    CHECK(RenderVolumeLightmapTable::ValidateDesc(DescOf(part)) != nullptr);
    part.positions[1] = IntVec3(1, 0, 0);

    // 바탕이 준비되지 않은 조각, 둘째 바탕, 격자가 다른 조각이다.
    Fixture fixture(allocator);
    fixture.Add(Id(1), part);
    CHECK(part.status.Reason() == ErrorCode::NotReady);
    fixture.AddUsed(Id(0), base);
    Volume second(allocator);
    REQUIRE(BuildBase(second, 3));
    fixture.Add(Id(2), second);
    CHECK(second.status.Reason() == ErrorCode::AlreadyExists);
    Volume other(allocator);
    REQUIRE(BuildPart(other, 4, 0, 4));
    RenderVolumeLightmapAdd moved{Id(3), DescOf(other)};
    moved.desc.bounds.max.z += 1.0;
    SceneChangeList changes;
    changes.volumeLightmapAdds = Span<const RenderVolumeLightmapAdd>(&moved, 1);
    fixture.Apply(changes);
    CHECK(other.status.Reason() == ErrorCode::InvalidArgument);
    CHECK(fixture.table.StateOf(Id(3)) == RenderVolumeLightmapState::Rejected);
    // 거부된 볼륨은 id가 살아 있어 제거를 받는다. 자리도 쓰지 않는다.
    for (const uint32 index : {1u, 2u, 3u}) {
        fixture.Remove(Id(index));
    }

    CHECK(fixture.table.ContractViolations() == 0 && fixture.table.UsedSlotCount() == 8);
}

// 렌더러에 닿지 못한 packet의 볼륨은 거부로 알린다. 알리지 않으면 게임 lane이 끝없이 기다린다.
// ApplyFrame이 장면을 바꾸기 전에 실패한 것과, lane이 열리지 않아 적용하지 않은 것을 본다.
TEST(Renderer_VolumeLightmapUnappliedPacketIsRejected) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    const render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    Volume volume(allocator);
    REQUIRE(BuildBase(volume, 1));
    RenderVolumeLightmapAdd adds[] = {{Id(0), DescOf(volume)}, {Id(1), DescOf(volume)}};
    adds[1].desc.status = nullptr;
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{1, 1, 0};
    packet.changes.volumeLightmapAdds = Span<const RenderVolumeLightmapAdd>(adds);
    {
        render::Renderer renderer(allocator, desc);
        // 프레임 번호 0은 받지 않는다.
        const Result<void> applied = renderer.ApplyFrame(packet, 0);
        CHECK((!applied && applied.Error() == ErrorCode::InvalidArgument));
        CHECK(volume.status.State() == RenderVolumeLightmapState::Rejected);
        CHECK(volume.status.Reason() == ErrorCode::DependencyFailed);
    }

    Volume waiting(allocator);
    REQUIRE(BuildBase(waiting, 1));
    adds[0].desc = DescOf(waiting);
    render::testing::RecordingDevice device(allocator);
    render::RenderLane lane(allocator, device);
    render::RendererLaneScenes scenes(allocator, desc, render::RendererGpuDesc{});
    Array<render::RenderHandle> retired(allocator);
    scenes.FinishFrame(lane, false, Span<const render::RendererFramePacket>(&packet, 1), retired);
    CHECK(waiting.status.State() == RenderVolumeLightmapState::Rejected);
    CHECK((waiting.status.Reason() == ErrorCode::DependencyFailed && retired.IsEmpty()));
}

} // namespace volume_lightmap_table_tests_file
