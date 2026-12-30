#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/MeshSkeletonTools.h"
#include "MeshSkeletonTestSupport.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// 스켈레톤 상태의 시험이다(Docs/Design/MeshEditor 17.3절): 메시와 스켈레톤의 편집·실행 취소를
// 따라감, 고른 것이 이름으로 남음, 화면 LOD의 본, 놓은 뒤, 할당 실패, 다른 이름 pool의 로드 사본.
namespace mesh_skeleton_state_tests_file {

using namespace mesh_skeleton_test;
using editor::MeshSkeletonTools;
using editor::SkeletonItem;

namespace {

// Body의 스켈레톤 상태다. 알림을 센다.
struct StateBench {
    StateBench() noexcept : state(assets.scene.allocator) {
        ready = assets.ready &&
                state.Start({.document = assets.scene.bodyDoc, .mesh = assets.scene.body}).IsOk() &&
                state.OnModelChanged().TryAddLambda([this]() noexcept { ++changes; }).IsOk();
    }

    ~StateBench() noexcept {
        state.OnModelChanged().Clear();
        state.Release();
    }

    bool Has(SkeletonItemKind kind, StringView name) noexcept {
        return assets.Find(state, kind, name) != NoSkeletonItem;
    }

    // 앞서 부른 뒤로 온 알림 수다.
    uint32 Take() noexcept {
        const uint32 taken = changes;
        changes = 0;
        return taken;
    }

    SkeletonScene assets;
    SkeletonState state;
    uint32 changes = 0;
    bool ready = false;
};

constexpr usize SceneItems = 8;
constexpr StringView BoundsFields[] = {"positiveBoundsExtension"};

} // namespace

// 스켈레톤만 고친 편집도 실행 취소·다시 하기까지 따라간다. 다른 에셋의 편집에는 알리지 않는다.
TEST(MeshSkeletonState_FollowsSkeletonEdits) {
    StateBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.state.Model().HasSkeleton());
    CHECK(bench.state.Model().Items().Size() == SceneItems);
    CHECK(bench.Has(SkeletonItemKind::Bone, "tail"));
    CHECK(bench.Has(SkeletonItemKind::VirtualBone, "VB hand"));

    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [&](Skeleton& value) noexcept {
        return bench.assets.AddSocket(value.sockets, "Hat", "tail");
    }));
    CHECK(bench.Take() == 1u && bench.Has(SkeletonItemKind::SkeletonSocket, "Hat"));
    REQUIRE(bench.assets.Undo());
    CHECK(bench.Take() == 1u && !bench.Has(SkeletonItemKind::SkeletonSocket, "Hat"));
    REQUIRE(bench.assets.Redo());
    CHECK(bench.Take() == 1u && bench.Has(SkeletonItemKind::SkeletonSocket, "Hat"));

    REQUIRE(bench.assets.scene.EditBox(
        BoundsFields, [](StaticMesh& mesh) noexcept { mesh.positiveBoundsExtension.x += 1.0; }));
    CHECK(bench.Take() == 0u);
}

// 메시의 소켓과 본을 고쳐도 고른 것은 이름으로 남고, 없어진 것만 빠진다.
TEST(MeshSkeletonState_KeepsSelectionByName) {
    StateBench bench;
    REQUIRE(bench.ready);
    Array<SkeletonItemRef> picked(bench.assets.scene.allocator);
    REQUIRE(picked.TryPushBack(bench.assets.Ref(SkeletonItemKind::Bone, "hand")));
    REQUIRE(picked.TryPushBack(bench.assets.Ref(SkeletonItemKind::MeshSocket, "Grip")));
    bench.state.Selection().Select(Move(picked));

    const uint32 before = bench.assets.Find(bench.state, SkeletonItemKind::Bone, "hand");
    REQUIRE(
        bench.assets.Edit<SkeletalMesh>(bench.assets.scene.body, [&](SkeletalMesh& mesh) noexcept {
            constexpr RigBone bones[] = {{"root"}, {"hip", 0}, {"spine", 1}, {"hand", 2}};
            mesh.sockets.Clear();
            return bench.assets.Fill(mesh.bones, bones);
        }));
    CHECK(bench.Take() == 1u);
    CHECK(bench.assets.Find(bench.state, SkeletonItemKind::Bone, "hand") != before);
    const Span<const SkeletonItemRef> kept = bench.state.Selection().Items();
    REQUIRE(kept.Size() == 1);
    CHECK(kept[0] == bench.assets.Ref(SkeletonItemKind::Bone, "hand"));

    // 되돌아온 소켓을 다시 고르지는 않는다.
    REQUIRE(bench.assets.Undo());
    CHECK(bench.Has(SkeletonItemKind::MeshSocket, "Grip") &&
          bench.state.Selection().Items().Size() == 1);
}

// 메시에 스켈레톤이 없으면 메시의 본만 있고, 이으면 스켈레톤의 것이 더해진다. 그 뒤로 새
// 스켈레톤의 편집을 따라간다.
TEST(MeshSkeletonState_FollowsTheSkeletonReference) {
    StateBench bench;
    REQUIRE(bench.ready);
    Scene& scene = bench.assets.scene;
    const auto link = [&](ObjectHandle skeleton) noexcept {
        return bench.assets.Edit<SkeletalMesh>(scene.body, [&](SkeletalMesh& mesh) noexcept {
            return scene.Registry()
                .SetReference(scene.Access(), scene.body, mesh.skeleton, skeleton)
                .IsOk();
        });
    };
    REQUIRE(link({}));
    CHECK(bench.Take() == 1u && !bench.state.Model().HasSkeleton());
    // 본 셋과 메시 소켓 하나다.
    CHECK(bench.state.Model().Items().Size() == 4);

    // 잇지 않은 스켈레톤의 편집은 보지 않는다.
    const auto addHat = [&](Skeleton& value) noexcept {
        return bench.assets.AddSocket(value.sockets, "Hat", "tail");
    };
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, addHat));
    CHECK(bench.Take() == 0u);

    REQUIRE(link(bench.assets.skeleton));
    CHECK(bench.Take() == 1u && bench.state.Model().Items().Size() == SceneItems + 1);
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [](Skeleton& value) noexcept {
        value.sockets.Clear();
        return true;
    }));
    CHECK(bench.Take() == 1u && !bench.Has(SkeletonItemKind::SkeletonSocket, "Hat"));
}

// 화면 LOD의 본은 에셋을 다시 읽어도 남는다. 메시에 없는 이름은 버린다.
TEST(MeshSkeletonState_KeepsLodBones) {
    StateBench bench;
    REQUIRE(bench.ready);
    const auto entry = [&](StringView name) noexcept -> const SkeletonItem& {
        return bench.state.Model()
            .Items()[bench.assets.Find(bench.state, SkeletonItemKind::Bone, name)];
    };
    CHECK(entry("hand").required && entry("hand").weighted);

    const Name required[] = {bench.assets.scene.Intern("root"), bench.assets.scene.Intern("spine"),
                             bench.assets.scene.Intern("nothing")};
    const Name weighted[] = {bench.assets.scene.Intern("root")};
    REQUIRE(bench.state.SetLodBones(required, weighted));
    CHECK(bench.Take() == 1u);
    const auto matches = [&]() noexcept {
        return entry("root").weighted && entry("spine").required && !entry("spine").weighted &&
               !entry("hand").required && !entry("hand").weighted;
    };
    CHECK(matches());
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [&](Skeleton& value) noexcept {
        return bench.assets.AddSocket(value.sockets, "Hat", "tail");
    }));
    CHECK(bench.Take() == 1u && matches());

    // 같은 본이면 알리지 않는다.
    REQUIRE(bench.state.SetLodBones(required, weighted));
    CHECK(bench.Take() == 0u && matches());
    REQUIRE(bench.state.SetLodBones(weighted, weighted));
    CHECK(bench.Take() == 1u && !entry("spine").required);
}

// 두 번 시작하거나 재료가 모자라면 오류다. 놓은 뒤에는 편집을 듣지 않고 마지막 모델이 남는다.
TEST(MeshSkeletonState_StartAndRelease) {
    StateBench bench;
    REQUIRE(bench.ready);
    Scene& scene = bench.assets.scene;
    CHECK(bench.state.Start({.document = scene.bodyDoc, .mesh = scene.body}).Error() ==
          ErrorCode::AlreadyExists);
    SkeletonState other(scene.allocator);
    CHECK(other.Start({.document = nullptr, .mesh = scene.body}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(other.Start({.document = scene.bodyDoc, .mesh = {}}).Error() ==
          ErrorCode::InvalidArgument);

    bench.state.Release();
    REQUIRE(bench.assets.Edit<Skeleton>(bench.assets.skeleton, [](Skeleton& value) noexcept {
        value.sockets.Clear();
        return true;
    }));
    CHECK(bench.Take() == 0u && bench.Has(SkeletonItemKind::SkeletonSocket, "Grip"));
    REQUIRE(bench.state.Start({.document = scene.bodyDoc, .mesh = scene.body}));
    CHECK(!bench.Has(SkeletonItemKind::SkeletonSocket, "Grip"));
}

// 읽다가 할당에 실패하면 Warning을 남기고 비어 있다. 다시 읽을 때까지는 한 번만 남기고, 다음
// 편집에서 다시 읽는다.
TEST(MeshSkeletonState_ReadFailure) {
    WarningCapture warnings;
    SkeletonScene assets;
    REQUIRE(assets.ready);
    (void)warnings.Take();
    test::NFailAllocator allocator(assets.scene.allocator);
    SkeletonState state(allocator);
    allocator.FailFromAttempt(1);
    const auto started = state.Start({.document = assets.scene.bodyDoc, .mesh = assets.scene.body});
    allocator.DisableFailure();
    REQUIRE(started);
    CHECK(state.Model().Items().IsEmpty() && warnings.Take() == 1u);
    allocator.FailFromAttempt(1);
    REQUIRE(assets.Edit<Skeleton>(assets.skeleton, [&](Skeleton& value) noexcept {
        return assets.AddSocket(value.sockets, "Hat", "tail");
    }));
    allocator.DisableFailure();
    CHECK(state.Model().Items().IsEmpty() && warnings.Take() == 0u);
    REQUIRE(assets.Edit<Skeleton>(assets.skeleton, [&](Skeleton& value) noexcept {
        return assets.AddSocket(value.sockets, "Belt", "tail");
    }));
    CHECK(state.Model().Items().Size() == SceneItems + 2 && warnings.Take() == 0u);

    // LOD의 본을 넣다 실패하면 앞의 값이 남는다.
    const Name root[] = {assets.scene.Intern("root")};
    allocator.FailFromAttempt(1);
    CHECK(state.SetLodBones(root, root).Error() == ErrorCode::OutOfMemory);
    allocator.DisableFailure();
    CHECK(state.Model().Items()[assets.Find(state, SkeletonItemKind::Bone, "hand")].required);
    state.Release();
}

// 로드 사본의 이름이 다른 pool의 것이어도 글로 찾는다. 없는 LOD는 무시한다.
TEST(MeshSkeletonTools_ShowsLodOfAnotherPool) {
    SkeletonScene assets;
    REQUIRE(assets.ready);
    Scene& scene = assets.scene;
    MeshSkeletonTools tools(scene.allocator);
    REQUIRE(tools.Start({.document = scene.bodyDoc, .mesh = scene.body, .shaper = scene.shaper}));

    NamePool pool(scene.allocator);
    REQUIRE(pool.Initialize(NamePoolConfig{}));
    {
        // 편집기 pool과 번호가 어긋나게 앞에 다른 이름을 둔다.
        for (const StringView text : {"first", "second", "third"}) {
            REQUIRE(pool.TryIntern(text));
        }

        SkinnedMeshShared shared(scene.allocator);
        SkeletalMesh mesh(scene.allocator);
        Skeleton skeleton(scene.allocator);
        constexpr RigBone bones[] = {{"root"}, {"spine", 0}, {"unknown bone", 1}};
        for (const RigBone& spec : bones) {
            auto name = pool.TryIntern(spec.name);
            REQUIRE(name);
            for (BoneHierarchy* out : {&mesh.bones, &skeleton.bones}) {
                BoneInfo bone(scene.allocator);
                bone.name = name.Value();
                bone.parentIndex = spec.parent;
                REQUIRE(out->bones.TryPushBack(Move(bone)));
                REQUIRE(out->referencePose.TryPushBack(Transform()));
            }

            REQUIRE(skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation));
        }

        PoseSkeletonReport report(scene.allocator);
        REQUIRE(BuildPoseSkeleton(mesh, skeleton, shared.bones, report));
        shared.names = &pool;
        SkinnedMeshLodInfo lod(scene.allocator);
        for (const uint16 bone : {uint16{0}, uint16{1}, uint16{2}}) {
            REQUIRE(lod.requiredBones.TryPushBack(bone));
        }

        REQUIRE(lod.boneMap.TryPushBack(uint16{0}));
        REQUIRE(shared.lods.TryPushBack(Move(lod)));

        const auto entry = [&](StringView name) noexcept -> const SkeletonItem& {
            const SkeletonState& state = *tools.State();
            return state.Model().Items()[assets.Find(state, SkeletonItemKind::Bone, name)];
        };
        tools.ShowLod(shared, 1);
        CHECK(entry("hand").required);
        tools.ShowLod(shared, 0);
        CHECK(entry("root").weighted && entry("spine").required && !entry("spine").weighted &&
              !entry("hand").required);
    }

    tools.Release();
    CHECK(pool.Shutdown());
}

} // namespace mesh_skeleton_state_tests_file

#endif
