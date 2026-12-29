#include <AnimationRuntime/SkinningMatrix.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/PlumeSkeletalMeshSkinningMode.h>
#include <EnginePlume/PlumeSkeletalMeshSourceMode.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

#include "EnginePlumeDebugDrawSwitchAllocator.h"
#include "EnginePlumeSkeletalMeshWorld.h"

#include <string.h>

// PU8g4c 공유 skinning 캐시 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절 "공유 skinning", 9.21.5절 등록·tick).
// 컴포넌트는 로드할 때마다 새 사본을 만들어 World 틀로는 "tick을 건너뛴 옛 항목에 새 등록"이 생기지
// 않으므로, 등록 채움·할당 실패는 World 캐시와 따로 만든 캐시로 본다(World가 tick하지 않음 — 항목
// 무효는 tick 건너뜀과 같은 상태로 손으로 둔다). 메시 교체 뒤 첫 프레임·사본 해제·Unsupported 정점
// 창 PreSkin은 World 틀로 본다. lease 회수는 AssetManager Shutdown이 유일한 길이다(scope 없는
// lease·DuplicateLease 복제는 scope Revoke와 무관 — PU8g4c 리뷰 R).
namespace engine_plume_skeletal_mesh_skinning_cache_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_skeletal_mesh_world_test;
using plume_compiler_test::PlumeCompilerTestLogs;
using rocks::engine_plume_debug_draw_test::DebugDrawSwitchAllocator;
using Mode = PlumeSkeletalMeshSourceMode;
using Skinning = PlumeSkeletalMeshSkinningMode;

constexpr usize LegBone = static_cast<usize>(BoneLeg);
constexpr float LegRestZ = -10.0f;
constexpr float LegPosedZ = -30.0f;
constexpr StringView MeshLoadWarning =
    "Plume port SkeletalMeshPort of system {System} could not load mesh {Mesh} ({Error})";

bool SameMatrices(const Array<SkinningMatrix>& left, const Array<SkinningMatrix>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() ||
            memcmp(left.Data(), right.Data(), left.Size() * sizeof(SkinningMatrix)) == 0);
}

bool SamePose(const Array<Transform3f>& left, const Array<Transform3f>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize bone = 0; bone < left.Size(); ++bone) {
        if (left[bone].translation.x != right[bone].translation.x ||
            left[bone].translation.y != right[bone].translation.y ||
            left[bone].translation.z != right[bone].translation.z) {
            return false;
        }
    }

    return true;
}

// Body Poseable 컴포넌트 하나다.
struct CacheScene {
    CacheScene() noexcept {
        ready = rig.ready;
        if (!ready) {
            return;
        }

        body = rig.AddPoseable(rig.SpawnActor(), MeshBody);
        ready = !body.IsNull() && rig.SettleAndTick() && rig.Loaded(body);
        copy = ready ? rig.LoadedCopy(body) : SharedPtr<const SkinnedMeshShared>();
        ready = ready && static_cast<bool>(copy);
    }

    SkeletalMeshWorldRig rig;
    ObjectHandle body;
    SharedPtr<const SkinnedMeshShared> copy;
    bool ready = false;
};

// 등록 채움: tick을 건너뛴(valid 거짓) 옛 항목에 새 사용자가 등록하면 사용자가 있는 모든 LOD 행렬을
// 지금 뼈 값으로 다시 채우고 이전 = 지금이다(옛 값과 섞이지 않음 — M1 → M2 → M1). 등록은
// tickedFrame을 바꾸지 않는다.
TEST(EnginePlumeSkeletalMeshSkinningCache_RegisterRefill) {
    CacheScene scene;
    REQUIRE(scene.ready);
    PlumeSkinningDataCache cache(scene.rig.allocator);
    auto acquired = cache.Acquire(scene.body, scene.copy);
    REQUIRE(acquired);
    PlumeSkinningData& data = *acquired.Value();
    PlumeSkinningRequest distantLod;
    distantLod.lod = 1;
    PlumeSkinningUsage distantUsage;
    auto first = cache.Register(*scene.rig.world, data, distantLod, distantUsage);
    REQUIRE((first && first.Value()));
    CHECK(data.valid);
    CHECK(data.componentSpace[data.Current()][LegBone].translation.z == LegRestZ);
    CHECK(data.lods[1].matrices[data.Current()][LegBone].columns[2][3] == LegRestZ);

    // World(이 캐시를 tick하지 않음)를 돌려 컴포넌트 pose만 바꾼다. 항목은 tick을 건너뛴 상태로
    // 둔다.
    REQUIRE(scene.rig.PoseBone(scene.body, "leg", Vec3d(0.0, 0.0, LegPosedZ)));
    REQUIRE(scene.rig.Tick());
    data.valid = false;
    const uint64 ticked = data.tickedFrame;

    PlumeSkinningRequest closeLod;
    closeLod.lod = 0;
    PlumeSkinningUsage closeUsage;
    auto second = cache.Register(*scene.rig.world, data, closeLod, closeUsage);
    REQUIRE((second && second.Value()));
    CHECK(data.valid);
    CHECK(data.tickedFrame == ticked);
    CHECK(data.componentSpace[data.Current()][LegBone].translation.z == LegPosedZ);
    CHECK(SamePose(data.componentSpace[0], data.componentSpace[1]));
    for (usize lod = 0; lod < 2; ++lod) {
        const PlumeSkinningLod& entry = data.lods[lod];
        REQUIRE(entry.matrices[data.Current()].Size() > LegBone);
        CHECK(entry.matrices[data.Current()][LegBone].columns[2][3] == LegPosedZ);
        CHECK(SameMatrices(entry.matrices[0], entry.matrices[1]));
    }

    PlumeSkinningDataCache::Unregister(data, closeUsage);
    PlumeSkinningDataCache::Unregister(data, distantUsage);
    CHECK(data.lods[0].matrixUsers == 0);
    CHECK(data.lods[1].matrixUsers == 0);
}

// 한 프레임 한 번: 같은 프레임 번호로 TickEntry를 다시 부르면 아무것도 하지 않는다(지금 쪽·값
// 그대로). 다음 프레임 번호는 지금 쪽을 바꾸고 새 pose를 읽는다.
TEST(EnginePlumeSkeletalMeshSkinningCache_TickOncePerFrame) {
    CacheScene scene;
    REQUIRE(scene.ready);
    PlumeSkinningDataCache cache(scene.rig.allocator);
    auto acquired = cache.Acquire(scene.body, scene.copy);
    REQUIRE(acquired);
    PlumeSkinningData& data = *acquired.Value();
    PlumeSkinningRequest request;
    request.lod = 1;
    PlumeSkinningUsage usage;
    auto registered = cache.Register(*scene.rig.world, data, request, usage);
    REQUIRE((registered && registered.Value()));
    constexpr uint64 Frame = 1000;
    PlumeSkinningDataCache::TickEntry(*scene.rig.world, data, Frame);
    const uint32 side = data.Current();
    CHECK(data.tickedFrame == Frame);
    REQUIRE(scene.rig.PoseBone(scene.body, "leg", Vec3d(0.0, 0.0, LegPosedZ)));
    REQUIRE(scene.rig.Tick());
    PlumeSkinningDataCache::TickEntry(*scene.rig.world, data, Frame);
    CHECK(data.Current() == side);
    CHECK(data.componentSpace[side][LegBone].translation.z == LegRestZ);
    PlumeSkinningDataCache::TickEntry(*scene.rig.world, data, Frame + 1);
    CHECK(data.Current() != side);
    CHECK(data.componentSpace[data.Current()][LegBone].translation.z == LegPosedZ);
    CHECK(data.componentSpace[data.Previous()][LegBone].translation.z == LegRestZ);
    PlumeSkinningDataCache::Unregister(data, usage);
}

// 할당 실패: 항목 만들기와 첫 LOD 사용자의 행렬 크기 잡기가 실패하면 OutOfMemory이고 셈·배열은
// 그대로다(등록 기록 없음 — 해제가 셈을 0 아래로 내리지 않는다).
TEST(EnginePlumeSkeletalMeshSkinningCache_AllocationFailure) {
    CacheScene scene;
    REQUIRE(scene.ready);
    DebugDrawSwitchAllocator switching(scene.rig.allocator);
    PlumeSkinningDataCache cache(switching);
    switching.failing = true;
    auto refused = cache.Acquire(scene.body, scene.copy);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::OutOfMemory);
    CHECK(cache.LiveCount() == 0);

    switching.failing = false;
    auto acquired = cache.Acquire(scene.body, scene.copy);
    REQUIRE(acquired);
    PlumeSkinningData& data = *acquired.Value();
    PlumeSkinningRequest request;
    request.lod = 0;
    PlumeSkinningUsage usage;
    switching.failing = true;
    auto registered = cache.Register(*scene.rig.world, data, request, usage);
    switching.failing = false;
    REQUIRE(!registered);
    CHECK(registered.Error() == ErrorCode::OutOfMemory);
    CHECK(usage.lod == -1);
    CHECK(!usage.matrix);
    CHECK(data.lods[0].matrixUsers == 0);
    CHECK(data.lods[0].matrices[0].IsEmpty());
    CHECK(data.lods[0].matrices[1].IsEmpty());
    PlumeSkinningDataCache::Unregister(data, usage);
    CHECK(data.lods[0].matrixUsers == 0);

    auto retried = cache.Register(*scene.rig.world, data, request, usage);
    REQUIRE((retried && retried.Value()));
    CHECK(data.lods[0].matrixUsers == 1);
    PlumeSkinningDataCache::Unregister(data, usage);
}

// 메시 교체 뒤 새 항목의 첫 프레임은 이전 = 지금(속도 0)이다. 사본 해제(ClearLoadedSkinnedMesh)도
// 교체와 같은 길이다: 항목 tick이 건너뛰고(valid 거짓 — assert 없음) 인스턴스 tick이 다시 만들기를
// 요청한다.
TEST(EnginePlumeSkeletalMeshSkinningCache_SwapAndClear) {
    CacheScene scene;
    REQUIRE(scene.ready);
    PlumeSystemInstance* instance = scene.rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    SkeletalMeshPortSettings settings = SkinnedSettings(scene.rig, Mode::Source);
    settings.sourceComponent = scene.body;
    SkinnedPortInstance port(scene.rig.allocator, Move(settings), instance);
    REQUIRE(port.State().skinning);
    REQUIRE(scene.rig.PoseBone(scene.body, "leg", Vec3d(0.0, 0.0, LegPosedZ)));
    REQUIRE(scene.rig.Tick());

    REQUIRE(scene.rig.SetMesh(scene.body, MeshSmall));
    REQUIRE(scene.rig.SettleAndTick());
    REQUIRE(scene.rig.Tick());
    CHECK(port.Tick());
    port.Rebuild();
    REQUIRE(port.Found(scene.body, MeshSmall));
    REQUIRE(port.State().skinning);
    const PlumeSkinningData& swapped = *port.State().skinning;
    CHECK(swapped.valid);
    CHECK(SamePose(swapped.componentSpace[0], swapped.componentSpace[1]));
    REQUIRE(swapped.lods.Size() == 1);
    CHECK(SameMatrices(swapped.lods[0].matrices[0], swapped.lods[0].matrices[1]));

    auto cleared = scene.rig.world->With<SkinnedMeshComponent>(
        scene.body, [](SkinnedMeshComponent& mesh) noexcept { mesh.ClearLoadedSkinnedMesh(); });
    REQUIRE(cleared);
    REQUIRE(scene.rig.Tick());
    CHECK(swapped.tickedFrame == scene.rig.plume->FrameIndex());
    CHECK(!swapped.valid);
    CHECK(port.Tick());
}

// Unsupported 정점 창(정점 byte가 없는 서버 쿠킹 메시)의 PreSkin: 항목은 쥐되(뼈 값) LOD 셈이
// 없고(행렬·PreSkin 등록 없음), 해제가 셈을 0 아래로 내리지 않는다.
TEST(EnginePlumeSkeletalMeshSkinningCache_UnsupportedPreSkin) {
    SkeletalMeshWorldRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle server = rig.AddPoseable(rig.SpawnActor(), MeshServer);
    REQUIRE(!server.IsNull());
    REQUIRE(rig.SettleAndTick());
    REQUIRE(rig.Loaded(server));
    PlumeSystemInstance* instance = rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    {
        SkeletalMeshPortSettings settings =
            SkinnedSettings(rig, Mode::Source, 0, Skinning::PreSkin);
        settings.sourceComponent = server;
        SkinnedPortInstance port(rig.allocator, Move(settings), instance);
        REQUIRE(port.MeshValid());
        CHECK(!port.State().lod.HasValue());
        REQUIRE(port.State().skinning);
        CHECK(port.State().skinningMode == Skinning::PreSkin);
        CHECK(port.State().registeredLod == -1);
        CHECK(!port.State().registeredMatrix);
        CHECK(!port.State().registeredPreSkin);
        // 해제 뒤에도 읽으려고 항목을 쥔다.
        const SharedPtr<PlumeSkinningData> held = port.State().skinning;
        const PlumeSkinningData& data = *held;
        REQUIRE(data.lods.Size() == 1);
        CHECK(data.lods[0].matrixUsers == 0);
        CHECK(data.lods[0].preSkinUsers == 0);
        CHECK(!data.lods[0].vertices.HasValue());
        REQUIRE(rig.Tick());
        CHECK(data.valid);
        port.Destroy();
        CHECK(data.lods[0].matrixUsers == 0);
        CHECK(data.lods[0].preSkinUsers == 0);
        CHECK(rig.Cache().LiveCount() == 1);
    }

    CHECK(rig.Cache().LiveCount() == 0);
}

// lease 회수(9.21.5절 tick 3 — AssetManager Shutdown이 모든 lease를 회수한다): PreSkin 사용자가
// 있는 항목에서 Shutdown하면 다음 항목 tick이 그 LOD 정점 창을 놓고(lease 무효) PreSkin 배열은
// 길이 그대로 둔다(사용자 셈 그대로). 인스턴스 tick은 자기 lease 회수를 보고 다시 만들기를
// 요청하고, 다시 만들기는 ShuttingDown으로 메시를 못 열어 Warning 한 번을 남기고 PreSkin 등록을
// 내린다. World는 Shutdown 뒤 tick하지 않는다(종료 순서 World → lease → AssetManager는 틀 소멸이
// 지킨다).
TEST(EnginePlumeSkeletalMeshSkinningCache_LeaseShutdown) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CacheScene scene;
    REQUIRE(scene.ready);
    PlumeSystemInstance* instance = scene.rig.AddEffect(ObjectHandle{});
    REQUIRE(instance != nullptr);
    SkeletalMeshPortSettings settings =
        SkinnedSettings(scene.rig, Mode::Source, 0, Skinning::PreSkin);
    settings.sourceComponent = scene.body;
    SkinnedPortInstance port(scene.rig.allocator, Move(settings), instance);
    REQUIRE(port.MeshValid());
    REQUIRE(port.State().registeredPreSkin);
    const SharedPtr<PlumeSkinningData> held = port.State().skinning;
    REQUIRE(held);
    PlumeSkinningData& data = *held;
    const usize index = static_cast<usize>(port.State().registeredLod);
    REQUIRE(index < data.lods.Size());
    PlumeSkinningLod& lod = data.lods[index];
    REQUIRE(lod.vertices.HasValue());
    REQUIRE(lod.lease.IsValid());
    const usize vertices = lod.preSkinned.positions[0].Size();
    REQUIRE(vertices > 0);
    CHECK(logs.Count(LogLevel::Warning, MeshLoadWarning) == 0);

    REQUIRE(scene.rig.manager->Shutdown());
    CHECK(!lod.lease.IsValid());
    CHECK(!port.State().lease.IsValid());
    PlumeSkinningDataCache::TickEntry(*scene.rig.world, data, data.tickedFrame + 1);
    CHECK(!lod.vertices.HasValue());
    CHECK(lod.preSkinned.positions[0].Size() == vertices);
    CHECK(lod.preSkinned.positions[1].Size() == vertices);
    CHECK(lod.preSkinUsers == 1);
    CHECK(lod.matrixUsers == 1);

    CHECK(port.Tick());
    port.Rebuild();
    CHECK(!port.MeshValid());
    CHECK(logs.Count(LogLevel::Warning, MeshLoadWarning) == 1);
    CHECK(lod.preSkinUsers == 0);
    CHECK(lod.matrixUsers == 0);
}

} // namespace engine_plume_skeletal_mesh_skinning_cache_tests_file
