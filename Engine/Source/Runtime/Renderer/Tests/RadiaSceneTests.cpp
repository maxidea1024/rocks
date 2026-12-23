#include "MeshDistanceFieldTestData.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderData/RenderMeshCards.h>
#include <Renderer/RadiaMeshCardTable.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererRadia.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// Radia 장면 시험이다(Docs/Design/Renderer 37.5f절 5): 넣는 조건, 거리에 따른 놓기·빼기와 해상도,
// 카드의 world 값, 변경, 다시 만들기, 렌더러의 켜고 끄기.
using namespace rocks;
using namespace rocks::render;

namespace radia_scene_tests_file {

using renderer_test::BoxMesh;
using renderer_test::BoxMeshId;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using renderer_test::TranslationOf;

constexpr RenderSceneId Scene{12, 1, 0};

// 정육면체의 면마다 카드 하나를 둔다. 카드 두께는 반 크기의 5분의 1이다.
struct BoxCards {
    explicit BoxCards(float extent) noexcept {
        for (uint32 direction = 0; direction < RenderMeshCardDirections; ++direction) {
            const float side = (direction & 1u) != 0 ? 0.9f * extent : -0.9f * extent;
            RenderMeshCard& card = cards[direction];
            card.center = direction / 2 == 0   ? Vec3(side, 0.0f, 0.0f)
                          : direction / 2 == 1 ? Vec3(0.0f, side, 0.0f)
                                               : Vec3(0.0f, 0.0f, side);
            card.halfExtent = Vec3(extent, extent, 0.1f * extent);
            card.direction = direction;
        }

        desc.boundsMin = Vec3(-extent, -extent, -extent);
        desc.boundsMax = Vec3(extent, extent, extent);
        desc.cards = cards;
    }

    BoxCards(const BoxCards&) = delete;
    BoxCards& operator=(const BoxCards&) = delete;

    RenderMeshCard cards[RenderMeshCardDirections];
    RenderMeshCardsDesc desc;
};

// 반 크기 50 cm 정육면체 메시 0(카드 있음)과 1(카드 없음)이 있는 장면이다. view 하나가 원점에 있다.
struct Bench {
    Bench() noexcept
        : mesh(50.0), cards(50.0f), meshes(allocator), materials(allocator),
          scene(allocator, Scene), table(allocator), radia(allocator) {
        view.maxDistance = 20000.0;
        // 오래된 페이지를 다시 찍는 일은 따로 시험한다.
        settings.refreshFraction = 0.0f;
        ready = materials.ready && meshes.Add(BoxMeshId(), mesh.desc).IsOk() &&
                meshes.Add(BoxMeshId(1), mesh.desc).IsOk() && table.Track(0, cards.desc).IsOk();
    }

    ~Bench() {
        scene.Clear(meshes, materials);
    }

    bool ApplyScene(const SceneChangeList& changes = {}) noexcept {
        ++frame;
        const bool applied = scene.ApplyInstanceChanges(changes, meshes, materials, frame).IsOk();
        scene.RebuildRowsUsing(materials.table.Changed(), materials, frame);
        materials.table.ClearChanged();
        return applied;
    }

    RadiaSceneInput Input() const noexcept {
        RadiaSceneInput input;
        input.views = hasView ? Span<const RadiaSceneView>(&view, 1) : Span<const RadiaSceneView>();
        input.settings = settings;
        input.resolution = resolution;
        input.frame = frame;
        return input;
    }

    bool Apply(const SceneChangeList& changes = {}) noexcept {
        return ApplyScene(changes) && radia.Update(scene, table, Input()).IsOk();
    }

    bool Add(Span<const RenderInstanceAdd> adds) noexcept {
        SceneChangeList changes;
        changes.adds = adds;
        return Apply(changes);
    }

    bool Add(const RenderInstanceAdd& add) noexcept {
        return Add(Span<const RenderInstanceAdd>(&add, 1));
    }

    bool Move(uint32 index, const Mat4d& localToWorld) noexcept {
        RenderInstanceTransform transform;
        transform.id = InstanceId(index);
        transform.localToWorld = localToWorld;
        transform.actorWorldPosition = localToWorld.GetTranslation();
        SceneChangeList changes;
        changes.transforms = Span<const RenderInstanceTransform>(&transform, 1);
        return Apply(changes);
    }

    bool SetFlags(uint32 index, uint32 flags) noexcept {
        const RenderInstanceFlagsUpdate update{InstanceId(index), flags};
        SceneChangeList changes;
        changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
        return Apply(changes);
    }

    // 요청한 단계가 모두 받아들여질 때까지 진행한다.
    bool Settle() noexcept {
        for (uint32 step = 0; step < 64; ++step) {
            if (!Apply()) {
                return false;
            }

            if (radia.SurfaceCache().Captures().IsEmpty()) {
                return true;
            }
        }

        return false;
    }

    // 행의 direction쪽 카드의 단계다(카드가 없으면 0).
    uint32 LevelOf(uint32 row, uint32 direction) const noexcept {
        const uint32 index = radia.MeshCardsOf(row);
        if (index == NoRadiaMeshCards) {
            return 0;
        }

        const RadiaMeshCards& owner = radia.MeshCards(index);
        for (uint32 card = owner.firstCard; card < owner.firstCard + owner.cardCount; ++card) {
            if (radia.Card(card).direction == direction) {
                return radia.SurfaceCache().BaseLevel(card);
            }
        }

        return 0;
    }

    SystemAllocator allocator;
    BoxMesh mesh;
    BoxCards cards;
    RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    RenderScene scene;
    RadiaMeshCardTable table;
    RadiaScene radia;
    RadiaSceneView view;
    RadiaSettings settings;
    float resolution = 1.0f;
    uint64 frame = 0;
    bool hasView = true;
    bool ready = false;
};

TEST(RadiaScene_IncludesContributingRows) {
    struct Case {
        uint32 flags;
        double scale;
        bool included;
    };
    // 배율 0.09는 앞면이 9 cm(81 cm² ≤ 100 cm²)이고 0.04는 4 cm(16 cm² ≤ 20 cm²)다.
    const Case cases[] = {
        {PlainInstanceFlags, 1.0, true},
        {RenderInstanceVisible, 1.0, true},
        {RenderInstanceCastShadow, 1.0, false},
        {0, 1.0, false},
        {PlainInstanceFlags | RenderInstanceNoDynamicIndirect, 1.0, false},
        {PlainInstanceFlags | RenderInstanceNoDistanceField, 1.0, false},
        {RenderInstanceIndirectWhileHidden, 1.0, true},
        {RenderInstanceIndirectWhileHidden | RenderInstanceNoDynamicIndirect, 1.0, false},
        {PlainInstanceFlags, 0.11, true},
        {PlainInstanceFlags, 0.09, false},
        {PlainInstanceFlags | RenderInstanceEmissiveLightSource, 0.09, true},
        {PlainInstanceFlags | RenderInstanceEmissiveLightSource, 0.04, false}};
    Bench bench;
    REQUIRE(bench.ready);
    Array<RenderInstanceAdd> adds(bench.allocator);
    uint32 row = 0;
    uint32 included = 0;
    for (const Case& entry : cases) {
        REQUIRE(adds.TryPushBack(InstanceAddOf(
            row, Mat4d::Scale(Vec3d::Splat(entry.scale)) * TranslationOf(row * 5.0), entry.flags)));
        included += entry.included ? 1u : 0u;
        ++row;
    }

    // 카드가 없는 메시다.
    REQUIRE(
        adds.TryPushBack(InstanceAddOf(row, TranslationOf(0.0), PlainInstanceFlags, BoxMeshId(1))));
    REQUIRE(bench.Add(adds.View()));
    CHECK(bench.radia.CandidateCount() == included && bench.radia.PlacedCount() == included);
    for (uint32 index = 0; index < row; ++index) {
        CHECK((bench.radia.MeshCardsOf(index) != NoRadiaMeshCards) == cases[index].included);
    }

    CHECK(bench.radia.MeshCardsOf(row) == NoRadiaMeshCards);

    // 플래그가 바뀌면 다시 본다. 발광 광원이 아니게 되면 작은 메시가 빠진다.
    REQUIRE(bench.SetFlags(10, PlainInstanceFlags));
    CHECK(bench.radia.MeshCardsOf(10) == NoRadiaMeshCards);
    REQUIRE(bench.SetFlags(3, PlainInstanceFlags));
    CHECK(bench.radia.MeshCardsOf(3) != NoRadiaMeshCards);
    CHECK(bench.radia.CandidateCount() == included);
}

// 카드 해상도 = 100 × 반 크기 ÷ 거리(반 크기 × 0.2 이하)를 2의 거듭제곱으로 올린 값이다.
TEST(RadiaScene_DistanceDecidesTheCards) {
    Bench bench;
    REQUIRE(bench.ready && bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    const auto look = [&](double distance) noexcept {
        bench.view.origin = Vec3d(50.0 + distance, 0.0, 0.0);
        return bench.Apply();
    };
    REQUIRE(look(100.0));
    REQUIRE(bench.radia.PlacedCount() == 1);
    for (uint32 direction = 0; direction < RenderMeshCardDirections; ++direction) {
        CHECK(bench.LevelOf(0, direction) == 4);
    }

    // +X 쪽 카드는 540 cm(9.3), 반대쪽은 630 cm(7.9)다.
    REQUIRE(look(540.0));
    CHECK(bench.LevelOf(0, 1) == 4 && bench.LevelOf(0, 0) == 3);
    REQUIRE(look(1200.0));
    CHECK(bench.radia.PlacedCount() == 1 && bench.LevelOf(0, 1) == 3);
    // 메시의 해상도가 4보다 작아졌다.
    REQUIRE(look(1300.0));
    CHECK(bench.radia.PlacedCount() == 0 && bench.radia.CandidateCount() == 1);
    CHECK(bench.radia.SurfaceCache().MappedPageCount() == 0);
    CHECK(bench.radia.MeshCardsOf(0) == NoRadiaMeshCards);

    // 거리 상한이 앞선다.
    bench.view.maxDistance = 800.0;
    REQUIRE(look(700.0));
    CHECK(bench.radia.PlacedCount() == 1);
    REQUIRE(look(801.0));
    CHECK(bench.radia.PlacedCount() == 0);

    // view가 없으면 놓은 카드를 그대로 둔다.
    REQUIRE(look(100.0));
    bench.hasView = false;
    REQUIRE(look(100000.0));
    CHECK(bench.radia.PlacedCount() == 1 && bench.LevelOf(0, 1) == 4);
}

TEST(RadiaScene_LargeSurfacesUseManyPages) {
    Bench bench;
    REQUIRE(bench.ready && bench.Add(InstanceAddOf(0, Mat4d::Scale(Vec3d(100.0, 100.0, 1.0)))));
    bench.view.origin = Vec3d(0.0, 0.0, 550.0);
    REQUIRE(bench.Settle());
    CHECK(bench.LevelOf(0, 5) == 9);
    bench.view.origin = Vec3d(0.0, 0.0, 5050.0);
    REQUIRE(bench.Settle());
    CHECK(bench.LevelOf(0, 5) == 7);
    // 상한과 고정 해상도다.
    bench.view.origin = Vec3d(0.0, 0.0, 550.0);
    bench.settings.maxResolution = 256;
    REQUIRE(bench.Settle());
    CHECK(bench.LevelOf(0, 5) == 8);
    bench.settings.fixedResolution = 64;
    REQUIRE(bench.Settle());
    for (uint32 direction = 0; direction < RenderMeshCardDirections; ++direction) {
        CHECK(bench.LevelOf(0, direction) == 6);
    }
}

TEST(RadiaScene_PlacesTheNearestFirst) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.settings.capturesPerFrame = 2;
    bench.settings.removesPerFrame = 3;
    Array<RenderInstanceAdd> adds(bench.allocator);
    // 뒤의 행이 가깝다.
    for (uint32 index = 0; index < 10; ++index) {
        REQUIRE(adds.TryPushBack(InstanceAddOf(index, TranslationOf(100.0 * (10 - index)))));
    }

    REQUIRE(bench.Add(adds.View()));
    // 한 프레임에 찍는 수의 두 배만 놓는다.
    CHECK(bench.radia.PlacedCount() == 4 && bench.radia.CandidateCount() == 10);
    for (uint32 row = 0; row < 10; ++row) {
        CHECK((bench.radia.MeshCardsOf(row) != NoRadiaMeshCards) == (row >= 6));
    }

    CHECK(bench.radia.SurfaceCache().Captures().Size() == 2);
    REQUIRE(bench.Apply());
    CHECK(bench.radia.PlacedCount() == 8 && bench.radia.MeshCardsOf(1) == NoRadiaMeshCards);
    REQUIRE(bench.Apply());
    CHECK(bench.radia.PlacedCount() == 10);

    bench.view.origin = Vec3d(0.0, 0.0, 100000.0);
    for (const uint32 left : {7u, 4u, 1u, 0u}) {
        REQUIRE(bench.Apply());
        CHECK(bench.radia.PlacedCount() == left);
    }
}

// 카드의 world 값이 회전·비균일 배율·거울상·먼 자리에서 메시의 카드와 맞는다.
TEST(RadiaScene_CardsFollowTheTransform) {
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7);
    const Vec3d position(12345678.25, -8765432.5, 54321.0);
    const Mat4d cases[] = {
        TranslationOf(10.0, 20.0, 30.0), MakeRotation(turn) * Mat4d::Translation(position),
        Mat4d::Scale(Vec3d(3.0, 0.5, 1.5)) * MakeRotation(turn) * Mat4d::Translation(position),
        Mat4d::Scale(Vec3d(-2.0, 1.0, 1.0)) * MakeRotation(turn) * Mat4d::Translation(-position),
        Mat4d::Scale(Vec3d(-1.0, -1.5, -0.7)) * Mat4d::Translation(position)};
    for (const Mat4d& matrix : cases) {
        Bench bench;
        REQUIRE(bench.ready);
        bench.view.origin = matrix.GetTranslation();
        REQUIRE(bench.Add(InstanceAddOf(0, matrix)));
        const uint32 index = bench.radia.MeshCardsOf(0);
        REQUIRE(index != NoRadiaMeshCards);
        const RadiaMeshCards& owner = bench.radia.MeshCards(index);
        REQUIRE(owner.cardCount == RenderMeshCardDirections);
        CHECK(owner.mirrored == (matrix.Determinant() < 0.0));
        for (uint32 number = 0; number < owner.cardCount; ++number) {
            const RadiaCard& card = bench.radia.Card(owner.firstCard + number);
            const RenderMeshCard& source = bench.cards.cards[card.sourceCard];
            const RenderMeshCardAxes axes = RenderMeshCardAxesOf(source.direction);
            CHECK(card.meshCards == index && card.direction == source.direction);
            CHECK(owner.directionMasks[card.direction] == 1u << number);
            CHECK((card.origin - matrix.TransformPoint(Vec3d(source.center))).Length() < 1.0e-3);
            const double sign = (source.direction & 1u) != 0 ? 1.0 : -1.0;
            const Vec3d facing = matrix.GetScaledAxis(axes.z);
            CHECK((Vec3d(card.axisZ) - facing * (sign / facing.Length())).Length() < 1.0e-6);
            const Vec3d up = matrix.GetScaledAxis(axes.y);
            CHECK((Vec3d(card.axisY) - up * (1.0 / up.Length())).Length() < 1.0e-6);
            // 어느 변환이든 카드 축은 같은 손잡이다.
            const Vec3d right = Cross(Vec3d(card.axisZ), Vec3d(card.axisY));
            CHECK((Vec3d(card.axisX) - right).Length() < 1.0e-6);
            const Vec3d size(matrix.GetScaledAxis(axes.x).Length() * source.halfExtent.x,
                             up.Length() * source.halfExtent.y,
                             facing.Length() * source.halfExtent.z);
            CHECK((Vec3d(card.halfExtent) - size).Length() < 1.0e-3);

            // 카드 공간의 가운데·축도 같은 곳을 가리킨다.
            Vec3d rebuilt = owner.origin;
            const Vec3d center(card.center);
            for (uint32 axis = 0; axis < 3; ++axis) {
                rebuilt += owner.axes[axis] * center[axis];
            }

            CHECK((rebuilt - card.origin).Length() < 1.0e-3);
            const Vec3d localX = owner.axes[card.localAxisX / 2];
            CHECK(
                (localX * ((card.localAxisX & 1u) != 0 ? 1.0 : -1.0) - Vec3d(card.axisX)).Length() <
                1.0e-6);
        }
    }
}

// 작은 카드만 빼고, 카드 깊이는 1 cm 이상이다. 축이 직각이 아니면 놓지 않는다.
TEST(RadiaScene_SkipsUnusableCards) {
    Bench bench;
    REQUIRE(bench.ready && bench.Add(InstanceAddOf(0, Mat4d::Scale(Vec3d(1.0, 1.0, 0.005)))));
    REQUIRE(bench.radia.PlacedCount() == 1);
    const RadiaMeshCards& flat = bench.radia.MeshCards(bench.radia.MeshCardsOf(0));
    REQUIRE(flat.cardCount == 2);
    CHECK(flat.directionMasks[4] == 1u && flat.directionMasks[5] == 2u &&
          flat.directionMasks[0] == 0u);
    CHECK(bench.radia.Card(flat.firstCard).halfExtent.z == 1.0f);

    // 회전 뒤의 비균일 배율은 축이 기운다.
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.6);
    REQUIRE(bench.Move(0, MakeRotation(turn) * Mat4d::Scale(Vec3d(3.0, 1.0, 1.0))));
    CHECK(bench.radia.CandidateCount() == 1 && bench.radia.PlacedCount() == 0);
    REQUIRE(bench.Apply());
    CHECK(bench.radia.PlacedCount() == 0);
    REQUIRE(bench.Move(0, MakeRotation(turn)));
    CHECK(bench.radia.PlacedCount() == 1);
}

TEST(RadiaScene_ChangesKeepOrReplaceTheCards) {
    Bench bench;
    REQUIRE(bench.ready && bench.Add(InstanceAddOf(0, TranslationOf(0.0))));
    CHECK(bench.radia.SurfaceCache().Captures().Size() == 6);
    CHECK(!bench.radia.DirtyMeshCards().IsEmpty() && !bench.radia.DirtyRows().IsEmpty());
    bench.radia.MarkUploaded();
    REQUIRE(bench.Apply());
    CHECK(bench.radia.SurfaceCache().Captures().IsEmpty());
    CHECK(bench.radia.DirtyMeshCards().IsEmpty() && bench.radia.DirtyRows().IsEmpty() &&
          bench.radia.SurfaceCache().DirtyCards().Ranges().IsEmpty() &&
          bench.radia.SurfaceCache().DirtyPages().Ranges().IsEmpty());

    // 옮기면 표면은 그대로이고 카드 표만 바뀐다.
    const uint32 index = bench.radia.MeshCardsOf(0);
    REQUIRE(bench.Move(0, TranslationOf(20.0)));
    CHECK(bench.radia.MeshCardsOf(0) == index && bench.radia.SurfaceCache().Captures().IsEmpty() &&
          bench.radia.DirtyRows().IsEmpty());
    REQUIRE(bench.radia.DirtyMeshCards().Size() == 1);
    CHECK(bench.radia.SurfaceCache().DirtyCards().Ranges().Size() == 1 &&
          bench.radia.SurfaceCache().DirtyPages().Ranges().IsEmpty());
    CHECK(bench.radia.MeshCards(index).origin == Vec3d(20.0, 0.0, 0.0));

    // 배율이 바뀌면 다시 놓고 다시 찍는다.
    REQUIRE(bench.Move(0, Mat4d::Scale(Vec3d::Splat(2.0))));
    CHECK(bench.radia.PlacedCount() == 1);
    REQUIRE(bench.radia.SurfaceCache().Captures().Size() == 6);
    CHECK(!bench.radia.SurfaceCache().Captures()[0].keepsLighting);

    // 머티리얼을 바꾸면 한 번 다시 찍는다.
    const renderer_test::TestMaterial other(bench.allocator, {});
    const RenderMaterialId otherId{SlotHandle{1, 1}};
    REQUIRE(other.ready && bench.materials.table.Add(otherId, other.Desc()));
    RenderMaterialAssignment assignment;
    assignment.instance = InstanceId(0);
    assignment.material = otherId;
    SceneChangeList changes;
    changes.materialAssignments = Span<const RenderMaterialAssignment>(&assignment, 1);
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.radia.SurfaceCache().Captures().Size() == 6);
    CHECK(bench.radia.SurfaceCache().Captures()[0].keepsLighting);
    REQUIRE(bench.Apply());
    CHECK(bench.radia.SurfaceCache().Captures().IsEmpty());

    // 숨기면 빠지고, 다시 보이면 다시 놓는다. 제거하면 후보도 없다.
    REQUIRE(bench.SetFlags(0, 0));
    CHECK(bench.radia.CandidateCount() == 0 && bench.radia.PlacedCount() == 0 &&
          bench.radia.SurfaceCache().MappedPageCount() == 0);
    REQUIRE(bench.SetFlags(0, PlainInstanceFlags));
    CHECK(bench.radia.PlacedCount() == 1);
    const RenderInstanceId removed = InstanceId(0);
    SceneChangeList removal;
    removal.removes = Span<const RenderInstanceId>(&removed, 1);
    REQUIRE(bench.Apply(removal));
    CHECK(bench.radia.CandidateCount() == 0 && bench.radia.MeshCardsOf(0) == NoRadiaMeshCards);
}

// 기다리는 머티리얼이 있으면 준비된 뒤에 놓는다.
TEST(RadiaScene_WaitsForTheMaterials) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions options;
    options.usesTexture = true;
    renderer_test::TestMaterial textured(bench.allocator, options);
    const RenderMaterialId id{SlotHandle{1, 1}};
    bench.materials.context.texture = RenderResourceState::Pending;
    REQUIRE(textured.ready && bench.materials.table.Add(id, textured.Desc()));
    RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0));
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&id, 1);
    REQUIRE(bench.Add(add));
    REQUIRE(bench.scene.HasWaitingSections(0));
    CHECK(bench.radia.CandidateCount() == 1 && bench.radia.PlacedCount() == 0);
    bench.materials.context.texture = RenderResourceState::Ready;
    bench.materials.table.RefreshWaiting();
    REQUIRE(bench.Apply());
    CHECK(!bench.scene.HasWaitingSections(0) && bench.radia.PlacedCount() == 1);
}

TEST(RadiaScene_SettingsRebuildTheScene) {
    Bench bench;
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0)),
                                      InstanceAddOf(1, TranslationOf(200.0))};
    REQUIRE(bench.ready && bench.Add(adds));
    uint64 resets = bench.radia.ResetCount();
    // atlas 크기와 해상도 배율이다.
    bench.settings.atlasSize = 2048;
    REQUIRE(bench.Apply());
    CHECK(bench.radia.ResetCount() == resets + 1 && bench.radia.PlacedCount() == 2 &&
          bench.radia.SurfaceCache().AtlasPages() == 16);
    bench.resolution = 0.5f;
    REQUIRE(bench.Apply());
    CHECK(bench.radia.ResetCount() == resets + 2 && bench.radia.SurfaceCache().AtlasPages() == 8);
    // 임시 캡처 atlas만 바뀌면 카드를 지킨다.
    bench.settings.maxResolution = 128;
    REQUIRE(bench.Apply());
    CHECK(bench.radia.ResetCount() == resets + 2 &&
          bench.radia.SurfaceCache().CapturePages() == 1 &&
          bench.radia.SurfaceCache().Captures().IsEmpty());

    // 본 적 없는 적용이 있으면 다시 훑는다.
    REQUIRE(bench.ApplyScene());
    REQUIRE(bench.Apply());
    CHECK(bench.radia.ResetCount() == resets + 3 && bench.radia.PlacedCount() == 2);

    // 멈춘 동안에는 놓지도 찍지도 않는다. 사라진 인스턴스는 뺀다.
    bench.settings.freeze = true;
    const RenderInstanceAdd late = InstanceAddOf(2, TranslationOf(0.0, 200.0));
    const RenderInstanceId removed = InstanceId(0);
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&late, 1);
    changes.removes = Span<const RenderInstanceId>(&removed, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.radia.CandidateCount() == 2 && bench.radia.PlacedCount() == 1 &&
          bench.radia.SurfaceCache().Captures().IsEmpty());
    bench.settings.freeze = false;

    // 프레임마다 모두 다시 찍는다.
    bench.settings.recaptureEveryFrame = true;
    resets = bench.radia.ResetCount();
    for (uint32 step = 1; step <= 3; ++step) {
        REQUIRE(bench.Apply());
        CHECK(bench.radia.ResetCount() == resets + step);
        REQUIRE(bench.radia.SurfaceCache().Captures().Size() == 12);
        CHECK(!bench.radia.SurfaceCache().Captures()[0].keepsLighting);
    }
}

// view 여럿이면 가까운 쪽을 따른다.
TEST(RadiaScene_SeveralViewsUseTheNearest) {
    Bench bench;
    REQUIRE(bench.ready && bench.ApplyScene());
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0)),
                                      InstanceAddOf(1, TranslationOf(50000.0)),
                                      InstanceAddOf(2, TranslationOf(25000.0))};
    SceneChangeList changes;
    changes.adds = adds;
    REQUIRE(bench.ApplyScene(changes));
    RadiaSceneView views[2] = {bench.view, bench.view};
    views[1].origin = Vec3d(50000.0, 0.0, 700.0);
    RadiaSceneInput input = bench.Input();
    input.views = views;
    REQUIRE(bench.radia.Update(bench.scene, bench.table, input));
    CHECK(bench.radia.PlacedCount() == 2 && bench.radia.MeshCardsOf(2) == NoRadiaMeshCards);
    CHECK(bench.LevelOf(0, 5) == 4 && bench.LevelOf(1, 5) == 3);
    // 직교 view가 있으면 해상도 하한이 1이고, 세부 배율은 하한을 나눈다.
    views[1].origin = Vec3d(50000.0, 0.0, 3000.0);
    REQUIRE(bench.ApplyScene());
    input.frame = bench.frame;
    REQUIRE(bench.radia.Update(bench.scene, bench.table, input));
    CHECK(bench.radia.PlacedCount() == 1);
    views[0].orthographic = true;
    REQUIRE(bench.ApplyScene());
    input.frame = bench.frame;
    REQUIRE(bench.radia.Update(bench.scene, bench.table, input));
    CHECK(bench.radia.PlacedCount() == 2);
    views[0].orthographic = false;
    views[0].detail = 4.0f;
    REQUIRE(bench.ApplyScene());
    input.frame = bench.frame;
    REQUIRE(bench.radia.Update(bench.scene, bench.table, input));
    CHECK(bench.radia.PlacedCount() == 2);
}

TEST(RadiaScene_RecoversFromAllocationFailure) {
    Bench bench;
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0)),
                                      InstanceAddOf(1, TranslationOf(200.0))};
    SceneChangeList changes;
    changes.adds = adds;
    REQUIRE(bench.ready && bench.ApplyScene(changes));
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= 80; ++attempt) {
        test::NFailAllocator allocator(bench.allocator);
        RadiaScene radia(allocator);
        allocator.FailOnAttempt(attempt);
        const auto first = radia.Update(bench.scene, bench.table, bench.Input());
        if (!first) {
            ++failures;
            CHECK(first.Error() == ErrorCode::OutOfMemory);
            CHECK(radia.PlacedCount() == 0 && radia.CandidateCount() == 0 &&
                  radia.SurfaceCache().MappedPageCount() == 0);
        }

        allocator.DisableFailure();
        REQUIRE(bench.ApplyScene());
        REQUIRE(radia.Update(bench.scene, bench.table, bench.Input()));
        CHECK(radia.PlacedCount() == 2 && radia.SurfaceCache().MappedPageCount() == 12);
    }

    CHECK(failures > 10);
}

TEST(RadiaMeshCardTable_TracksMeshes) {
    SystemAllocator allocator;
    RadiaMeshCardTable table(allocator);
    const BoxCards cards(50.0f);
    CHECK(table.Find(0) == nullptr);
    table.Untrack(3);
    REQUIRE(table.Track(3, cards.desc));
    CHECK(table.Find(0) == nullptr && table.Find(4) == nullptr);
    const RadiaMeshCardSet* set = table.Find(3);
    REQUIRE(set != nullptr && set->cards.Size() == 6);
    CHECK(set->cards[5].direction == 5 && set->boundsMax.x == 50.0f && !set->mostlyTwoSided);
    table.Untrack(3);
    CHECK(table.Find(3) == nullptr);
}

TEST(RenderMeshTable_Cards) {
    Bench bench;
    distance_field_test::Field field(bench.allocator);
    REQUIRE(bench.ready && field.BuildSphere(50.0, 0.8, 4, 2));
    distance_field_test::FieldSource source(bench.allocator, field);
    const RenderMeshDistanceFieldDesc fieldDesc = field.Desc(&source);
    BoxCards cards(50.0f);
    RenderMeshDesc desc = bench.mesh.desc;
    desc.cards = &cards.desc;
    // 거리장이 없는 메시의 카드는 찍을 수는 있어도 비출 수 없다.
    CHECK(bench.meshes.Add(BoxMeshId(2), desc).Error() == ErrorCode::InvalidArgument);
    desc.distanceField = &fieldDesc;
    CHECK(bench.meshes.Add(BoxMeshId(2), desc));

    const auto rejects = [&]() noexcept {
        return ValidateRenderMeshCards(cards.desc).Error() == ErrorCode::InvalidArgument;
    };
    REQUIRE(ValidateRenderMeshCards(cards.desc));
    cards.cards[2].direction = RenderMeshCardDirections;
    CHECK(rejects() && bench.meshes.Add(BoxMeshId(3), desc).Error() == ErrorCode::InvalidArgument);
    cards.cards[2].direction = 2;
    cards.cards[2].halfExtent.y = 0.0f;
    CHECK(rejects());
    cards.cards[2].halfExtent.y = 50.0f;
    cards.desc.boundsMin.x = 60.0f;
    CHECK(rejects());
    cards.desc.boundsMin.x = -50.0f;
    cards.desc.cards = {};
    CHECK(rejects());
    RenderMeshCard many[RenderMeshMaxCards + 1];
    for (RenderMeshCard& card : many) {
        card = cards.cards[0];
    }

    cards.desc.cards = many;
    CHECK(rejects());
    cards.desc.cards = Span<const RenderMeshCard>(many, RenderMeshMaxCards);
    CHECK(ValidateRenderMeshCards(cards.desc));
}

// 렌더러가 갖는 Radia 상태다: 요청과 지원이 함께 있을 때 켜고, 요청이 없어진 뒤 300 프레임을
// 유지한다.
struct RendererBench {
    RendererBench() noexcept
        : scheduler(allocator), field(allocator), source(allocator, field), mesh(50.0),
          cards(50.0f), material(allocator, {}), renderer(allocator, RendererDesc{&scheduler, 2}) {
        renderer.SetMaterialContext(&context.context);
        ready = material.ready && field.BuildSphere(50.0, 0.8, 4, 2);
        fieldDesc = field.Desc(&source);
        mesh.desc.distanceField = &fieldDesc;
        mesh.desc.cards = &cards.desc;
        view.id = ViewId{SlotHandle{1, 1}};
        view.renderSize = IntVec2(64, 64);
        view.bufferSize = view.renderSize;
        view.outputSize = view.renderSize;
        view.nearPlane = 10.0f;
        view.cameraLocation = Vec3d(200.0, 0.0, 0.0);
    }

    void Keep(bool keep) noexcept {
        RendererSystemSettings settings;
        settings.radia.keepScene = keep;
        renderer.SetSystemSettings(settings);
    }

    bool Frame(const SceneChangeList& changes = {}, bool withView = true) noexcept {
        RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes = changes;
        packet.views = withView ? Span<const ViewDesc>(&view, 1) : Span<const ViewDesc>();
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    renderer_test::TestMaterialContext context;
    distance_field_test::Field field;
    // 렌더러가 소멸할 때 소스를 놓으므로 소스가 먼저다.
    distance_field_test::FieldSource source;
    BoxMesh mesh;
    BoxCards cards;
    renderer_test::TestMaterial material;
    RenderMeshDistanceFieldDesc fieldDesc;
    ViewDesc view;
    Renderer renderer;
    bool ready = false;
};

TEST(RendererRadia_ActiveOnlyWhileRequested) {
    RendererBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, bench.material.Desc()}};
    const RenderMeshAdd meshAdds[] = {{BoxMeshId(), bench.mesh.desc}};
    const RenderInstanceAdd adds[] = {InstanceAddOf(0, TranslationOf(0.0))};
    SceneChangeList changes;
    changes.materialAdds = materialAdds;
    changes.meshAdds = meshAdds;
    changes.adds = adds;
    bench.Keep(true);
    REQUIRE(bench.Frame(changes));
    RendererRadia& radia = bench.renderer.Radia();
    CHECK(!radia.IsActive() && radia.FindScene(Scene) == nullptr);

    // 전역 거리장을 만들 수 있는 장치에서만 켠다.
    bench.renderer.SetDistanceFieldCaps(DistanceFieldCaps{true, 32, false});
    REQUIRE(bench.Frame());
    CHECK(!radia.IsActive());
    bench.renderer.SetDistanceFieldCaps(DistanceFieldCaps{true, 32, true});
    REQUIRE(bench.Frame({}, false));
    REQUIRE(radia.IsActive() && radia.FindScene(Scene) != nullptr);
    CHECK(radia.FindScene(Scene)->CandidateCount() == 1 &&
          radia.FindScene(Scene)->PlacedCount() == 0);
    REQUIRE(bench.Frame());
    CHECK(radia.FindScene(Scene)->PlacedCount() == 1);

    bench.Keep(false);
    for (uint64 frame = 0; frame < RadiaKeepFrames; ++frame) {
        REQUIRE(bench.Frame());
    }

    CHECK(radia.IsActive());
    REQUIRE(bench.Frame());
    CHECK(!radia.IsActive() && radia.FindScene(Scene) == nullptr);

    // 켜져 있지 않은 동안 바뀐 메시도 안다. 같은 번호를 카드 없는 메시가 이어 쓴다.
    const RenderInstanceId instance = InstanceId(0);
    const RenderMeshId mesh = BoxMeshId();
    SceneChangeList removal;
    removal.removes = Span<const RenderInstanceId>(&instance, 1);
    REQUIRE(bench.Frame(removal));
    SceneChangeList meshRemoval;
    meshRemoval.meshRemoves = Span<const RenderMeshId>(&mesh, 1);
    REQUIRE(bench.Frame(meshRemoval));
    const BoxMesh plain(50.0);
    const RenderMeshAdd plainAdds[] = {{BoxMeshId(0, 2), plain.desc},
                                       {BoxMeshId(1), bench.mesh.desc}};
    const RenderInstanceAdd again[] = {
        InstanceAddOf(1, TranslationOf(0.0), PlainInstanceFlags, BoxMeshId(0, 2)),
        InstanceAddOf(2, TranslationOf(50.0), PlainInstanceFlags, BoxMeshId(1))};
    SceneChangeList addition;
    addition.meshAdds = plainAdds;
    addition.adds = again;
    bench.Keep(true);
    REQUIRE(bench.Frame(addition));
    REQUIRE(radia.FindScene(Scene) != nullptr);
    CHECK(radia.FindScene(Scene)->CandidateCount() == 1 &&
          radia.FindScene(Scene)->PlacedCount() == 1);
    REQUIRE(bench.renderer.RemoveScene(Scene));
    CHECK(radia.FindScene(Scene) == nullptr);
}

} // namespace radia_scene_tests_file
