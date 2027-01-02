#include "../../RenderBase/Tests/CapturedLogs.h"
#include "MeshDistanceFieldTestData.h"
#include "RadiaTestScene.h"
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
#include <Renderer/RadiaSurfaceFeedback.h>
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

using renderer_test::BoxCards;
using renderer_test::BoxMesh;
using renderer_test::BoxMeshId;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using renderer_test::TranslationOf;
using Bench = renderer_test::RadiaBench;

constexpr RenderSceneId Scene = renderer_test::RadiaTestSceneId;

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
    bench.settings.minResolution = 4;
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
    CHECK(!bench.radia.DirtyMeshCards().IsEmpty());
    bench.radia.MarkUploaded();
    REQUIRE(bench.Apply());
    CHECK(bench.radia.SurfaceCache().Captures().IsEmpty());
    CHECK(bench.radia.DirtyMeshCards().IsEmpty() &&
          bench.radia.SurfaceCache().DirtyCards().Ranges().IsEmpty() &&
          bench.radia.SurfaceCache().DirtyPages().Ranges().IsEmpty());

    // 옮기면 표면은 그대로이고 카드 표만 바뀐다.
    const uint32 index = bench.radia.MeshCardsOf(0);
    REQUIRE(bench.Move(0, TranslationOf(20.0)));
    CHECK(bench.radia.MeshCardsOf(0) == index && bench.radia.SurfaceCache().Captures().IsEmpty());
    REQUIRE(bench.radia.DirtyMeshCards().Size() == 1);
    CHECK(bench.radia.SurfaceCache().DirtyCards().Ranges().Size() == 1 &&
          bench.radia.SurfaceCache().DirtyPages().Ranges().IsEmpty());
    CHECK(bench.radia.MeshCards(index).origin == Vec3d(20.0, 0.0, 0.0));

    // 배율이 바뀌면 다시 놓고 다시 찍는다.
    REQUIRE(bench.Move(0, Mat4d::Scale(Vec3d::Splat(2.0))));
    CHECK(bench.radia.PlacedCount() == 1);
    REQUIRE(bench.radia.SurfaceCache().Captures().Size() == 6);
    CHECK(bench.radia.SurfaceCache().Captures()[0].lighting == RadiaLightingSource::None);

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
    CHECK(bench.radia.SurfaceCache().Captures()[0].lighting == RadiaLightingSource::SamePlace);
    REQUIRE(bench.Apply());
    CHECK(bench.radia.SurfaceCache().Captures().IsEmpty());

    // 끄면 머티리얼이 바뀌어도 바로 다시 찍지 않는다.
    bench.settings.invalidation = false;
    assignment.material = renderer_test::DrawMaterialId;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.radia.SurfaceCache().Captures().IsEmpty());
    bench.settings.invalidation = true;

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
    CHECK(bench.radia.PlacedCount() == 0);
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

    // atlas에 넣는 값을 바꾸는 설정이다.
    bench.settings.cachedExposure = 2.0f;
    REQUIRE(bench.Apply());
    CHECK(bench.radia.ResetCount() == resets + 3 && bench.radia.PlacedCount() == 2);
    bench.settings.dilation = RadiaDilation::All;
    REQUIRE(bench.Apply());
    CHECK(bench.radia.ResetCount() == resets + 4 && bench.radia.PlacedCount() == 2);
    CHECK(RadiaCachedPreExposureOf(bench.settings) == 0.25f);

    // 본 적 없는 적용이 있으면 다시 훑는다.
    REQUIRE(bench.ApplyScene());
    REQUIRE(bench.Apply());
    CHECK(bench.radia.ResetCount() == resets + 5 && bench.radia.PlacedCount() == 2);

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
        CHECK(bench.radia.SurfaceCache().Captures()[0].lighting == RadiaLightingSource::None);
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

// 카드 하나의 한 자리를 count칸이 원한 판이다.
Result<void> WantPage(RadiaScene& radia, Allocator& allocator, uint32 card, uint32 level, uint32 u,
                      uint32 v, uint32 count) noexcept {
    Array<uint8> board(allocator);
    if (auto sized = board.TryResize(usize{1024} * RadiaFeedbackElementBytes); !sized) {
        return sized;
    }

    for (uint32 number = 0; number < count; ++number) {
        uint8* element = &board[number * RadiaFeedbackElementBytes];
        element[0] = static_cast<uint8>(card);
        element[1] = static_cast<uint8>(card >> 8);
        element[2] = static_cast<uint8>(card >> 16);
        element[3] = static_cast<uint8>(level);
        element[4] = static_cast<uint8>(u);
        element[5] = static_cast<uint8>(v);
    }

    return radia.SetFeedback(board.View());
}

// 되먹임이 원한 페이지만 생기고, 원하는 동안 남으며, 원하지 않으면 버려진다.
TEST(RadiaScene_FeedbackMakesDetailPages) {
    Bench bench;
    bench.settings.keepUnusedFrames = 8;
    REQUIRE(bench.ready && bench.Add(InstanceAddOf(0, TranslationOf(0.0))) && bench.Settle());
    const RadiaSurfaceCache& cache = bench.radia.SurfaceCache();
    const uint32 card = bench.radia.MeshCards(bench.radia.MeshCardsOf(0)).firstCard;
    const uint32 mapped = cache.MappedPageCount();
    REQUIRE(cache.BaseLevel(card) == 4 && cache.DetailPageCount() == 0);
    const uint32 threshold = bench.settings.feedback.minPageHits;

    // 칸 수가 하한 이하면 만들지 않는다.
    REQUIRE(WantPage(bench.radia, bench.allocator, card, 9, 255, 0, threshold));
    REQUIRE(bench.Apply());
    CHECK(cache.DetailPageCount() == 0);

    REQUIRE(WantPage(bench.radia, bench.allocator, card, 9, 255, 0, threshold + 1));
    REQUIRE(bench.Apply());
    REQUIRE(cache.DetailPageCount() == 1 && cache.Captures().Size() == 1);
    CHECK(cache.MappedPageCount() == mapped + 1);
    CHECK(cache.BaseLevel(card) == 4 && cache.FinestLevel(card) == 9);
    const RadiaResidentLevel& level = cache.Level(card, 9);
    REQUIRE(level.layout.pagesX > 1);
    CHECK(cache.Page(level.firstPage + level.layout.pagesX - 1).mapped);
    CHECK(!cache.Page(level.firstPage).mapped);

    // 계속 원하면 다시 찍지 않고 남는다.
    for (uint32 step = 0; step < 20; ++step) {
        REQUIRE(WantPage(bench.radia, bench.allocator, card, 9, 255, 0, threshold + 1));
        REQUIRE(bench.Apply());
        CHECK(cache.DetailPageCount() == 1 && cache.Captures().IsEmpty());
    }

    // 판은 한 번만 쓴다. 새 판이 오지 않으면 묵어서 버려진다.
    for (uint32 step = 0; step < 12; ++step) {
        REQUIRE(bench.Apply());
    }

    CHECK(cache.DetailPageCount() == 0 && cache.FinestLevel(card) == 4);
    CHECK(cache.MappedPageCount() == mapped);
}

// 원하는 단계가 거칠어져도, 화면이 읽고 있는 고운 페이지는 수명이 지나도 남는다.
TEST(RadiaScene_FeedbackKeepsReadPages) {
    Bench bench;
    bench.settings.keepUnusedFrames = 8;
    REQUIRE(bench.ready && bench.Add(InstanceAddOf(0, TranslationOf(0.0))) && bench.Settle());
    const RadiaSurfaceCache& cache = bench.radia.SurfaceCache();
    const uint32 card = bench.radia.MeshCards(bench.radia.MeshCardsOf(0)).firstCard;
    REQUIRE(cache.BaseLevel(card) == 4);
    REQUIRE(WantPage(bench.radia, bench.allocator, card, 9, 255, 0,
                     bench.settings.feedback.minPageHits + 1));
    REQUIRE(bench.Apply());
    REQUIRE(cache.DetailPageCount() == 1);
    // 늘 있는 단계를 원하는 칸 하나면 된다. 다시 찍지도 않는다.
    for (uint32 step = 0; step < 30; ++step) {
        REQUIRE(WantPage(bench.radia, bench.allocator, card, 4, 255, 0, 1));
        REQUIRE(bench.Apply());
        CHECK(cache.DetailPageCount() == 1 && cache.Captures().IsEmpty());
    }

    // 다른 자리를 읽으면 묵어서 버려진다.
    for (uint32 step = 0; step < 12; ++step) {
        REQUIRE(WantPage(bench.radia, bench.allocator, card, 4, 0, 255, 1));
        REQUIRE(bench.Apply());
    }

    CHECK(cache.DetailPageCount() == 0 && cache.FinestLevel(card) == 4);
}

TEST(RadiaScene_FeedbackHonorsSettings) {
    Bench bench;
    REQUIRE(bench.ready && bench.Add(InstanceAddOf(0, TranslationOf(0.0))) && bench.Settle());
    const RadiaSurfaceCache& cache = bench.radia.SurfaceCache();
    const uint32 card = bench.radia.MeshCards(bench.radia.MeshCardsOf(0)).firstCard;
    const auto want = [&]() noexcept {
        return WantPage(bench.radia, bench.allocator, card, 9, 0, 0, 1000).IsOk() && bench.Apply();
    };
    bench.settings.feedback.enabled = false;
    REQUIRE(want());
    CHECK(cache.DetailPageCount() == 0);
    bench.settings.feedback.enabled = true;
    // 꺼져 있던 동안의 판은 남지 않는다.
    REQUIRE(bench.Apply());
    CHECK(cache.DetailPageCount() == 0);
    bench.settings.freeze = true;
    REQUIRE(want());
    CHECK(cache.DetailPageCount() == 0);
    bench.settings.freeze = false;
    REQUIRE(want());
    CHECK(cache.DetailPageCount() == 1);
    // 사라진 카드를 가리키는 늦은 판은 무시한다.
    const RenderInstanceId removed[] = {InstanceId(0)};
    SceneChangeList changes;
    changes.removes = removed;
    REQUIRE(WantPage(bench.radia, bench.allocator, card, 9, 0, 0, 1000));
    REQUIRE(bench.Apply(changes));
    CHECK(cache.MappedPageCount() == 0 && cache.DetailPageCount() == 0);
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
    CHECK(table.Track(3, cards.desc).Error() == ErrorCode::AlreadyExists);
    table.Untrack(3);
    CHECK(table.Find(3) == nullptr);
}

// 모양 열쇠가 같은 메시는 카드 한 벌을 나눠 쓴다(53.14.6절). 모두 빠진 뒤에 다시 오면 새 번호다.
TEST(RadiaMeshCardTable_SameShapeSharesOneSet) {
    SystemAllocator allocator;
    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    constexpr RenderMeshShapeKey Shape{{1, 2}, {3, 4}};
    constexpr RenderMeshShapeKey OtherVersion{{1, 2}, {3, 5}};
    RadiaMeshCardTable table(allocator);
    const BoxCards cards(50.0f);
    const BoxCards larger(60.0f);
    REQUIRE(table.Track(0, cards.desc, Shape));
    REQUIRE(table.Track(2, cards.desc, Shape));
    REQUIRE(table.Track(3, cards.desc, OtherVersion));
    REQUIRE(table.Track(4, cards.desc));
    const uint64 serial = table.Find(0)->serial;
    CHECK(serial != 0 && table.Find(2) == table.Find(0));
    CHECK(table.Find(3)->serial != serial && table.Find(4)->serial != serial &&
          table.Find(3)->serial != table.Find(4)->serial);
    CHECK(logs.CountAll(LogLevel::Error) == 0);

    // 카드가 다르면 나누지 않는다. 그 메시가 빠져도 앞의 열쇠는 남는다.
    REQUIRE(table.Track(5, larger.desc, Shape));
    CHECK(table.Find(5)->serial != serial && table.Find(5)->boundsMax.x == 60.0f);
    BoxCards moved(50.0f);
    moved.cards[2].center.x = 1.0f;
    REQUIRE(table.Track(6, moved.desc, Shape));
    CHECK(table.Find(6)->serial != serial);
    CHECK(logs.CountAll(LogLevel::Error) == 2);
    table.Untrack(5);

    table.Untrack(0);
    REQUIRE(table.Find(2) != nullptr);
    CHECK(table.Find(0) == nullptr && table.Find(2)->serial == serial);
    REQUIRE(table.Track(0, cards.desc, Shape));
    CHECK(table.Find(0)->serial == serial);
    table.Untrack(0);
    table.Untrack(2);
    REQUIRE(table.Track(2, cards.desc, Shape));
    CHECK(table.Find(2)->serial != serial && table.Find(2)->cards.Size() == 6);
}

TEST(RadiaMeshCardTable_SurvivesAllocationFailure) {
    SystemAllocator backing;
    constexpr RenderMeshShapeKey Shape{{1, 2}, {3, 4}};
    const BoxCards cards(50.0f);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= 20; ++attempt) {
        test::NFailAllocator allocator(backing);
        RadiaMeshCardTable table(allocator);
        allocator.FailOnAttempt(attempt);
        auto tracked = table.Track(1, cards.desc, Shape);
        if (!tracked) {
            ++failures;
            CHECK(tracked.Error() == ErrorCode::OutOfMemory && table.Find(1) == nullptr);
            REQUIRE(table.Track(1, cards.desc, Shape));
        }

        REQUIRE(table.Track(0, cards.desc, Shape));
        CHECK(table.Find(0) == table.Find(1));
    }

    CHECK(failures > 3);
}

// 카드를 나눠 쓰는 LOD로 바꾸면 놓은 카드가 그대로다. 카드가 다른 메시로 바꾸면 다시 놓는다.
TEST(RadiaScene_SharedCardsStayAcrossMeshUpdates) {
    Bench bench;
    constexpr RenderMeshShapeKey Shape{{1, 2}, {3, 4}};
    REQUIRE(bench.ready && bench.meshes.Add(BoxMeshId(2), bench.mesh.desc));
    bench.table.Untrack(0);
    REQUIRE(bench.table.Track(0, bench.cards.desc, Shape));
    REQUIRE(bench.table.Track(1, bench.cards.desc, Shape));
    REQUIRE(bench.table.Track(2, bench.cards.desc));
    const RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0));
    REQUIRE(bench.Add(add) && bench.Settle());
    const uint32 index = bench.radia.MeshCardsOf(0);
    REQUIRE(index != NoRadiaMeshCards);
    const uint32 firstCard = bench.radia.MeshCards(index).firstCard;
    const uint64 serial = bench.radia.MeshCards(index).cardSerial;
    const uint32 level = bench.LevelOf(0, 0);
    CHECK(serial == bench.table.Find(1)->serial);

    RenderInstanceMeshUpdate update;
    update.id = InstanceId(0);
    update.mesh = BoxMeshId(1);
    update.sectionMaterials = add.desc.sectionMaterials;
    update.flags = add.desc.flags;
    SceneChangeList changes;
    changes.meshUpdates = Span<const RenderInstanceMeshUpdate>(&update, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.radia.MeshCardsOf(0) == index && bench.radia.PlacedCount() == 1);
    CHECK(bench.radia.MeshCards(index).firstCard == firstCard && bench.LevelOf(0, 0) == level);

    update.mesh = BoxMeshId(2);
    REQUIRE(bench.Apply(changes));
    REQUIRE(bench.radia.MeshCardsOf(0) != NoRadiaMeshCards);
    CHECK(bench.radia.PlacedCount() == 1 && bench.radia.CandidateCount() == 1);
    CHECK(bench.radia.MeshCards(bench.radia.MeshCardsOf(0)).cardSerial ==
          bench.table.Find(2)->serial);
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
    // 카드와 거리장은 바뀐 정점을 따라가지 못한다.
    desc.hasDynamicVertices = true;
    CHECK(ValidateRenderMeshDesc(desc).Error() == ErrorCode::InvalidArgument);
    desc.cards = nullptr;
    CHECK(ValidateRenderMeshDesc(desc).Error() == ErrorCode::InvalidArgument);
    desc.cards = &cards.desc;
    desc.hasDynamicVertices = false;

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

    // 전역 거리장과 조명 atlas를 만들 수 있는 장치에서만 켠다.
    bench.renderer.SetDistanceFieldCaps(DistanceFieldCaps{true, 32, false});
    REQUIRE(bench.Frame());
    CHECK(!radia.IsActive());
    bench.renderer.SetDistanceFieldCaps(DistanceFieldCaps{true, 32, true, false});
    REQUIRE(bench.Frame());
    CHECK(!radia.IsActive());
    bench.renderer.SetDistanceFieldCaps(DistanceFieldCaps{true, 32, true, true});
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

    // 카드 배치를 그리는 view도 장면을 켠다.
    bench.view.radiaVisualization = RadiaVisualization::CardPlacement;
    REQUIRE(bench.Frame());
    CHECK(radia.IsActive() && radia.FindScene(Scene)->PlacedCount() == 1);
    // surface cache를 비추는 view는 Radia를 쓰는 view뿐이다.
    CHECK(bench.renderer.RadiaLighting().views.Size() == 1);
    CHECK(bench.renderer.RadiaLighting().firstClipmapExtent > 0.0);
    bench.view.radiaVisualization = static_cast<RadiaVisualization>(LastRadiaVisualization + 1);
    CHECK(ValidateViewDesc(bench.view) != nullptr);
    bench.view.radiaVisualization = RadiaVisualization::None;
    for (uint64 frame = 0; frame <= RadiaKeepFrames; ++frame) {
        REQUIRE(bench.Frame());
    }

    CHECK(!radia.IsActive());
    CHECK(bench.renderer.RadiaLighting().views.IsEmpty());

    // view가 Radia를 달라고 하면 장면을 켜고, 설정으로 끄면 유지 시간 뒤에 놓는다.
    IndirectLightingCaps caps;
    caps.radiaImplemented = true;
    caps.radiaDevice = true;
    caps.meshDistanceFields = true;
    bench.renderer.SetIndirectLightingCaps(caps);
    const auto previousGi = bench.view.post.dynamicGlobalIlluminationMethod;
    bench.view.post.dynamicGlobalIlluminationMethod = DynamicGiMethod::Radia;
    REQUIRE(bench.Frame());
    REQUIRE(radia.IsActive());
    CHECK(bench.renderer.RadiaLighting().views.Size() == 1);
    RendererSystemSettings disabled;
    disabled.radia.enabled = false;
    bench.renderer.SetSystemSettings(disabled);
    for (uint64 frame = 0; frame <= RadiaKeepFrames; ++frame) {
        REQUIRE(bench.Frame());
        CHECK(bench.renderer.RadiaLighting().views.IsEmpty());
    }

    CHECK(!radia.IsActive());
    bench.Keep(false);
    bench.view.post.dynamicGlobalIlluminationMethod = previousGi;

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
