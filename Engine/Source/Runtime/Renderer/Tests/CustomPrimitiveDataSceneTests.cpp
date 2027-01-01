#include "../../RenderBase/Tests/CapturedLogs.h"
#include "CustomPrimitiveDataBench.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Renderer/InstanceBatches.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "../Private/VoxelRowKeys.h"

// custom primitive data의 장면 행 시험이다(Docs/Design/Renderer 58.2·58.4·58.6절, 58.9절 시험 1).
using namespace rocks;

namespace custom_primitive_data_scene_tests_file {

using render::RenderCustomPrimitiveDataUpdate;
using render::RenderInstanceAdd;
using render::RenderInstanceTransform;
using render::RenderMaxCustomPrimitiveData;
using render::RowCustomPrimitiveData;
using render::SceneChangeList;
using render::testing::CapturedLogs;
using renderer_test::CustomDataBench;
using renderer_test::InstanceId;

constexpr const char* ViolationTemplate =
    "Render scene {Command} ignored for instance {Index}:{Generation}: {Reason}";

constexpr Span<const float> None;

TEST(CustomPrimitiveData_RecordCleansItsValues) {
    RowCustomPrimitiveData data;
    CHECK(data.IsEmpty() && data.Hash() == 0);

    // 비유한 값은 0이고, 뒤의 0은 없는 값과 같다.
    const float broken[] = {platform::PlatformMath::QuietNaN<float>(), 2.0f,
                            platform::PlatformMath::Infinity<float>(), 0.0f};
    const float clean[] = {0.0f, 2.0f};
    data.Reset(broken, 1);
    CHECK(CustomDataBench::Same(data.Current(), clean));
    CHECK(CustomDataBench::Same(data.Previous(), clean));
    const uint64 hash = data.Hash();
    CHECK(hash != 0 && !data.Update(clean, 2) && data.Hash() == hash);

    // 37번째 값부터 버린다.
    float many[RenderMaxCustomPrimitiveData + 4];
    for (float& value : many) {
        value = 3.0f;
    }

    CHECK(data.Update(many, 2));
    CHECK(data.Current().Size() == RenderMaxCustomPrimitiveData && data.Hash() != hash);
    many[RenderMaxCustomPrimitiveData] = 9.0f;
    CHECK(!data.Update(many, 2));

    // 같은 값이 다른 번호에 있으면 해시가 다르다.
    RowCustomPrimitiveData moved;
    const float shifted[] = {2.0f, 0.0f};
    moved.Reset(shifted, 1);
    CHECK(moved.Hash() != hash);

    CHECK(data.Update(None, 3) && data.Hash() == 0 && !data.IsEmpty());
    CHECK(data.Settle(4) && data.IsEmpty() && !data.Settle(5));
}

TEST(CustomPrimitiveData_RowKeepsItsValues) {
    CustomDataBench bench;
    REQUIRE(bench.ready);
    const float values[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
    const RenderInstanceAdd adds[] = {bench.WithValues(0, values), bench.WithValues(1, None)};
    REQUIRE(bench.AddAll(adds));
    CHECK(bench.Holds(0, values, values));
    CHECK(bench.scene.CustomPrimitiveData(1) == nullptr);
    CHECK(bench.scene.CustomPrimitiveDataHash(0) != 0 &&
          bench.scene.CustomPrimitiveDataHash(1) == 0);

    // 값이 없던 행도 나중에 받는다. 그 전의 값은 0이다.
    const float late[] = {7.0f};
    REQUIRE(bench.Send(1, late));
    CHECK(bench.Holds(1, late, None));

    // 지운 행은 값이 없다.
    REQUIRE(bench.RemoveOne(0));
    CHECK(bench.scene.CustomPrimitiveData(0) == nullptr);
}

// 갱신한 프레임의 이전 값은 앞 프레임의 값이고, 다음 프레임에 지금 값과 같아진다.
TEST(CustomPrimitiveData_PreviousValuesFollowUpdates) {
    CustomDataBench bench;
    REQUIRE(bench.ready);
    const float first[] = {1.0f};
    const float second[] = {2.0f};
    const float third[] = {3.0f};
    REQUIRE(bench.AddOne(bench.WithValues(0, first)));
    REQUIRE(bench.Idle());
    CHECK(bench.scene.DirtyRows().IsEmpty());

    // 한 packet에 둘이면 뒤가 이기고, 이전 값은 프레임 시작의 값이다.
    const RenderCustomPrimitiveDataUpdate twice[] = {{InstanceId(0), second},
                                                     {InstanceId(0), third}};
    SceneChangeList changes;
    changes.customPrimitiveDataUpdates = twice;
    CHECK(render::HasDrawnSceneChanges(changes) && render::HasSceneChanges(changes));
    REQUIRE(bench.Apply(changes));
    CHECK(bench.Holds(0, third, first) && bench.scene.DirtyRows().Size() == 1);
    // 값이 바뀐 것만으로 움직인 물체가 되지 않는다.
    CHECK(!render::IsInstanceMoving(bench.scene, 0));

    REQUIRE(bench.Send(0, second));
    CHECK(bench.Holds(0, second, third));
    // 같은 값을 다시 보낸 프레임에는 이전 값만 따라온다.
    REQUIRE(bench.Send(0, second));
    CHECK(bench.Holds(0, second, second) && bench.scene.DirtyRows().Size() == 1);
    REQUIRE(bench.Send(0, second));
    CHECK(bench.scene.DirtyRows().IsEmpty());

    REQUIRE(bench.Send(0, None));
    CHECK(bench.Holds(0, None, second));
    REQUIRE(bench.Idle());
    CHECK(bench.scene.CustomPrimitiveData(0) == nullptr && bench.scene.DirtyRows().Size() == 1);
    REQUIRE(bench.Idle());
    CHECK(bench.scene.DirtyRows().IsEmpty());
}

// 새 인스턴스와 이어지지 않는 이동은 이전 값을 남기지 않는다.
TEST(CustomPrimitiveData_ResetsLeaveNoMotion) {
    CustomDataBench bench;
    REQUIRE(bench.ready);
    const float first[] = {1.0f};
    const float second[] = {2.0f};
    const float third[] = {3.0f};
    const RenderInstanceAdd add = bench.WithValues(0, first);
    const RenderCustomPrimitiveDataUpdate toSecond{InstanceId(0), second};
    SceneChangeList adding;
    adding.adds = Span<const RenderInstanceAdd>(&add, 1);
    adding.customPrimitiveDataUpdates = Span<const RenderCustomPrimitiveDataUpdate>(&toSecond, 1);
    REQUIRE(bench.Apply(adding));
    CHECK(bench.Holds(0, second, second));

    const RenderCustomPrimitiveDataUpdate toThird{InstanceId(0), third};
    RenderInstanceTransform move{InstanceId(0), renderer_test::TranslationOf(9000.0), Vec3d(),
                                 true};
    SceneChangeList moving;
    moving.transforms = Span<const RenderInstanceTransform>(&move, 1);
    moving.customPrimitiveDataUpdates = Span<const RenderCustomPrimitiveDataUpdate>(&toThird, 1);
    REQUIRE(bench.Apply(moving));
    CHECK(bench.Holds(0, third, third));

    // 이어지는 이동은 남긴다.
    move.teleport = false;
    moving.customPrimitiveDataUpdates = Span<const RenderCustomPrimitiveDataUpdate>(&toSecond, 1);
    REQUIRE(bench.Apply(moving));
    CHECK(bench.Holds(0, second, third));

    // 같은 자리에 새로 넣은 인스턴스는 앞 인스턴스의 값을 잇지 않는다.
    const render::RenderInstanceId old = InstanceId(0);
    const RenderInstanceAdd again = bench.WithValues(0, None, 2);
    SceneChangeList replacing;
    replacing.removes = Span<const render::RenderInstanceId>(&old, 1);
    replacing.adds = Span<const RenderInstanceAdd>(&again, 1);
    REQUIRE(bench.Apply(replacing));
    CHECK(bench.scene.CustomPrimitiveData(0) == nullptr);
    REQUIRE(bench.Idle());
    CHECK(bench.scene.CustomPrimitiveData(0) == nullptr);
}

// 살아 있지 않은 물체의 갱신은 세고 버린다.
TEST(CustomPrimitiveData_UnknownInstancesAreIgnored) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    CustomDataBench bench;
    REQUIRE(bench.ready);
    const float values[] = {1.0f};
    REQUIRE(bench.AddOne(bench.WithValues(0, values)));
    const RenderCustomPrimitiveDataUpdate updates[] = {
        {InstanceId(0, 5), None}, {InstanceId(7), values}, {render::RenderInstanceId{}, values}};
    SceneChangeList changes;
    changes.customPrimitiveDataUpdates = updates;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.ContractViolations() == 3);
    CHECK(logs.Count(LogLevel::Error, ViolationTemplate) == 3);
    CHECK(bench.Holds(0, values, values) && bench.scene.DirtyRows().IsEmpty());
}

// 그림자의 모양은 깊이가 머티리얼을 읽는 물체만 바뀐다.
TEST(CustomPrimitiveData_ReshapesOnlyMaterialShadows) {
    CustomDataBench bench;
    REQUIRE(bench.ready);
    const float first[] = {1.0f};
    const float second[] = {2.0f};
    RenderInstanceAdd adds[] = {bench.WithValues(0, first), bench.WithValues(1, first),
                                bench.WithValues(2, first), bench.WithValues(3, first)};
    adds[1].desc.sectionMaterials = renderer_test::CustomDataMaskedSections;
    adds[2].desc.sectionMaterials = renderer_test::CustomDataMaskedSections;
    adds[2].desc.shadowCacheBehavior = render::RenderShadowCacheBehavior::Rigid;
    adds[3].desc.sectionMaterials = renderer_test::CustomDataDisplacedSections;
    REQUIRE(bench.AddAll(adds));
    REQUIRE(bench.Idle());
    const uint64 added = bench.frame - 1;
    const RenderCustomPrimitiveDataUpdate updates[] = {{InstanceId(0), second},
                                                       {InstanceId(1), second},
                                                       {InstanceId(2), second},
                                                       {InstanceId(3), second}};
    SceneChangeList changes;
    changes.customPrimitiveDataUpdates = updates;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.ShapeFrame(0) == added && bench.scene.ShadowShapeFrame(0) == added);
    CHECK(bench.scene.ShapeFrame(1) == bench.frame &&
          bench.scene.ShadowShapeFrame(1) == bench.frame);
    // 스킨 정점과 같이 Rigid의 그림자는 그대로다.
    CHECK(bench.scene.ShapeFrame(2) == bench.frame && bench.scene.ShadowShapeFrame(2) == added);
    // 불투명해도 Polyte가 미는 표면은 값으로 모양이 바뀐다.
    CHECK(bench.scene.ShapeFrame(3) == bench.frame &&
          bench.scene.ShadowShapeFrame(3) == bench.frame);

    // 이전 값만 따라오는 프레임은 모양이 그대로다.
    const uint64 changed = bench.frame;
    REQUIRE(bench.Idle());
    CHECK(bench.scene.DirtyRows().Size() == 4 && bench.scene.ShapeFrame(1) == changed);
}

// 가상 텍스처의 그림은 값이 바뀐 물체의 자리만 다시 그린다.
TEST(CustomPrimitiveData_RepaintsVirtualTextures) {
    CustomDataBench bench;
    REQUIRE(bench.ready);
    const float first[] = {1.0f};
    const float second[] = {2.0f};
    RenderInstanceAdd add = bench.WithValues(0, first);
    add.desc.sectionMaterials = renderer_test::CustomDataPaintedSections;
    add.desc.virtualTexture.textures =
        Span<const render::RenderVirtualTextureId>(&renderer_test::CustomDataTexture, 1);
    REQUIRE(bench.AddOne(add));
    const auto repaints = [&bench]() noexcept {
        bench.scene.CollectVirtualTextureDamage(bench.materials.table);
        const bool any = !bench.scene.PendingVirtualTextureDamage().IsEmpty();
        bench.scene.PendingVirtualTextureDamage().Clear();
        return any;
    };
    CHECK(repaints());
    REQUIRE(bench.Idle());
    CHECK(!repaints());
    REQUIRE(bench.Send(0, second));
    CHECK(repaints());
    REQUIRE(bench.Send(0, second));
    CHECK(!repaints());
}

// voxel의 재질은 값을 따르고, 재질을 만들지 않으면 보지 않는다.
TEST(CustomPrimitiveData_RecolorsVoxels) {
    CustomDataBench bench;
    REQUIRE(bench.ready);
    const float first[] = {1.0f};
    const float second[] = {2.0f};
    REQUIRE(bench.AddOne(bench.WithValues(0, first)));
    const render::VoxelRowKeys before =
        render::MakeVoxelRowKeys(bench.scene, 0, &bench.materials.table);
    const render::VoxelRowKeys shape = render::MakeVoxelRowKeys(bench.scene, 0, nullptr);
    REQUIRE(bench.Send(0, second));
    const render::VoxelRowKeys after =
        render::MakeVoxelRowKeys(bench.scene, 0, &bench.materials.table);
    CHECK(after.materialKey != before.materialKey && after.sectionKey == before.sectionKey);
    CHECK(render::MakeVoxelRowKeys(bench.scene, 0, nullptr).materialKey == shape.materialKey);
}

// 할당에 실패한 적용은 장면을 바꾸지 않고, 다시 부르면 끝난다.
TEST(CustomPrimitiveData_FailedApplyChangesNothing) {
    CustomDataBench tables;
    REQUIRE(tables.ready);
    const float first[] = {1.0f};
    const float second[] = {2.0f};
    const RenderInstanceAdd adds[] = {tables.WithValues(0, first), tables.WithValues(1, None)};
    const RenderCustomPrimitiveDataUpdate update{InstanceId(1), second};
    SceneChangeList changes;
    changes.adds = adds;
    changes.customPrimitiveDataUpdates = Span<const RenderCustomPrimitiveDataUpdate>(&update, 1);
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
        CHECK(CustomDataBench::Same(scene.CustomPrimitiveData(0)->Current(), first));
        CHECK(CustomDataBench::Same(scene.CustomPrimitiveData(1)->Current(), second));
        scene.Clear(tables.meshes, tables.materials);
    }

    CHECK(finished && failures > 2);
}

} // namespace custom_primitive_data_scene_tests_file
