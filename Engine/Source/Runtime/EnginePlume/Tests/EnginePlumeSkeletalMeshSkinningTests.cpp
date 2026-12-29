#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <EnginePlume/PlumeSkeletalMeshSkinningMode.h>
#include <EnginePlume/PlumeSkeletalMeshSourceMode.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <TestSupport/Test.h>

#include "EnginePlumeSkeletalMeshWorld.h"

// PU8g4b 공유 skinning 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절 "공유 skinning", 9.21.5절).
// PoseableMeshComponent 뼈 값을 직접 쓰고 World를 돌려 PlumeSkinningDataCache 항목의
// 등록·셈·해제·tick·메시 교체를 본다. 행렬·PreSkin 정점 값(표면 함수)은 PU8g4c 시험이 본다.
namespace engine_plume_skeletal_mesh_skinning_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_skeletal_mesh_world_test;
using Mode = PlumeSkeletalMeshSourceMode;
using Skinning = PlumeSkeletalMeshSkinningMode;

// Body LOD의 boneMap 길이(뼈 다섯 전부)다.
constexpr usize BodyBoneMap = static_cast<usize>(SceneBoneCount - 1);

// 메시 Body를 쓰는 Poseable 컴포넌트 둘과 효과 하나다.
struct SkinningScene {
    SkinningScene() noexcept {
        ready = rig.ready;
        if (!ready) {
            return;
        }

        const ObjectHandle actor = rig.SpawnActor();
        const ObjectHandle other = rig.SpawnActor();
        body = rig.AddPoseable(actor, MeshBody);
        twin = rig.AddPoseable(other, MeshBody);
        ready = !body.IsNull() && !twin.IsNull() && rig.SettleAndTick() && rig.Loaded(body) &&
                rig.Loaded(twin);
        instance = ready ? rig.AddEffect(ObjectHandle{}) : nullptr;
        ready = ready && instance != nullptr;
    }

    // component를 원천 컴포넌트로 쓰는 설정이다(LOD lod).
    SkeletalMeshPortSettings Settings(ObjectHandle component, Skinning skinning,
                                      int32 lod = -1) noexcept {
        SkeletalMeshPortSettings settings = SkinnedSettings(rig, Mode::Source, 0, skinning);
        settings.sourceComponent = component;
        settings.wholeMeshLod = lod;
        return settings;
    }

    SkeletalMeshWorldRig rig;
    ObjectHandle body;
    ObjectHandle twin;
    PlumeSystemInstance* instance = nullptr;
    bool ready = false;
};

bool SameTranslation(const Transform3f& value, const Vec3& expected) noexcept {
    return value.translation.x == expected.x && value.translation.y == expected.y &&
           value.translation.z == expected.z;
}

// 같은 컴포넌트를 읽는 인스턴스 둘은 항목 하나를 같이 쥐고(LOD 사용자 둘, 행렬 길이 = boneMap),
// 같은 메시를 쓰는 다른 컴포넌트는 항목이 따로다. 마지막 사용자가 놓으면 그 LOD 행렬이 비고, 모두
// 놓으면 항목이 사라진다.
TEST(EnginePlumeSkeletalMeshSkinning_SharedEntry) {
    SkinningScene scene;
    REQUIRE(scene.ready);
    PlumeSkinningDataCache& cache = scene.rig.Cache();
    {
        SkinnedPortInstance first(scene.rig.allocator,
                                  scene.Settings(scene.body, Skinning::SkinOnTheFly),
                                  scene.instance);
        SkinnedPortInstance second(scene.rig.allocator,
                                   scene.Settings(scene.body, Skinning::SkinOnTheFly),
                                   scene.instance);
        REQUIRE((first.MeshValid() && second.MeshValid()));
        REQUIRE(first.State().skinning);
        CHECK(first.State().skinning.Get() == second.State().skinning.Get());
        CHECK(first.State().skinningMode == Skinning::SkinOnTheFly);
        CHECK(first.State().registeredLod == BodyLodCount - 1);
        CHECK(first.State().registeredMatrix);
        CHECK(!first.State().registeredPreSkin);
        CHECK(cache.LiveCount() == 1);

        const PlumeSkinningData& data = *first.State().skinning;
        CHECK(data.component == scene.body);
        CHECK(data.valid);
        REQUIRE(data.lods.Size() == static_cast<usize>(BodyLodCount));
        REQUIRE(data.componentSpace[data.Current()].Size() == static_cast<usize>(SceneBoneCount));
        const PlumeSkinningLod& lod = data.lods[1];
        CHECK(lod.matrixUsers == 2);
        CHECK(lod.preSkinUsers == 0);
        CHECK(lod.matrices[data.Current()].Size() == BodyBoneMap);
        CHECK(data.lods[0].matrixUsers == 0);
        CHECK(data.lods[0].matrices[data.Current()].IsEmpty());

        {
            SkinnedPortInstance other(scene.rig.allocator,
                                      scene.Settings(scene.twin, Skinning::SkinOnTheFly),
                                      scene.instance);
            REQUIRE(other.State().skinning);
            CHECK(other.State().skinning.Get() != first.State().skinning.Get());
            CHECK(cache.LiveCount() == 2);
        }

        CHECK(cache.LiveCount() == 1);
        first.Destroy();
        CHECK(lod.matrixUsers == 1);
        CHECK(lod.matrices[data.Current()].Size() == BodyBoneMap);
        // 둘째 LOD 사용자: 등록 때 그 LOD 행렬을 바로 채운다(같은 프레임 VM이 빈 배열을 읽지 않음).
        SkinnedPortInstance closer(scene.rig.allocator,
                                   scene.Settings(scene.body, Skinning::SkinOnTheFly, 0),
                                   scene.instance);
        REQUIRE(closer.State().skinning.Get() == &data);
        CHECK(closer.State().registeredLod == 0);
        CHECK(data.lods[0].matrixUsers == 1);
        CHECK(data.lods[0].matrices[data.Current()].Size() == BodyBoneMap);
        closer.Destroy();
        CHECK(data.lods[0].matrixUsers == 0);
        CHECK(data.lods[0].matrices[data.Current()].IsEmpty());
        CHECK(data.lods[0].matrices[data.Previous()].IsEmpty());
    }

    CHECK(cache.LiveCount() == 0);
}

// PreSkin: LOD PreSkin 사용자·정점 소스(lease 복제)·지금·이전 정점 배열(정점 수 길이)을 잡고,
// 마지막 PreSkin 사용자가 놓으면 정점 소스와 배열을 놓는다(행렬 사용자는 남는다). None 모드는
// 항목을 얻지 않는다.
TEST(EnginePlumeSkeletalMeshSkinning_PreSkinAndNone) {
    SkinningScene scene;
    REQUIRE(scene.ready);
    PlumeSkinningDataCache& cache = scene.rig.Cache();
    {
        SkinnedPortInstance none(scene.rig.allocator, scene.Settings(scene.body, Skinning::None),
                                 scene.instance);
        REQUIRE(none.MeshValid());
        CHECK(!none.State().skinning);
        CHECK(none.State().skinningMode == Skinning::None);
        CHECK(none.State().registeredLod == -1);
        CHECK(cache.LiveCount() == 0);
    }

    SkinnedPortInstance matrix(scene.rig.allocator,
                               scene.Settings(scene.body, Skinning::SkinOnTheFly), scene.instance);
    SkinnedPortInstance pre(scene.rig.allocator, scene.Settings(scene.body, Skinning::PreSkin),
                            scene.instance);
    REQUIRE((matrix.State().skinning && pre.State().skinning));
    CHECK(pre.State().skinningMode == Skinning::PreSkin);
    CHECK(pre.State().registeredPreSkin);
    CHECK(pre.State().registeredMatrix);
    const PlumeSkinningData& data = *pre.State().skinning;
    const PlumeSkinningLod& lod = data.lods[1];
    CHECK(lod.matrixUsers == 2);
    CHECK(lod.preSkinUsers == 1);
    CHECK(lod.vertices.HasValue());
    CHECK(lod.lease.IsValid());
    for (uint32 side = 0; side < 2; ++side) {
        CHECK(lod.preSkinned.positions[side].Size() == BodyLod1Vertices);
        CHECK(lod.preSkinned.tangentZ[side].Size() == BodyLod1Vertices);
    }

    pre.Destroy();
    CHECK(lod.preSkinUsers == 0);
    CHECK(lod.matrixUsers == 1);
    CHECK(!lod.vertices.HasValue());
    CHECK(!lod.lease.IsValid());
    CHECK(lod.preSkinned.positions[0].IsEmpty());
    CHECK(lod.preSkinned.positions[1].IsEmpty());
}

// tick: 컴포넌트 뼈 값을 바꾸고 World를 돌리면 항목의 지금 값이 새 component 공간 값(컴포넌트와
// 같음)이고 이전 값이 옛 값이다. 프레임에 한 번 tick한다(tickedFrame = 프레임 번호).
TEST(EnginePlumeSkeletalMeshSkinning_Tick) {
    SkinningScene scene;
    REQUIRE(scene.ready);
    SkinnedPortInstance port(scene.rig.allocator,
                             scene.Settings(scene.body, Skinning::SkinOnTheFly), scene.instance);
    REQUIRE(port.State().skinning);
    const PlumeSkinningData& data = *port.State().skinning;
    const usize leg = static_cast<usize>(BoneLeg);
    CHECK(SameTranslation(data.componentSpace[data.Current()][leg], Vec3(0.0f, 0.0f, -10.0f)));

    REQUIRE(scene.rig.PoseBone(scene.body, "leg", Vec3d(0.0, 0.0, -30.0)));
    REQUIRE(scene.rig.Tick());
    CHECK(data.tickedFrame == scene.rig.plume->FrameIndex());
    CHECK(SameTranslation(data.componentSpace[data.Current()][leg], Vec3(0.0f, 0.0f, -30.0f)));
    CHECK(SameTranslation(data.componentSpace[data.Previous()][leg], Vec3(0.0f, 0.0f, -10.0f)));
    const Transform3f component = scene.rig.ComponentBone(scene.body, BoneLeg);
    CHECK(SameTranslation(data.componentSpace[data.Current()][leg], component.translation));

    // 바꾸지 않은 프레임: 지금·이전이 같은 값이 된다.
    REQUIRE(scene.rig.Tick());
    CHECK(SameTranslation(data.componentSpace[data.Current()][leg], Vec3(0.0f, 0.0f, -30.0f)));
    CHECK(SameTranslation(data.componentSpace[data.Previous()][leg], Vec3(0.0f, 0.0f, -30.0f)));
    CHECK(!port.Tick());
}

// 컴포넌트 메시 교체: 사본이 바뀐 뒤 항목 tick은 건너뛰고(옛 값 유지·valid 거짓 — assert 없음),
// 인스턴스 tick이 다시 만들기를 요청하며, 다시 만든 인스턴스는 새 항목(새 사본)으로 옮기고 옛
// 항목은 사라진다.
TEST(EnginePlumeSkeletalMeshSkinning_MeshSwap) {
    SkinningScene scene;
    REQUIRE(scene.ready);
    PlumeSkinningDataCache& cache = scene.rig.Cache();
    SkinnedPortInstance port(scene.rig.allocator,
                             scene.Settings(scene.body, Skinning::SkinOnTheFly), scene.instance);
    REQUIRE(port.State().skinning);
    const PlumeSkinningData* before = port.State().skinning.Get();
    const uint64 generation = before->meshGeneration;
    REQUIRE(scene.rig.SetMesh(scene.body, MeshSmall));
    REQUIRE(scene.rig.SettleAndTick());
    const SharedPtr<const SkinnedMeshShared> swapped = scene.rig.LoadedCopy(scene.body);
    REQUIRE(swapped);
    REQUIRE(swapped.Get() != before->mesh.Get());
    // 사본이 바뀐 뒤의 프레임: 항목 tick은 건너뛰고(tickedFrame은 이 프레임) valid가 거짓이다.
    REQUIRE(scene.rig.Tick());
    CHECK(before->tickedFrame == scene.rig.plume->FrameIndex());
    CHECK(!before->valid);
    CHECK(port.Tick());
    port.Rebuild();
    REQUIRE(port.MeshValid());
    CHECK(port.Found(scene.body, MeshSmall));
    REQUIRE(port.State().skinning);
    CHECK(port.State().skinning->meshGeneration != generation);
    CHECK(port.State().skinning->lods.Size() == 1);
    CHECK(cache.LiveCount() == 1);
}

// PreSkin 항목도 프레임마다 tick하고(정점 배열 길이 유지), 인스턴스를 지우면 항목이 사라진다.
TEST(EnginePlumeSkeletalMeshSkinning_PreSkinTick) {
    SkinningScene scene;
    REQUIRE(scene.ready);
    {
        SkinnedPortInstance port(scene.rig.allocator, scene.Settings(scene.body, Skinning::PreSkin),
                                 scene.instance);
        REQUIRE(port.State().skinning);
        const PlumeSkinningData& data = *port.State().skinning;
        REQUIRE(scene.rig.Tick());
        CHECK(data.tickedFrame == scene.rig.plume->FrameIndex());
        CHECK(data.lods[1].preSkinned.positions[data.Current()].Size() == BodyLod1Vertices);
        CHECK(data.lods[1].preSkinned.positions[data.Previous()].Size() == BodyLod1Vertices);
    }

    CHECK(scene.rig.Cache().LiveCount() == 0);
}

} // namespace engine_plume_skeletal_mesh_skinning_tests_file
