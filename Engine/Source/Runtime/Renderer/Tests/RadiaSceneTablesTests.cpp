#include "InstanceGroupBench.h"
#include "RadiaTestScene.h"
#include "RendererTestInstances.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RadiaCardPlacementGpu.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RadiaSceneTables.h>
#include <Shared/RadiaSceneLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// Radia 장면 표 시험이다(Docs/Design/Renderer 37.5f절 5): 칸의 값, 페이지 → atlas 자리, 늦게 받은
// GPU 행, 바뀐 구간만 적은 표와 처음부터 적은 표의 비교, 시각화할 카드 고르기.
using namespace rocks;
using namespace rocks::render;

namespace radia_scene_tables_tests_file {

using renderer_test::AllSlots;
using renderer_test::GroupAddOf;
using renderer_test::GroupChanges;
using renderer_test::GroupId;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::MakeLinePayload;
using renderer_test::RadiaBench;
using renderer_test::TranslationOf;
using shader::ShaderUint2;
using shader::ShaderUint4;

float FloatOf(uint32 bits) noexcept {
    return platform::BitCast<float>(bits);
}

Vec3 VectorOf(const ShaderUint4& value) noexcept {
    return Vec3(FloatOf(value.x), FloatOf(value.y), FloatOf(value.z));
}

GpuSceneDesc GpuDesc(uint32 capacity) noexcept {
    GpuSceneDesc desc;
    desc.capacity = capacity;
    desc.frameSlots = 2;
    return desc;
}

// 장면·GPU Scene·표를 함께 진행한다.
struct TableBench {
    explicit TableBench(uint32 gpuCapacity = 64) noexcept
        : gpuScene(bench.allocator, GpuDesc(gpuCapacity)), tables(bench.allocator) {
    }

    // 장면 적용 하나를 이어서 반영한다.
    bool Follow() noexcept {
        return gpuScene.Update(bench.scene, bench.meshes, bench.frame).IsOk() &&
               tables.Update(bench.radia, gpuScene).IsOk();
    }

    void MarkUploaded() noexcept {
        tables.MarkUploaded();
        bench.radia.MarkUploaded();
    }

    bool Add(Span<const RenderInstanceAdd> adds) noexcept {
        return bench.Add(adds) && Follow();
    }

    Span<const ShaderUint4> CardRow(uint32 card) const noexcept {
        return tables.Cards().Slice(usize{card} * RadiaCardUint4Count, RadiaCardUint4Count);
    }

    Span<const ShaderUint4> MeshCardsRow(uint32 index) const noexcept {
        return tables.MeshCards().Slice(usize{index} * RadiaMeshCardsUint4Count,
                                        RadiaMeshCardsUint4Count);
    }

    RadiaBench bench;
    GpuScene gpuScene;
    RadiaSceneTables tables;
};

template <typename Element>
bool SameBytes(Span<const Element> left, Span<const Element> right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() ||
            platform::MemoryEquals(left.Data(), right.Data(), left.Size() * sizeof(Element)));
}

// 바뀐 구간만 고쳐 온 표가 처음부터 적은 표와 같다.
bool MatchesFreshTables(const TableBench& bench) noexcept {
    RadiaSceneTables fresh(const_cast<SystemAllocator&>(bench.bench.allocator));
    return fresh.Update(bench.bench.radia, bench.gpuScene).IsOk() && fresh.UploadsAll() &&
           SameBytes(bench.tables.Cards(), fresh.Cards()) &&
           SameBytes(bench.tables.MeshCards(), fresh.MeshCards()) &&
           SameBytes(bench.tables.Pages(), fresh.Pages()) &&
           SameBytes(bench.tables.CardPages(), fresh.CardPages()) &&
           SameBytes(bench.tables.Instances(), fresh.Instances());
}

// Radia/RadiaSceneCommon.rsh LocateRadiaCardPage와 같은 계산이다.
struct Location {
    bool found = false;
    uint32 cardPage = 0;
    // atlas의 texel 자리와, 읽는 페이지의 크기·모서리다.
    Vec2d texel;
    Vec2d corner;
    Vec2d size;
};

Location Locate(const TableBench& bench, uint32 card, Vec2d uv, bool finest) noexcept {
    const ShaderUint4& pages = bench.CardRow(card)[RadiaCardPages];
    const uint32 counts = finest ? pages.z : pages.x;
    const uint32 offset = finest ? pages.w : pages.y;
    const uint32 countX = counts & 65535u;
    const uint32 countY = counts >> 16u;
    const uint32 pageX = static_cast<uint32>(uv.x * countX);
    const uint32 pageY = static_cast<uint32>(uv.y * countY);
    const ShaderUint2& value = bench.tables.Pages()[offset + pageY * countX + pageX];
    const uint32 levels[2] = {(value.x >> RadiaPageLevelXShift) & RadiaPageLevelMask,
                              value.x >> RadiaPageLevelYShift};
    const uint32 corners[2] = {value.x & RadiaPageSampleMask,
                               (value.x >> RadiaPageSampleYShift) & RadiaPageSampleMask};
    Location out;
    out.found = levels[0] != 0;
    out.cardPage = value.y;
    double texel[2];
    double sizes[2];
    for (uint32 axis = 0; axis < 2; ++axis) {
        const uint32 inPage = math::Min(levels[axis], RadiaSceneSharedPageLevel);
        const double levelPages = static_cast<double>(1u << (levels[axis] - inPage));
        sizes[axis] = static_cast<double>(1u << inPage);
        const double scaled = (axis == 0 ? uv.x : uv.y) * levelPages;
        const double page = platform::PlatformMath::Floor(scaled);
        const double low = page > 0.0 ? 0.5 : 0.0;
        const double high = page + 1.0 < levelPages ? 0.5 : 0.0;
        const double inTexels = (scaled - page) * (sizes[axis] - low - high) + low;
        texel[axis] = corners[axis] * RadiaSceneTileSize +
                      math::Clamp(inTexels, 0.5, sizes[axis] - 0.5 - 1.0 / 512.0);
    }

    out.texel = Vec2d(texel[0], texel[1]);
    out.corner = Vec2d(corners[0] * RadiaSceneTileSize, corners[1] * RadiaSceneTileSize);
    out.size = Vec2d(sizes[0], sizes[1]);
    return out;
}

TEST(RadiaSceneTables_CardAndMeshCardsRows) {
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7);
    const Vec3d remote(12345678.25, -8765432.5, 54321.0);
    TableBench bench;
    bench.bench.view.origin = remote;
    // 카드가 가로로 길어지는 뒤집힌 인스턴스다.
    const RenderInstanceAdd adds[] = {
        InstanceAddOf(0, TranslationOf(-3000.0) * Mat4d::Translation(remote)),
        InstanceAddOf(1, Mat4d::Scale(Vec3d(-8.0, 1.0, 1.5)) * MakeRotation(turn) *
                             Mat4d::Translation(remote))};
    REQUIRE(bench.bench.ready && bench.Add(adds));
    const RadiaScene& radia = bench.bench.radia;
    const uint32 index = radia.MeshCardsOf(1);
    REQUIRE(index != NoRadiaMeshCards);
    const RadiaMeshCards& placed = radia.MeshCards(index);
    const Span<const ShaderUint4> row = bench.MeshCardsRow(index);
    const Vec3 low(FloatOf(row[RadiaMeshCardsAxes].w), FloatOf(row[RadiaMeshCardsAxes + 1].w),
                   FloatOf(row[RadiaMeshCardsAxes + 2].w));
    CHECK((Vec3d(VectorOf(row[RadiaMeshCardsOriginHigh])) + Vec3d(low) - placed.origin).Length() <
          1.0e-6);
    for (uint32 axis = 0; axis < 3; ++axis) {
        CHECK((Vec3d(VectorOf(row[RadiaMeshCardsAxes + axis])) - placed.axes[axis]).Length() <
              1.0e-6);
    }

    CHECK(row[RadiaMeshCardsRange].x == placed.firstCard &&
          row[RadiaMeshCardsRange].y == placed.cardCount &&
          row[RadiaMeshCardsRange].z == placed.directionMasks[0] &&
          row[RadiaMeshCardsRange].w == placed.directionMasks[1] &&
          row[RadiaMeshCardsMasks].x == placed.directionMasks[2] &&
          row[RadiaMeshCardsMasks].w == placed.directionMasks[5]);

    const RadiaSurfaceCache& cache = radia.SurfaceCache();
    for (uint32 number = 0; number < placed.cardCount; ++number) {
        const uint32 cardIndex = placed.firstCard + number;
        const RadiaCard& card = radia.Card(cardIndex);
        const Span<const ShaderUint4> cardRow = bench.CardRow(cardIndex);
        const uint32 flags = cardRow[RadiaCardOriginHigh].w;
        CHECK(((flags >> RadiaCardDirectionShift) & 15u) == card.direction &&
              ((flags >> RadiaCardLightingChannelsShift) & 15u) == 1u &&
              (flags & RadiaCardVisible) != 0 && (flags & RadiaCardHeightfield) == 0);
        const RadiaCardLevelBias bias = RadiaCardLevelBiasOf(card.halfExtent.x, card.halfExtent.y);
        CHECK((flags & 255u) == bias.x && ((flags >> RadiaCardBiasYShift) & 255u) == bias.y);
        const Vec3d origin =
            Vec3d(VectorOf(cardRow[RadiaCardOriginHigh])) +
            Vec3d(FloatOf(cardRow[RadiaCardAxes].w), FloatOf(cardRow[RadiaCardAxes + 1].w),
                  FloatOf(cardRow[RadiaCardAxes + 2].w));
        CHECK((origin - card.origin).Length() < 1.0e-6);
        CHECK(VectorOf(cardRow[RadiaCardAxes]) == Vec3(card.axisX.x, card.axisY.x, card.axisZ.x) &&
              VectorOf(cardRow[RadiaCardAxes + 1]) ==
                  Vec3(card.axisX.y, card.axisY.y, card.axisZ.y) &&
              VectorOf(cardRow[RadiaCardAxes + 2]) ==
                  Vec3(card.axisX.z, card.axisY.z, card.axisZ.z));
        CHECK(VectorOf(cardRow[RadiaCardLocalCenter]) == card.center &&
              cardRow[RadiaCardLocalCenter].w ==
                  (card.localAxisX | (card.localAxisY << 3) | (card.localAxisZ << 6)) &&
              VectorOf(cardRow[RadiaCardExtent]) == card.halfExtent);
        const RadiaResidentLevel& level = cache.Level(cardIndex, cache.BaseLevel(cardIndex));
        CHECK(cardRow[RadiaCardPages].x == (level.layout.pagesX | (level.layout.pagesY << 16)) &&
              cardRow[RadiaCardPages].y == level.firstPage &&
              cardRow[RadiaCardPages].z == cardRow[RadiaCardPages].x &&
              cardRow[RadiaCardPages].w == level.firstPage);
        const float texels = 0.5f * (card.halfExtent.x / (1u << level.layout.levelX) +
                                     card.halfExtent.y / (1u << level.layout.levelY));
        CHECK(math::Abs(FloatOf(cardRow[RadiaCardExtent].w) - texels) < 1.0e-4f);
    }

    // 너무 멀어 카드가 없는 인스턴스와, GPU 행 → 메시 카드다.
    CHECK(radia.MeshCardsOf(0) == NoRadiaMeshCards);
    CHECK(bench.tables.Instances()[bench.gpuScene.GpuRowOf(1)] == index &&
          bench.tables.Instances()[bench.gpuScene.GpuRowOf(0)] == RadiaNoMeshCards);
}

// 표만으로 구한 atlas 자리가 카드 페이지의 두 상자로 구한 자리와 같고, 표본이 그 페이지 밖으로
// 나가지 않는다.
TEST(RadiaSceneTables_PagesPointIntoTheAtlas) {
    TableBench bench;
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, Mat4d::Scale(Vec3d(100.0, 30.0, 1.0))),
                                      InstanceAddOf(1, TranslationOf(0.0, 0.0, 300.0))};
    bench.bench.view.origin = Vec3d(0.0, 0.0, 550.0);
    REQUIRE(bench.bench.ready && bench.Add(adds) && bench.bench.Settle() && bench.Follow());
    const RadiaScene& radia = bench.bench.radia;
    const double atlasSize = radia.SurfaceCache().AtlasPages() * RadiaPhysicalPageSize;
    uint32 pagedCards = 0;
    for (const uint32 instance : {0u, 1u}) {
        const RadiaMeshCards& placed = radia.MeshCards(radia.MeshCardsOf(instance));
        for (uint32 card = placed.firstCard; card < placed.firstCard + placed.cardCount; ++card) {
            pagedCards += bench.CardRow(card)[RadiaCardPages].x > (1u | (1u << 16)) ? 1u : 0u;
            for (uint32 step = 0; step < 33 * 33; ++step) {
                const Vec2d uv(math::Min((step % 33) / 32.0, 0.999999),
                               math::Min((step / 33) / 32.0, 0.999999));
                const Location at = Locate(bench, card, uv, false);
                REQUIRE(at.found);
                const Span<const ShaderUint4> page = bench.tables.CardPages().Slice(
                    usize{at.cardPage} * RadiaCardPageUint4Count, RadiaCardPageUint4Count);
                CHECK(page[RadiaCardPageOwner].x == card);
                CHECK(page[RadiaCardPageOwner].z ==
                      (static_cast<uint32>(at.size.x) | (static_cast<uint32>(at.size.y) << 16)));
                const ShaderUint4& cardRect = page[RadiaCardPageCardRect];
                const ShaderUint4& atlasRect = page[RadiaCardPageAtlasRect];
                const double ratioX =
                    (uv.x - FloatOf(cardRect.x)) / (FloatOf(cardRect.z) - FloatOf(cardRect.x));
                const double ratioY =
                    (uv.y - FloatOf(cardRect.y)) / (FloatOf(cardRect.w) - FloatOf(cardRect.y));
                CHECK(ratioX > -1.0e-6 && ratioX < 1.000001 && ratioY > -1.0e-6 &&
                      ratioY < 1.000001);
                const double wantedX =
                    math::Lerp(double{FloatOf(atlasRect.x)}, double{FloatOf(atlasRect.z)}, ratioX) *
                    atlasSize;
                const double wantedY =
                    math::Lerp(double{FloatOf(atlasRect.y)}, double{FloatOf(atlasRect.w)}, ratioY) *
                    atlasSize;
                // 가장자리에서는 반 texel 안으로 자른다.
                const auto inside = [](double value, double corner, double size) noexcept {
                    return math::Clamp(value, corner + 0.5, corner + size - 0.5);
                };
                CHECK(math::Abs(inside(wantedX, at.corner.x, at.size.x) - at.texel.x) < 0.02 &&
                      math::Abs(inside(wantedY, at.corner.y, at.size.y) - at.texel.y) < 0.02);
            }
        }
    }

    // 큰 앞면은 페이지를 여럿 쓴다.
    CHECK(pagedCards >= 2);
}

// GPU 행을 늦게 받은 인스턴스도 받은 프레임에 표에 들어간다.
TEST(RadiaSceneTables_InstancesFollowTheGpuRows) {
    TableBench bench(2);
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0)),
                                      InstanceAddOf(1, TranslationOf(200.0)),
                                      InstanceAddOf(2, TranslationOf(400.0))};
    REQUIRE(bench.bench.ready && bench.Add(adds));
    REQUIRE(bench.gpuScene.GpuRowOf(2) == NoGpuSceneRow &&
            bench.bench.radia.MeshCardsOf(2) != NoRadiaMeshCards);
    CHECK(MatchesFreshTables(bench));
    bench.MarkUploaded();
    const uint32 freed = bench.gpuScene.GpuRowOf(0);
    const RenderInstanceId removed = InstanceId(0);
    SceneChangeList removal;
    removal.removes = Span<const RenderInstanceId>(&removed, 1);
    REQUIRE(bench.bench.Apply(removal) && bench.Follow());
    CHECK(bench.gpuScene.GpuRowOf(2) != NoGpuSceneRow ||
          bench.tables.Instances()[freed] == RadiaNoMeshCards);
    for (uint32 step = 0; step < 8 && bench.gpuScene.GpuRowOf(2) == NoGpuSceneRow; ++step) {
        bench.MarkUploaded();
        REQUIRE(bench.bench.Apply() && bench.Follow());
    }

    REQUIRE(bench.gpuScene.GpuRowOf(2) == freed);
    CHECK(bench.tables.Instances()[freed] == bench.bench.radia.MeshCardsOf(2));
    REQUIRE(bench.tables.DirtyInstances().Size() == 1);
    CHECK((bench.tables.DirtyInstances()[0] == ElementRange{freed, 1}));
    CHECK(MatchesFreshTables(bench));
}

// 묶음의 인스턴스마다 자기 GPU 행 칸이 자기 카드를 가리킨다.
bool AreGroupRowsLinked(const TableBench& bench, uint32 row, uint32 slotCount) noexcept {
    const ElementRange rows = bench.gpuScene.GroupRowsOf(row);
    for (uint32 slot = 0; slot < slotCount; ++slot) {
        const uint32 meshCards = bench.bench.radia.MeshCardsOf(row, slot);
        if (slot >= rows.count || meshCards == NoRadiaMeshCards ||
            bench.tables.Instances()[rows.first + slot] != meshCards) {
            return false;
        }
    }

    return true;
}

bool AddLine(TableBench& bench, uint32 row, uint32 slotCount, double y) noexcept {
    const RenderInstanceAdd add = GroupAddOf(row, TranslationOf(0.0, y));
    const RenderInstanceGroupUpdate update =
        AllSlots(GroupId(row), GroupValues(slotCount),
                 MakeLinePayload(bench.bench.allocator, slotCount, 20.0));
    return bench.bench.Apply(GroupChanges(update, &add)) && bench.Follow();
}

// 묶음의 GPU 행 구간이 옮겨지면 바뀌지 않은 인스턴스의 칸도 따라간다.
TEST(RadiaSceneTables_GroupsFollowTheMovedGpuRange) {
    TableBench bench(1024);
    REQUIRE(bench.bench.ready && AddLine(bench, 0, 64, 0.0) && AddLine(bench, 1, 2, 500.0));
    CHECK(AreGroupRowsLinked(bench, 0, 64) && AreGroupRowsLinked(bench, 1, 2));
    CHECK(MatchesFreshTables(bench));
    bench.MarkUploaded();
    const uint32 first = bench.gpuScene.GroupRowsOf(0).first;
    GroupUpdate grow(bench.bench.allocator, GroupId(0), GroupValues(65));
    grow.Spawn(64, GroupLocalAt(0.0, 300.0, 0.0));
    REQUIRE(bench.bench.Apply(GroupChanges(grow.View())) && bench.Follow());
    REQUIRE(bench.gpuScene.GroupRowsOf(0).first != first);
    CHECK(AreGroupRowsLinked(bench, 0, 65) && AreGroupRowsLinked(bench, 1, 2));
    CHECK(bench.tables.Instances()[first] == RadiaNoMeshCards);
    CHECK(MatchesFreshTables(bench));
}

// 구간을 늦게 받은 묶음은 받은 프레임에 모두 들어간다.
TEST(RadiaSceneTables_GroupsFollowLateGpuRanges) {
    TableBench bench(64);
    REQUIRE(bench.bench.ready && AddLine(bench, 0, 64, 0.0) && AddLine(bench, 1, 3, 500.0));
    REQUIRE(bench.gpuScene.GroupRowsOf(1).count == 0 &&
            bench.bench.radia.MeshCardsOf(1, 2) != NoRadiaMeshCards);
    CHECK(MatchesFreshTables(bench));
    const RenderInstanceId removed = InstanceId(0);
    SceneChangeList removal;
    removal.removes = Span<const RenderInstanceId>(&removed, 1);
    bench.MarkUploaded();
    REQUIRE(bench.bench.Apply(removal) && bench.Follow());
    for (uint32 step = 0; step < 8 && bench.gpuScene.GroupRowsOf(1).count == 0; ++step) {
        bench.MarkUploaded();
        REQUIRE(bench.bench.Apply() && bench.Follow());
    }

    CHECK(AreGroupRowsLinked(bench, 1, 3) && MatchesFreshTables(bench));
}

TEST(RadiaSceneTables_ChangesMatchFreshTables) {
    TableBench bench;
    bench.bench.settings.capturesPerFrame = 40;
    REQUIRE(bench.bench.ready);
    constexpr uint32 Instances = 24;
    bool alive[Instances] = {};
    uint32 generations[Instances] = {};
    uint32 state = 20261224;
    const auto next = [&](uint32 limit) noexcept {
        state = state * 1664525u + 1013904223u;
        return (state >> 8) % limit;
    };
    for (uint32 step = 0; step < 200; ++step) {
        const uint32 index = next(Instances);
        const Mat4d place = Mat4d::Scale(Vec3d::Splat(1.0 + next(4))) *
                            TranslationOf(100.0 * next(60), 100.0 * next(60));
        SceneChangeList changes;
        RenderInstanceAdd add = InstanceAddOf(index, place);
        RenderInstanceId id = InstanceId(index, generations[index]);
        RenderInstanceTransform transform;
        const uint32 action = next(4);
        if (!alive[index]) {
            id = InstanceId(index, ++generations[index]);
            add.id = id;
            changes.adds = Span<const RenderInstanceAdd>(&add, 1);
            alive[index] = true;
        } else if (action == 0) {
            changes.removes = Span<const RenderInstanceId>(&id, 1);
            alive[index] = false;
        } else if (action == 1) {
            transform.id = id;
            transform.localToWorld = place;
            transform.actorWorldPosition = place.GetTranslation();
            changes.transforms = Span<const RenderInstanceTransform>(&transform, 1);
        } else if (action == 2) {
            bench.bench.view.origin = Vec3d(100.0 * next(60), 100.0 * next(60), 200.0);
        }

        // 가끔 처음부터 다시 만든다.
        bench.bench.settings.atlasSize = (step / 50) % 2 == 0 ? 4096 : 1024;
        REQUIRE(bench.bench.Apply(changes) && bench.Follow());
        CHECK(MatchesFreshTables(bench));
        // 올리지 못한 프레임은 표시를 남긴다.
        if (next(4) != 0) {
            bench.MarkUploaded();
        }
    }

    CHECK(bench.bench.radia.PlacedCount() > 0);
}

TEST(RadiaSceneTables_RecoversFromAllocationFailure) {
    TableBench bench;
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0)),
                                      InstanceAddOf(1, TranslationOf(200.0))};
    REQUIRE(bench.bench.ready && bench.Add(adds));
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= 12; ++attempt) {
        test::NFailAllocator allocator(bench.bench.allocator);
        RadiaSceneTables tables(allocator);
        allocator.FailOnAttempt(attempt);
        const auto first = tables.Update(bench.bench.radia, bench.gpuScene);
        failures += first ? 0u : 1u;
        allocator.DisableFailure();
        REQUIRE(tables.Update(bench.bench.radia, bench.gpuScene));
        CHECK(tables.UploadsAll() && SameBytes(tables.Cards(), bench.tables.Cards()) &&
              SameBytes(tables.CardPages(), bench.tables.CardPages()) &&
              SameBytes(tables.Instances(), bench.tables.Instances()));
    }

    CHECK(failures >= 7);
}

TEST(RadiaCardPlacement_SelectsTheCards) {
    RadiaBench bench;
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0)),
                                      InstanceAddOf(1, TranslationOf(1000.0))};
    REQUIRE(bench.ready && bench.Add(adds));
    REQUIRE(bench.radia.PlacedCount() == 2);
    Array<uint32> cards(bench.allocator);
    RadiaPlacementSettings settings;
    REQUIRE(SelectRadiaPlacementCards(bench.radia, settings, Vec3d(), cards));
    CHECK(cards.Size() == 12);
    // 둘째 인스턴스의 경계는 950 cm에서 시작한다.
    settings.maxDistance = 949.0f;
    REQUIRE(SelectRadiaPlacementCards(bench.radia, settings, Vec3d(), cards));
    CHECK(cards.Size() == 6);
    settings.maxDistance = 951.0f;
    settings.direction = 3;
    REQUIRE(SelectRadiaPlacementCards(bench.radia, settings, Vec3d(), cards));
    REQUIRE(cards.Size() == 2);
    CHECK(bench.radia.Card(cards[0]).direction == 3 && bench.radia.Card(cards[1]).direction == 3);
    settings.card = 3;
    REQUIRE(SelectRadiaPlacementCards(bench.radia, settings, Vec3d(), cards));
    CHECK(cards.Size() == 2);
    settings.card = 2;
    REQUIRE(SelectRadiaPlacementCards(bench.radia, settings, Vec3d(), cards));
    CHECK(cards.IsEmpty());
}

} // namespace radia_scene_tables_tests_file
