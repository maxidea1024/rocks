#include "../../RenderBase/Tests/CapturedLogs.h"
#include "SplineMeshBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/Vector2.h>
#include <Platform/PlatformMath.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/SplineMeshValues.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 스플라인 메시의 장면 행 시험이다(Docs/Design/Renderer 56.2·56.4·56.5절, 56.11절 시험 1): 추가와
// 갱신, 이전 값, 위반, 휜 상자, 자르는 방향, 할당 실패.
using namespace rocks;

namespace spline_mesh_scene_tests_file {

using render::RenderInstanceAdd;
using render::RenderInstanceKind;
using render::RenderInstanceTransform;
using render::RenderSplineMeshDesc;
using render::RenderSplineMeshUpdate;
using render::SceneChangeList;
using render::testing::CapturedLogs;
using renderer_test::BentBounds;
using renderer_test::BentSpline;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::SplineAddOf;
using renderer_test::SplineBench;
using renderer_test::SplineUpdateOf;
using renderer_test::TranslationOf;

constexpr const char* ViolationTemplate =
    "Render scene {Command} ignored for instance {Index}:{Generation}: {Reason}";

// 행의 면을 채우는 그리기 항목이 모두 cull로 자르는가다. 와이어프레임과 hit proxy 항목은 앞뒤를
// 가리지 않고 그린다.
bool CullsBy(const SplineBench& bench, uint32 row, graphics::CullMode cull) noexcept {
    const Span<const render::DrawItemKey> items = bench.scene.DrawItems(row);
    uint32 filled = 0;
    bool same = true;
    for (const render::DrawItemKey& item : items) {
        if (item.pass != render::MeshPass::Wireframe && item.pass != render::MeshPass::HitProxy) {
            same = same && item.cull == cull;
            ++filled;
        }
    }

    return same && filled != 0;
}

TEST(SplineMesh_RowKeepsItsCurve) {
    SplineBench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd adds[] = {SplineAddOf(0, TranslationOf(1000.0), BentSpline(400.0f)),
                                      InstanceAddOf(1, Mat4d::Identity(),
                                                    renderer_test::PlainInstanceFlags,
                                                    SplineBench::MeshId)};
    REQUIRE(bench.AddAll(adds));
    REQUIRE(bench.scene.Kind(0) == RenderInstanceKind::SplineMesh);
    REQUIRE(bench.scene.SplineMesh(0) != nullptr);
    CHECK(*bench.scene.SplineMesh(0) == BentSpline(400.0f));
    CHECK(*bench.scene.PreviousSplineMesh(0) == BentSpline(400.0f));
    CHECK(!bench.scene.IsSplineMeshMoving(0));
    CHECK(bench.scene.SplineMesh(1) == nullptr && bench.scene.PreviousSplineMesh(1) == nullptr);

    // 메시 상자가 아니라 호출자가 준 휜 상자다.
    const render::RenderLocalBounds bounds = BentBounds(400.0f);
    CHECK(bench.scene.LocalBounds(0).center == bounds.center &&
          bench.scene.LocalBounds(0).extent == bounds.extent);
    CHECK(bench.scene.WorldBounds(0).origin == bounds.center + Vec3d(1000.0, 0.0, 0.0));
    CHECK(bench.scene.LocalBounds(1).extent == bench.mesh.bounds.extent);
}

// 갱신한 프레임의 이전 값은 앞 프레임의 값이고, 다음 프레임에 지금 값과 같아진다.
TEST(SplineMesh_PreviousCurveFollowsUpdates) {
    SplineBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.AddOne(SplineAddOf(0, Mat4d::Identity(), BentSpline(400.0f))));
    REQUIRE(bench.Idle());
    CHECK(bench.scene.DirtyRows().IsEmpty());

    const uint64 shape = bench.scene.ShapeFrame(0);
    // 한 packet에 둘이면 뒤가 이기고, 이전 값은 프레임 시작의 값이다.
    const RenderSplineMeshUpdate twice[] = {SplineUpdateOf(0, BentSpline(500.0f)),
                                            SplineUpdateOf(0, BentSpline(600.0f))};
    SceneChangeList bending;
    bending.splineMeshUpdates = twice;
    REQUIRE(bench.Apply(bending));
    CHECK(*bench.scene.SplineMesh(0) == BentSpline(600.0f));
    CHECK(*bench.scene.PreviousSplineMesh(0) == BentSpline(400.0f));
    CHECK(bench.scene.IsSplineMeshMoving(0) && render::IsInstanceMoving(bench.scene, 0));
    CHECK(bench.scene.LocalBounds(0).extent == BentBounds(600.0f).extent);
    CHECK(bench.scene.WorldBounds(0).origin == BentBounds(600.0f).center);
    CHECK(bench.scene.DirtyRows().Size() == 1);
    // 그림자 캐시는 모양 프레임을 본다.
    CHECK(bench.scene.ShapeFrame(0) == bench.frame && bench.frame > shape);

    REQUIRE(bench.Bend(0, BentSpline(700.0f)));
    CHECK(*bench.scene.PreviousSplineMesh(0) == BentSpline(600.0f));

    REQUIRE(bench.Idle());
    CHECK(*bench.scene.PreviousSplineMesh(0) == BentSpline(700.0f));
    CHECK(!bench.scene.IsSplineMeshMoving(0) && !render::IsInstanceMoving(bench.scene, 0));
    CHECK(bench.scene.DirtyRows().Size() == 1);
    REQUIRE(bench.Idle());
    CHECK(bench.scene.DirtyRows().IsEmpty());
}

// 새 인스턴스와 이어지지 않는 이동은 휘는 움직임도 남기지 않는다.
TEST(SplineMesh_ResetsLeaveNoMotion) {
    SplineBench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd add = SplineAddOf(0, Mat4d::Identity(), BentSpline(400.0f));
    const RenderSplineMeshUpdate first = SplineUpdateOf(0, BentSpline(450.0f));
    SceneChangeList adding;
    adding.adds = Span<const RenderInstanceAdd>(&add, 1);
    adding.splineMeshUpdates = Span<const RenderSplineMeshUpdate>(&first, 1);
    REQUIRE(bench.Apply(adding));
    CHECK(*bench.scene.SplineMesh(0) == BentSpline(450.0f));
    CHECK(!bench.scene.IsSplineMeshMoving(0));

    const RenderInstanceTransform jump{InstanceId(0), TranslationOf(9000.0), Vec3d(), true};
    const RenderSplineMeshUpdate second = SplineUpdateOf(0, BentSpline(800.0f));
    SceneChangeList jumping;
    jumping.transforms = Span<const RenderInstanceTransform>(&jump, 1);
    jumping.splineMeshUpdates = Span<const RenderSplineMeshUpdate>(&second, 1);
    REQUIRE(bench.Apply(jumping));
    CHECK(*bench.scene.SplineMesh(0) == BentSpline(800.0f));
    CHECK(!bench.scene.IsSplineMeshMoving(0) && !render::IsInstanceMoving(bench.scene, 0));

    // 이어지는 이동은 남긴다.
    const RenderInstanceTransform slide{InstanceId(0), TranslationOf(9000.0), Vec3d(), false};
    const RenderSplineMeshUpdate third = SplineUpdateOf(0, BentSpline(900.0f));
    SceneChangeList sliding;
    sliding.transforms = Span<const RenderInstanceTransform>(&slide, 1);
    sliding.splineMeshUpdates = Span<const RenderSplineMeshUpdate>(&third, 1);
    REQUIRE(bench.Apply(sliding));
    CHECK(bench.scene.IsSplineMeshMoving(0));
    CHECK(*bench.scene.PreviousSplineMesh(0) == BentSpline(800.0f));

    // 같은 자리에 새로 넣은 인스턴스는 앞 인스턴스의 곡선을 잇지 않는다.
    const render::RenderInstanceId old = InstanceId(0);
    const RenderInstanceAdd again =
        SplineAddOf(0, Mat4d::Identity(), BentSpline(300.0f), renderer_test::PlainInstanceFlags, 2);
    SceneChangeList replacing;
    replacing.removes = Span<const render::RenderInstanceId>(&old, 1);
    replacing.adds = Span<const RenderInstanceAdd>(&again, 1);
    REQUIRE(bench.Apply(replacing));
    CHECK(*bench.scene.PreviousSplineMesh(0) == BentSpline(300.0f));
    CHECK(!bench.scene.IsSplineMeshMoving(0));
    REQUIRE(bench.Idle());
    CHECK(!bench.scene.IsSplineMeshMoving(0));
}

// 지키지 않은 값은 세고 버린다. 앞의 값은 그대로다.
TEST(SplineMesh_BadValuesAreIgnored) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SplineBench bench;
    REQUIRE(bench.ready);
    RenderSplineMeshDesc broken = BentSpline(400.0f);
    broken.endRoll = platform::PlatformMath::QuietNaN<float>();
    RenderInstanceAdd badBounds = SplineAddOf(1, Mat4d::Identity(), BentSpline(400.0f));
    badBounds.desc.localBounds.extent.y = -1.0;
    const RenderInstanceAdd adds[] = {SplineAddOf(0, Mat4d::Identity(), broken), badBounds,
                                      SplineAddOf(2, Mat4d::Identity(), BentSpline(400.0f)),
                                      InstanceAddOf(3, Mat4d::Identity(),
                                                    renderer_test::PlainInstanceFlags,
                                                    SplineBench::MeshId)};
    REQUIRE(bench.AddAll(adds));
    CHECK(bench.scene.LiveCount() == 2 && bench.scene.ContractViolations() == 2);

    RenderSplineMeshUpdate updates[] = {
        SplineUpdateOf(2, broken), SplineUpdateOf(2, BentSpline(500.0f)),
        SplineUpdateOf(2, BentSpline(500.0f), 5), SplineUpdateOf(3, BentSpline(500.0f)),
        SplineUpdateOf(7, BentSpline(500.0f))};
    updates[1].localBounds.sphereRadius = platform::PlatformMath::Infinity<double>();
    SceneChangeList changes;
    changes.splineMeshUpdates = updates;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.ContractViolations() == 7);
    CHECK(logs.Count(LogLevel::Error, ViolationTemplate) == 7);
    CHECK(*bench.scene.SplineMesh(2) == BentSpline(400.0f));
    CHECK(!bench.scene.IsSplineMeshMoving(2) && bench.scene.DirtyRows().IsEmpty());
    CHECK(bench.scene.LocalBounds(2).extent == BentBounds(400.0f).extent);
}

// 앞뒤는 변환의 행렬식과 시작 자리의 거울상이 함께 정한다. 곡선만 바뀌어도 다시 정한다.
TEST(SplineMesh_CullFollowsBothMirrors) {
    SplineBench bench;
    REQUIRE(bench.ready);
    uint32 index = 0;
    for (const bool matrixMirrored : {false, true}) {
        const Mat4d matrix =
            matrixMirrored ? Mat4d::Scale(Vec3d(1.0, -1.0, 1.0)) : Mat4d::Identity();
        for (uint32 signs = 0; signs < 8; ++signs) {
            RenderSplineMeshDesc spline = BentSpline(400.0f);
            spline.startScale =
                Vec2((signs & 1u) != 0 ? -1.0f : 1.0f, (signs & 2u) != 0 ? -2.0f : 2.0f);
            // 끝 배율의 부호는 보지 않는다(시작 자리를 따른다).
            spline.endScale = Vec2(-1.0f, 1.0f);
            spline.meshRange = (signs & 4u) != 0 ? -20.0f : 20.0f;
            const bool curveMirrored =
                ((signs & 1u) != 0) != ((signs & 2u) != 0) != ((signs & 4u) != 0);
            CHECK(render::IsSplineMeshStartMirrored(spline) == curveMirrored);
            const graphics::CullMode expected = matrixMirrored != curveMirrored
                                                    ? graphics::CullMode::Front
                                                    : graphics::CullMode::Back;
            // 처음부터 그 곡선인 행과, 곧은 곡선에서 바꾼 행이 같다.
            const RenderInstanceAdd adds[] = {SplineAddOf(index, matrix, spline),
                                              SplineAddOf(index + 1, matrix, BentSpline(400.0f))};
            REQUIRE(bench.AddAll(adds));
            CHECK(CullsBy(bench, index, expected));
            REQUIRE(bench.Bend(index + 1, spline));
            CHECK(CullsBy(bench, index + 1, expected));
            index += 2;
        }
    }

    // 배율 0은 뒤집지 않는다.
    RenderSplineMeshDesc flat = BentSpline(400.0f);
    flat.startScale = Vec2(0.0f, 1.0f);
    CHECK(!render::IsSplineMeshStartMirrored(flat));
    flat.startScale = Vec2(-0.0f, 1.0f);
    CHECK(!render::IsSplineMeshStartMirrored(flat));
}

// 셰이더 배치의 칸마다 값이 맞는 자리에 있다.
TEST(SplineMesh_PacksEveryValue) {
    RenderSplineMeshDesc spline;
    spline.startPosition = Vec3(1.0f, 2.0f, 3.0f);
    spline.startRoll = 4.0f;
    spline.endPosition = Vec3(5.0f, 6.0f, 7.0f);
    spline.endRoll = 8.0f;
    spline.startTangent = Vec3(9.0f, 10.0f, 11.0f);
    spline.meshLow = 12.0f;
    spline.endTangent = Vec3(13.0f, 14.0f, 15.0f);
    spline.meshRange = 16.0f;
    spline.startScale = Vec2(17.0f, 18.0f);
    spline.endScale = Vec2(19.0f, 20.0f);
    spline.startOffset = Vec2(21.0f, 22.0f);
    spline.endOffset = Vec2(23.0f, 24.0f);
    spline.upDirection = Vec3(25.0f, 26.0f, 27.0f);
    spline.forwardAxis = render::RenderSplineMeshAxis::Z;
    spline.smoothInterpolation = true;
    spline.minRatio = 29.0f;
    spline.maxRatio = 30.0f;
    spline.polyteClusterBoundsScale = 31.0f;
    spline.polyteMaxStretch = 33.0f;
    spline.polyteErrorScale = 34.0f;
    spline.polyteBulge = 35.0f;
    shader::ShaderFloat4 packed[render::SplineMeshFloat4Count];
    render::PackSplineMesh(spline, packed);
    for (uint32 row = 0; row < render::SplineMeshFloat4Count; ++row) {
        const float first = static_cast<float>(row * 4 + 1);
        // 위 방향의 네째 칸은 축 2와 smoothstep 4이고, 마지막 두 행의 네째 칸은 비었다.
        const bool isUnused = row >= render::SplineMeshRatioFloat4;
        const float last = row == render::SplineMeshUpFloat4 ? 6.0f
                           : isUnused                        ? 0.0f
                                                             : first + 3.0f;
        CHECK(packed[row].x == first && packed[row].y == first + 1.0f &&
              packed[row].z == first + 2.0f && packed[row].w == last);
    }

    CHECK(render::IsFiniteSplineMesh(spline));
    float* const values[] = {&spline.startPosition.x,  &spline.endPosition.y,
                             &spline.startTangent.z,   &spline.endTangent.x,
                             &spline.startScale.y,     &spline.endScale.x,
                             &spline.startOffset.y,    &spline.endOffset.x,
                             &spline.startRoll,        &spline.endRoll,
                             &spline.upDirection.z,    &spline.meshLow,
                             &spline.meshRange,        &spline.minRatio,
                             &spline.maxRatio,         &spline.polyteClusterBoundsScale,
                             &spline.polyteMaxStretch, &spline.polyteErrorScale,
                             &spline.polyteBulge};
    for (float* const value : values) {
        const float kept = *value;
        *value = platform::PlatformMath::Infinity<float>();
        CHECK(!render::IsFiniteSplineMesh(spline));
        *value = kept;
    }

    CHECK(render::IsFiniteSplineMesh(spline));
}

// 할당에 실패한 적용은 장면을 바꾸지 않고, 다시 부르면 끝난다.
TEST(SplineMesh_FailedApplyChangesNothing) {
    SplineBench tables;
    REQUIRE(tables.ready);
    const RenderInstanceAdd adds[] = {SplineAddOf(0, Mat4d::Identity(), BentSpline(400.0f)),
                                      SplineAddOf(1, Mat4d::Identity(), BentSpline(500.0f))};
    const RenderSplineMeshUpdate update = SplineUpdateOf(1, BentSpline(600.0f));
    SceneChangeList changes;
    changes.adds = adds;
    changes.splineMeshUpdates = Span<const RenderSplineMeshUpdate>(&update, 1);
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= 200 && !finished; ++attempt) {
        test::NFailAllocator failing(tables.allocator);
        render::RenderScene scene(failing, render::RenderSceneId{9, 4, 0});
        failing.FailOnAttempt(attempt);
        finished = scene.ApplyInstanceChanges(changes, tables.meshes, tables.materials, 1).IsOk();
        failing.DisableFailure();
        if (!finished) {
            ++failures;
            CHECK(scene.LiveCount() == 0);
            REQUIRE(scene.ApplyInstanceChanges(changes, tables.meshes, tables.materials, 1));
        }

        REQUIRE(scene.LiveCount() == 2);
        CHECK(*scene.SplineMesh(0) == BentSpline(400.0f));
        CHECK(*scene.SplineMesh(1) == BentSpline(600.0f));
        scene.Clear(tables.meshes, tables.materials);
    }

    CHECK(finished && failures > 2);
}

} // namespace spline_mesh_scene_tests_file
