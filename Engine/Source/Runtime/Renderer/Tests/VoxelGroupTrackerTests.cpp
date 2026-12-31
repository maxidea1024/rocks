#include "InstanceGroupBench.h"
#include "RendererTestInstances.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/VoxelGroupTracker.h>
#include <Renderer/VoxelRowTracker.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// VCT의 인스턴스 묶음 점유·바뀜 추적 시험이다(Docs/Design/Renderer 55.5절 RSI3a). 자리 순서가
// 공간과 무관한 묶음을 놓고, 페이지마다의 점유 수와 표시를 모든 인스턴스를 직접 세어 구한 값과
// 맞춘다. 건너뛴 프레임, 층, 창 이동, 빠지는 행, 움직임 문턱, 머티리얼 값, 페이지 목록, 할당 실패도
// 본다.
using namespace rocks;

namespace voxel_group_tracker_tests_file {

using render::RenderInstanceAdd;
using render::RenderInstanceFlagsUpdate;
using render::RenderInstanceTransform;
using render::SceneChangeList;
using render::VisibleInstances;
using render::VoxelBounds;
using render::VoxelGroupTracker;
using renderer_test::AllSlots;
using renderer_test::GroupBench;
using renderer_test::GroupId;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::GroupValues;
using renderer_test::MakeLinePayload;

namespace {

// 자리 130개다: chunk 셋(자리 64, 64, 2개)이다.
constexpr uint32 Slots = 130;
constexpr uint32 CustomFloats = 1;
// 자리 s는 X = Place(s) × Step에 있다. Stride와 130은 서로소라 자리마다 곳이 다르고, 이웃한 자리는
// 서로 멀다.
constexpr double Step = 160.0;
constexpr uint32 Stride = 37;
// 페이지 한 변이다(voxel 50 cm × 16).
constexpr double PageSize = 800.0;
constexpr int32 PagesPerAxis = 32;
// 페이지 -3..28이 창에 든다. 모든 자리(X 0..20640)가 창 안이다.
const Vec3d Camera(13.0 * PageSize + 1.0, 1.0, 1.0);
constexpr int32 CameraPage = 13;
// GroupBench 메시 상자다(중심 (1, 2, 3), 반 크기 (10, 20, 30)).
constexpr double MeshMin[3] = {-9.0, -18.0, -27.0};
constexpr double MeshMax[3] = {11.0, 22.0, 33.0};

double PlaceOf(uint32 slot) noexcept {
    return static_cast<double>(slot * Stride % Slots) * Step;
}

render::VoxelConeTracingSettings TrackerSettings() noexcept {
    render::VoxelConeTracingSettings settings;
    settings.levels = 1;
    settings.pagesPerAxis = static_cast<uint32>(PagesPerAxis);
    settings.minVoxelSize = 50.0f;
    return settings;
}

// 인스턴스 위치의 목록이다.
struct Places {
    explicit Places(Allocator& allocator) noexcept : positions(allocator) {
    }

    void Add(const Vec3d& position) noexcept {
        GroupUpdate::Push(positions, position);
    }

    void AddSlot(uint32 slot) noexcept {
        Add(Vec3d(PlaceOf(slot), 0.0, 0.0));
    }

    void AddEverySlot(const Vec3d& offset = Vec3d()) noexcept {
        for (uint32 slot = 0; slot < Slots; ++slot) {
            Add(Vec3d(PlaceOf(slot), 0.0, 0.0) + offset);
        }
    }

    // 창의 최소 페이지가 cameraPage − 16일 때 창 안 칸 (x, y, z)에 닿는 인스턴스 수다.
    uint32 Touching(int32 cameraPage, int32 x, int32 y, int32 z) const noexcept {
        const int32 page[3] = {cameraPage - PagesPerAxis / 2 + x, y - PagesPerAxis / 2,
                               z - PagesPerAxis / 2};
        uint32 count = 0;
        for (const Vec3d& position : positions) {
            const double at[3] = {position.x, position.y, position.z};
            bool touches = true;
            for (int32 axis = 0; axis < 3; ++axis) {
                const double low = page[axis] * PageSize;
                touches = touches && at[axis] + MeshMax[axis] >= low &&
                          at[axis] + MeshMin[axis] < low + PageSize;
            }

            count += touches ? 1u : 0u;
        }

        return count;
    }

    Array<Vec3d> positions;
};

struct TrackerScene : GroupBench {
    TrackerScene() noexcept : tracker(allocator) {
        ready = ready && tracker.Configure(TrackerSettings()).IsOk();
    }

    static SharedPtr<render::RenderInstancePayload> ShuffledPayload(Allocator& allocator,
                                                                    uint32 slotCount) noexcept {
        auto payload = MakeLinePayload(allocator, slotCount, 0.0, CustomFloats);
        for (uint32 slot = 0; slot < slotCount; ++slot) {
            payload->transforms[slot] = GroupLocalAt(PlaceOf(slot), 0.0, 0.0);
        }

        return payload;
    }

    // 행 0에 묶음을 넣는다.
    bool Fill(uint32 flags = render::RenderInstanceVisible) noexcept {
        RenderInstanceAdd add{GroupId(0), Desc(Mat4d::Identity())};
        add.desc.flags = flags;
        const render::RenderInstanceGroupUpdate update = AllSlots(
            GroupId(0), GroupValues(Slots, CustomFloats), ShuffledPayload(allocator, Slots));
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        changes.instanceGroupUpdates = Span<const render::RenderInstanceGroupUpdate>(&update, 1);
        return Apply(changes);
    }

    bool MoveSlot(uint32 slot, double x) noexcept {
        GroupUpdate update(allocator, GroupId(0), GroupValues(Slots, CustomFloats));
        update.Place(slot, GroupLocalAt(x, 0.0, 0.0));
        return ApplyUpdate(update.View());
    }

    bool MovePrimitive(const Vec3d& position) noexcept {
        const RenderInstanceTransform moved{GroupId(0), Mat4d::Translation(position), position,
                                            false};
        SceneChangeList changes;
        changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
        return Apply(changes);
    }

    bool SetFlags(uint32 flags) noexcept {
        const RenderInstanceFlagsUpdate update{GroupId(0), flags};
        SceneChangeList changes;
        changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
        return Apply(changes);
    }

    bool Idle() noexcept {
        return Apply(SceneChangeList{});
    }

    bool Track(const Vec3d& camera = Camera, const render::RenderMaterialTable* table = nullptr,
               Span<const uint32> excluded = {}) noexcept {
        return tracker.Update(scene, camera, table, excluded).IsOk();
    }

    // movable 층의 점유 수가 live와 같고, 표시가 dirty와 stale이 닿는 페이지와 같은가다.
    bool Matches(const Places& live, const Places& dirty, const Places& stale, bool movable = false,
                 int32 cameraPage = CameraPage) const noexcept {
        const Span<const uint32> pages = tracker.Pages(movable);
        const Span<const uint8> marks = tracker.Marks(movable);
        const usize total = usize{PagesPerAxis} * PagesPerAxis * PagesPerAxis;
        if (pages.Size() != total || marks.Size() != total) {
            return false;
        }

        // 모든 인스턴스가 Y와 Z의 페이지 -1과 0 언저리에 있다. 그 둘레만 직접 세고, 나머지는 비어
        // 있어야 한다.
        constexpr int32 Near = 2;
        usize index = 0;
        for (int32 z = 0; z < PagesPerAxis; ++z) {
            for (int32 y = 0; y < PagesPerAxis; ++y) {
                for (int32 x = 0; x < PagesPerAxis; ++x, ++index) {
                    uint32 count = 0;
                    uint8 mark = 0;
                    if (math::Abs(y - PagesPerAxis / 2) <= Near &&
                        math::Abs(z - PagesPerAxis / 2) <= Near) {
                        count = live.Touching(cameraPage, x, y, z);
                        mark = static_cast<uint8>(
                            (dirty.Touching(cameraPage, x, y, z) != 0 ? render::VoxelPageMarkDirty
                                                                      : 0) |
                            (stale.Touching(cameraPage, x, y, z) != 0 ? render::VoxelPageMarkStale
                                                                      : 0));
                    }

                    if (pages[index] != count || marks[index] != mark) {
                        return false;
                    }
                }
            }
        }

        return true;
    }

    VoxelGroupTracker tracker;
};

} // namespace

// 묶음은 인스턴스가 닿는 페이지만 점유하고, 바뀐 자리의 페이지만 다시 만든다.
TEST(VoxelGroup_TracksInstancesOfAGroup) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill() && bench.Track());
    const Places none(bench.allocator);
    Places live(bench.allocator);
    live.AddEverySlot();
    CHECK(bench.Matches(live, live, none));

    REQUIRE(bench.Idle() && bench.Track());
    CHECK(bench.Matches(live, none, none));

    // 자리 127만 옮긴다. 같은 chunk의 다른 자리는 표시하지 않는다.
    constexpr double Moved = 5.0 * Step + 40.0;
    REQUIRE(bench.MoveSlot(127, Moved) && bench.Track());
    Places touched(bench.allocator);
    touched.AddSlot(127);
    touched.Add(Vec3d(Moved, 0.0, 0.0));
    live.positions[127] = Vec3d(Moved, 0.0, 0.0);
    CHECK(bench.Matches(live, touched, none));

    // 다음 프레임은 이전 행렬만 맞춘다. 그림은 그대로다.
    REQUIRE(bench.Idle() && bench.Track());
    CHECK(bench.Matches(live, none, none));

    // custom data만 바뀌면 모양은 그대로다.
    GroupUpdate custom(bench.allocator, GroupId(0), GroupValues(Slots, CustomFloats));
    const float value[CustomFloats] = {-3.0f};
    custom.Custom(5, value);
    REQUIRE(bench.ApplyUpdate(custom.View()) && bench.Track());
    Places painted(bench.allocator);
    painted.AddSlot(5);
    CHECK(bench.Matches(live, none, painted));

    // chunk 2를 비우면 점유에서 빠지고 옛 페이지만 다시 만든다.
    GroupUpdate emptied(bench.allocator, GroupId(0), GroupValues(Slots, CustomFloats));
    GroupUpdate::Push(emptied.emptied, 128u);
    GroupUpdate::Push(emptied.emptied, 129u);
    REQUIRE(bench.ApplyUpdate(emptied.View()) && bench.Track());
    Places gone(bench.allocator);
    gone.AddSlot(128);
    gone.AddSlot(129);
    REQUIRE(live.positions.TryResize(128));
    CHECK(bench.Matches(live, gone, none));

    // 모든 자리를 다시 보내 자리 70개로 줄인다. chunk 2와 chunk 1의 끝이 빠진다. chunk 1은 어느
    // 자리가 바뀌었는지 모르므로 남은 자리도 다시 만든다.
    constexpr uint32 Fewer = 70;
    REQUIRE(bench.ApplyUpdate(AllSlots(GroupId(0), GroupValues(Fewer, CustomFloats),
                                       TrackerScene::ShuffledPayload(bench.allocator, Fewer))) &&
            bench.Track());
    Places dropped(bench.allocator);
    for (uint32 slot = render::InstanceChunkSlots; slot < 128; ++slot) {
        dropped.Add(live.positions[slot]);
    }

    REQUIRE(live.positions.TryResize(Fewer));
    // chunk 0의 custom data는 자리 5가 처음 값으로 돌아온다. 역시 어느 자리인지 모른다.
    Places repainted(bench.allocator);
    for (uint32 slot = 0; slot < render::InstanceChunkSlots; ++slot) {
        repainted.AddSlot(slot);
    }

    CHECK(bench.Matches(live, dropped, repainted));
}

// primitive가 움직이면 모든 인스턴스의 옛 페이지와 새 페이지다.
TEST(VoxelGroup_PrimitiveMoveTakesEveryInstance) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill() && bench.Track());
    const Vec3d offset(PageSize * 1.5, 0.0, 790.0);
    REQUIRE(bench.MovePrimitive(offset) && bench.Track());
    const Places none(bench.allocator);
    Places live(bench.allocator);
    live.AddEverySlot(offset);
    Places dirty(bench.allocator);
    dirty.AddEverySlot(offset);
    dirty.AddEverySlot();
    CHECK(bench.Matches(live, dirty, none));
    REQUIRE(bench.Idle() && bench.Track());
    CHECK(bench.Matches(live, none, none));
}

// 보지 않은 프레임의 변화도 다음 Update가 함께 낸다. 그때는 바뀐 chunk의 모든 자리가 대상이다.
TEST(VoxelGroup_CatchesUpAfterSkippedFrames) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill() && bench.Track());
    REQUIRE(bench.MoveSlot(3, 40.0) && bench.MoveSlot(129, 90.0) && bench.Idle());
    REQUIRE(bench.Track());
    const Places none(bench.allocator);
    Places live(bench.allocator);
    live.AddEverySlot();
    live.positions[3] = Vec3d(40.0, 0.0, 0.0);
    live.positions[129] = Vec3d(90.0, 0.0, 0.0);
    Places dirty(bench.allocator);
    for (uint32 slot = 0; slot < render::InstanceChunkSlots; ++slot) {
        dirty.AddSlot(slot);
    }

    dirty.AddSlot(128);
    dirty.AddSlot(129);
    dirty.Add(live.positions[3]);
    dirty.Add(live.positions[129]);
    CHECK(bench.Matches(live, dirty, none));

    // 같은 프레임을 다시 보면 바뀐 것이 없다.
    REQUIRE(bench.Track());
    CHECK(bench.Matches(live, none, none));

    // 움직였다가 제자리로 돌아온 것은 바뀐 것이 아니다.
    REQUIRE(bench.MoveSlot(70, 1.0) && bench.MoveSlot(70, PlaceOf(70)) && bench.Track());
    CHECK(bench.Matches(live, none, none));
}

// 창이 움직이면 그 단계의 수를 다시 세고, 바뀐 자리의 표시는 그대로 남긴다.
TEST(VoxelGroup_CountsAgainWhenTheWindowMoves) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill() && bench.Track());
    const Places none(bench.allocator);
    Places live(bench.allocator);
    live.AddEverySlot();
    CHECK(bench.Matches(live, live, none));

    // 앞쪽 자리들이 창 밖이 된다.
    constexpr int32 Shift = 9;
    const Vec3d camera = Camera + Vec3d(Shift * PageSize, 0.0, 0.0);
    REQUIRE(bench.Track(camera));
    CHECK(bench.Matches(live, none, none, false, CameraPage + Shift));

    // 창이 돌아오는 프레임에 자리 하나도 움직인다.
    REQUIRE(bench.MoveSlot(64, 12345.0) && bench.Track());
    Places dirty(bench.allocator);
    dirty.AddSlot(64);
    dirty.Add(Vec3d(12345.0, 0.0, 0.0));
    live.positions[64] = Vec3d(12345.0, 0.0, 0.0);
    CHECK(bench.Matches(live, dirty, none));

    // 아주 먼 자리는 창에 없을 뿐이다.
    REQUIRE(bench.MoveSlot(64, 1.0e30) && bench.Track());
    Places left(bench.allocator);
    left.Add(live.positions[64]);
    live.positions[64] = Vec3d(1.0e30, 0.0, 0.0);
    CHECK(bench.Matches(live, left, none));
    REQUIRE(bench.Track(camera) && bench.Track());
    CHECK(bench.Matches(live, none, none));
}

// 동적 층으로 옮기면 옛 페이지는 정적 층, 새 페이지는 동적 층이다. 간접 조명에서 뺀 묶음과
// 낱개 행(VoxelRowTracker가 맡는다)은 넣지 않는다.
TEST(VoxelGroup_FlagsPickTheLayer) {
    constexpr uint32 Visible = render::RenderInstanceVisible;
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill() && bench.Track());
    const Places none(bench.allocator);
    Places every(bench.allocator);
    every.AddEverySlot();
    REQUIRE(bench.SetFlags(Visible | render::RenderInstanceMovable) && bench.Track());
    CHECK(bench.Matches(none, every, none, false) && bench.Matches(every, every, none, true));

    const uint32 excluded[] = {0u, Visible | render::RenderInstanceNoDistanceField,
                               Visible | render::RenderInstanceNoDynamicIndirect,
                               Visible | render::RenderInstancePolyteOnly};
    for (const uint32 flags : excluded) {
        REQUIRE(bench.SetFlags(Visible) && bench.Track());
        CHECK(bench.Matches(every, every, none));
        REQUIRE(bench.SetFlags(flags) && bench.Track());
        CHECK(bench.Matches(none, every, none));
    }

    const RenderInstanceAdd single{
        GroupId(1), bench.Desc(Mat4d::Identity(), render::RenderInstanceKind::StaticMesh)};
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&single, 1);
    REQUIRE(bench.Apply(changes) && bench.Track());
    CHECK(bench.Matches(none, none, none));
    CHECK(!bench.tracker.IsTracked(0) && !bench.tracker.IsTracked(1));
    CHECK(!VoxelGroupTracker::IsVoxelizedGroup(bench.scene, 1));

    // 묶음을 지우면 남는 것이 없다.
    REQUIRE(bench.SetFlags(Visible) && bench.Track());
    const render::RenderInstanceId removed[] = {GroupId(0)};
    SceneChangeList removes;
    removes.removes = removed;
    REQUIRE(bench.Apply(removes) && bench.Track());
    CHECK(bench.Matches(none, every, none));
}

// 간접 메시만 바뀌어도 묶음 전체를 다시 만들고, 그리는 메시만 바뀌면 그대로다(53.14.7절).
TEST(VoxelGroup_FollowsTheIndirectMesh) {
    TrackerScene bench;
    constexpr render::RenderMeshId Coarse{SlotHandle{5, 1}};
    constexpr render::RenderMeshId OtherLod{SlotHandle{6, 1}};
    REQUIRE(bench.ready && bench.meshes.Add(Coarse, bench.mesh) &&
            bench.meshes.Add(OtherLod, bench.mesh) && bench.Fill() && bench.Track());
    const Places none(bench.allocator);
    Places every(bench.allocator);
    every.AddEverySlot();
    const RenderInstanceAdd values{GroupId(0), bench.Desc(Mat4d::Identity())};
    const render::RenderInstanceIndirectMesh indirect{
        GroupId(0), Coarse, values.desc.sectionMaterials, {}};
    SceneChangeList changes;
    changes.indirectMeshes = Span<const render::RenderInstanceIndirectMesh>(&indirect, 1);
    REQUIRE(bench.Apply(changes) && bench.Track());
    CHECK(bench.Matches(every, every, none));

    render::RenderInstanceMeshUpdate update;
    update.id = GroupId(0);
    update.mesh = OtherLod;
    update.sectionMaterials = values.desc.sectionMaterials;
    update.flags = bench.scene.Flags(0);
    changes = {};
    changes.meshUpdates = Span<const render::RenderInstanceMeshUpdate>(&update, 1);
    REQUIRE(bench.Apply(changes) && bench.Track());
    CHECK(bench.scene.Mesh(0) == OtherLod && bench.scene.IndirectMesh(0) == Coarse);
    CHECK(bench.Matches(every, none, none));
}

// GPU 행을 늦게 받은 묶음은 재질만 다시 만들게 표시한다. 넣지 않은 행은 아무것도 하지 않는다.
TEST(VoxelGroup_MarksRowsStale) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill() && bench.Track() && bench.Idle() && bench.Track());
    const Places none(bench.allocator);
    Places every(bench.allocator);
    every.AddEverySlot();
    bench.tracker.MarkRowStale(7);
    CHECK(bench.Matches(every, none, none));
    bench.tracker.MarkRowStale(0);
    CHECK(bench.Matches(every, none, every));
    REQUIRE(bench.Track());
    CHECK(bench.Matches(every, none, none));
}

// 가장 세밀한 voxel의 1/4(12.5 cm)을 넘기 전의 움직임은 넣지 않는다. 조금씩 움직여도 쌓인 거리로
// 잰다.
TEST(VoxelGroup_SmallMovesWait) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill() && bench.Track());
    const Places none(bench.allocator);
    Places live(bench.allocator);
    live.AddEverySlot();
    for (const double x : {5.0, 10.0}) {
        REQUIRE(bench.MovePrimitive(Vec3d(x, 0.0, 0.0)) && bench.Track());
        CHECK(bench.Matches(live, none, none));
    }

    const Vec3d offset(15.0, 0.0, 0.0);
    REQUIRE(bench.MovePrimitive(offset) && bench.Track());
    Places dirty(bench.allocator);
    dirty.AddEverySlot();
    dirty.AddEverySlot(offset);
    Places moved(bench.allocator);
    moved.AddEverySlot(offset);
    CHECK(bench.Matches(moved, dirty, none));
}

// 너무 빨라 뺀 묶음은 지워진 것과 같고, 다시 넣으면 새로 들어온 것과 같다.
TEST(VoxelGroup_ExcludedRowsLeave) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill() && bench.Track());
    const Places none(bench.allocator);
    Places every(bench.allocator);
    every.AddEverySlot();
    const uint32 excluded[] = {0};
    REQUIRE(bench.Idle() && bench.Track(Camera, nullptr, excluded));
    CHECK(bench.Matches(none, every, none) && !bench.tracker.IsTracked(0));
    REQUIRE(bench.Idle() && bench.Track(Camera, nullptr, excluded));
    CHECK(bench.Matches(none, none, none));
    REQUIRE(bench.Idle() && bench.Track());
    CHECK(bench.Matches(every, every, none) && bench.tracker.IsTracked(0));
}

// 머티리얼 값이 바뀌면 재질만 다시 만든다. 프레임마다 바뀌면 VoxelRowMaterialInterval 갱신에 한
// 번이고, 그사이의 마지막 값을 놓치지 않는다. 재질을 voxel화하지 않으면 보지 않는다.
TEST(VoxelGroup_MaterialChangesAreRateLimited) {
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.usesTexture = true;
    const renderer_test::TestMaterial material(allocator, options);
    TrackerScene bench;
    REQUIRE(bench.ready && material.ready);
    const render::RenderMaterialId id{SlotHandle{1, 1}};
    REQUIRE(bench.materials.table.Add(id, material.Desc()));
    RenderInstanceAdd add{GroupId(0), bench.Desc(Mat4d::Identity())};
    add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&id, 1);
    const render::RenderInstanceGroupUpdate update =
        AllSlots(GroupId(0), GroupValues(1), MakeLinePayload(bench.allocator, 1, 0.0));
    REQUIRE(bench.Apply(renderer_test::GroupChanges(update, &add)));
    const render::RenderMaterialTable* const table = &bench.materials.table;
    REQUIRE(bench.Track(Camera, table));
    const Places none(bench.allocator);
    Places live(bench.allocator);
    live.Add(Vec3d());
    CHECK(bench.Matches(live, live, none));

    render::RenderMaterialUpdate changed;
    changed.id = id;
    changed.textures = material.textures.View();
    changed.textureExtents = material.textureExtents.View();
    const auto repaint = [&]() noexcept {
        ++changed.textureContentRevision;
        return bench.materials.table.Update(changed).IsOk() && bench.Idle();
    };
    // 첫 변경은 기다리지 않는다.
    REQUIRE(repaint() && bench.Track(Camera, table));
    CHECK(bench.Matches(live, none, live));
    for (uint32 frame = 1; frame < render::VoxelRowMaterialInterval; ++frame) {
        REQUIRE((frame > 3 ? bench.Idle() : repaint()) && bench.Track(Camera, table));
        CHECK(bench.Matches(live, none, none));
    }

    REQUIRE(bench.Idle() && bench.Track(Camera, table));
    CHECK(bench.Matches(live, none, live));
    REQUIRE(bench.Idle() && bench.Track(Camera, table));
    CHECK(bench.Matches(live, none, none));
}

// 최대 WPO 변위만큼 상자를 넓힌다.
TEST(VoxelGroup_PadsByWorldOffset) {
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.usesWpo = true;
    options.maxWorldPositionOffset = 300.0f;
    const renderer_test::TestMaterial material(allocator, options);
    TrackerScene bench;
    REQUIRE(bench.ready && material.ready);
    const render::RenderMaterialId id{SlotHandle{1, 1}};
    REQUIRE(bench.materials.table.Add(id, material.Desc()));
    const Vec3d place(4000.0 + 200.0, 200.0, 200.0);
    RenderInstanceAdd add{GroupId(0), bench.Desc(Mat4d::Translation(place))};
    add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&id, 1);
    const render::RenderInstanceGroupUpdate update =
        AllSlots(GroupId(0), GroupValues(1), MakeLinePayload(bench.allocator, 1, 0.0));
    REQUIRE(bench.Apply(renderer_test::GroupChanges(update, &add)) && bench.Track());
    // 여유가 없으면 페이지 하나다. 300 cm를 더하면 축마다 둘이다.
    REQUIRE(bench.scene.WorldOffsetExtent(0) == 300.0f);
    uint32 occupied = 0;
    for (const uint32 count : bench.tracker.Pages(false)) {
        occupied += count;
    }

    CHECK(occupied == 8);
}

// 페이지 목록은 상자가 닿는 자리만 갖고, 그 목록으로 만든 묶음은 그 인스턴스만 그린다.
TEST(VoxelGroup_PageTakesOverlappingInstances) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill());
    // 행 1은 X 8800에 인스턴스 하나를 둔 동적 묶음이다.
    RenderInstanceAdd movable{GroupId(1), bench.Desc(Mat4d::Translation(Vec3d(8800.0, 0.0, 0.0)))};
    movable.desc.flags |= render::RenderInstanceMovable;
    const render::RenderInstanceGroupUpdate one =
        AllSlots(GroupId(1), GroupValues(1), MakeLinePayload(bench.allocator, 1, 0.0));
    REQUIRE(bench.Apply(renderer_test::GroupChanges(one, &movable)) && bench.Track());

    Array<uint32> rows(bench.allocator);
    VisibleInstances instances(bench.allocator);
    // X 8800..9600에 닿는 곳은 55..60이고, 그 자리는 chunk 셋에 흩어져 있다.
    const VoxelBounds page{Vec3d(8800.0, 0.0, 0.0), Vec3d(9600.0, 800.0, 800.0)};
    uint64 expected[3] = {};
    uint32 expectedCount = 0;
    for (uint32 slot = 0; slot < Slots; ++slot) {
        if (PlaceOf(slot) + MeshMax[0] >= page.min.x && PlaceOf(slot) + MeshMin[0] <= page.max.x) {
            expected[slot / render::InstanceChunkSlots] |= uint64{1}
                                                           << (slot % render::InstanceChunkSlots);
            ++expectedCount;
        }
    }

    REQUIRE(expectedCount == 6 && expected[0] != 0 && expected[1] != 0 && expected[2] != 0);
    REQUIRE(bench.tracker.AppendPageRows(page, false, rows, instances));
    REQUIRE(rows.Size() == 1 && rows[0] == 0);
    REQUIRE(instances.groups.Size() == 1 && instances.groups[0].row == 0);
    uint32 previous = 0;
    uint32 firstInstance = 0;
    for (const render::VisibleInstanceChunk& chunk : instances.chunks) {
        CHECK(chunk.slots != 0 && chunk.slots == expected[chunk.chunk]);
        CHECK(chunk.firstInstance == firstInstance);
        CHECK(&chunk == instances.chunks.Data() || chunk.chunk > previous);
        previous = chunk.chunk;
        // 후보 번호는 점유한 자리로 센다.
        firstInstance += chunk.chunk == 2 ? 2u : render::InstanceChunkSlots;
        expected[chunk.chunk] = 0;
    }

    CHECK((expected[0] | expected[1] | expected[2]) == 0);
    CHECK(instances.groups[0].instanceCount == firstInstance);
    Array<uint32> indices(bench.allocator);
    Array<render::InstanceBatch> batches(bench.allocator);
    auto undrawn = render::AppendInstanceBatches(
        bench.scene, bench.gpu, render::DrawRows(rows.View(), &instances),
        render::MeshPass::BasePass, 1024, bench.allocator, indices, batches);
    REQUIRE(undrawn && undrawn.Value() == 0);
    CHECK(indices.Size() == expectedCount);

    // 자리 사이의 빈틈에는 행이 없다. 묶음과 chunk의 합친 상자 안이다.
    rows.Clear();
    instances.Clear();
    const VoxelBounds gap{Vec3d(8820.0, 0.0, 0.0), Vec3d(8940.0, 20.0, 20.0)};
    REQUIRE(bench.tracker.AppendPageRows(gap, false, rows, instances));
    CHECK(rows.IsEmpty() && instances.groups.IsEmpty() && instances.chunks.IsEmpty());

    REQUIRE(bench.tracker.AppendPageRows(page, true, rows, instances));
    CHECK(rows.Size() == 1 && rows[0] == 1);
    CHECK(instances.groups.Size() == 1 && instances.groups[0].instanceCount == 1);
}

// 할당이 실패하면 기억이 비고, 다음 Update가 모든 묶음의 페이지를 다시 만들게 한다.
TEST(VoxelGroup_FailedUpdateStartsOver) {
    TrackerScene bench;
    REQUIRE(bench.ready && bench.Fill());
    const Places none(bench.allocator);
    Places live(bench.allocator);
    live.AddEverySlot();
    bool finished = false;
    for (uint32 attempt = 1; attempt <= 64 && !finished; ++attempt) {
        test::NFailAllocator failing(bench.allocator);
        VoxelGroupTracker tracker(failing);
        REQUIRE(tracker.Configure(TrackerSettings()));
        failing.FailOnAttempt(attempt);
        finished = tracker.Update(bench.scene, Camera, nullptr, {}).IsOk();
        failing.DisableFailure();
        if (!finished) {
            uint32 occupied = 0;
            for (const uint32 count : tracker.Pages(false)) {
                occupied += count;
            }

            CHECK(occupied == 0);
            REQUIRE(tracker.Update(bench.scene, Camera, nullptr, {}));
        }

        uint32 occupied = 0;
        for (const uint32 count : tracker.Pages(false)) {
            occupied += count;
        }

        // 인스턴스마다 Y·Z 페이지 넷에 닿고, X 경계에 걸친 자리는 그 두 배다.
        CHECK(occupied >= Slots * 4);
    }

    CHECK(finished);
}

} // namespace voxel_group_tracker_tests_file
