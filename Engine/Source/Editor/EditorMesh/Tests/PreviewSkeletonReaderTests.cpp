#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/MeshPreview.h"
#include "../Private/Preview/MeshPreviewState.h"
#include "../Private/Skeleton/MeshSkeletonTools.h"
#include "../Private/Skeleton/PreviewSkeletonReader.h"
#include "../Private/Skeleton/SkeletonPose.h"
#include "../Private/Skeleton/SkeletonState.h"
#include "MeshPreviewSectionTestSupport.h"
#include "MeshSkeletonTestSupport.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRenderData.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// 미리보기 컴포넌트의 자세를 읽는 함수의 시험이다(Docs/Design/MeshEditor 17.5절 2): 이름, 가상 본,
// 지금 LOD가 평가하는 본, 메시가 바뀐 때.
namespace preview_skeleton_reader_tests_file {

using namespace mesh_preview_section_test;
using editor::NoSkeletonItem;
using editor::PreviewSkeletonReader;
using editor::SkeletonItemKind;
using editor::SkeletonPose;
using editor::SkeletonState;
using mesh_skeleton_test::RigBone;
using mesh_skeleton_test::SkeletonScene;

namespace {

// 본이 root → spine → unknown이고 가상 본 "VB spine"이 있는 로드 사본이다. LOD 0과 1은
// root와 spine을, LOD 2는 root만 평가한다. "unknown"은 편집기 pool에 없는 이름이다.
SharedPtr<const SkinnedMeshShared> MakeLoaded(Allocator& allocator, NamePool& pool,
                                              uint64 generation, uint32 lodCount = 1) noexcept {
    auto made = SharedPtr<SkinnedMeshShared>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    SkinnedMeshShared& shared = *made.Value();
    SkeletalMesh mesh(allocator);
    Skeleton skeleton(allocator);
    constexpr RigBone bones[] = {{"root"}, {"spine", 0}, {"unknown", 1}};
    for (const RigBone& spec : bones) {
        auto name = pool.TryIntern(spec.name);
        for (BoneHierarchy* out : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = name ? name.Value() : Name();
            bone.parentIndex = spec.parent;
            Transform local;
            local.translation = Vec3d(spec.parent < 0 ? 0.0 : 10.0, 0.0, 0.0);
            if (!out->bones.TryPushBack(Move(bone)) || !out->referencePose.TryPushBack(local)) {
                return {};
            }
        }

        if (!skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation)) {
            return {};
        }
    }

    const auto added = pool.TryIntern("VB spine");
    if (!added) {
        return {};
    }

    VirtualBone extra;
    extra.sourceBone = mesh.bones.bones[0].name;
    extra.targetBone = mesh.bones.bones[1].name;
    extra.name = added.Value();
    PoseSkeletonReport report(allocator);
    if (!skeleton.virtualBones.TryPushBack(extra) ||
        !BuildPoseSkeleton(mesh, skeleton, shared.bones, report)) {
        return {};
    }

    for (uint32 index = 0; index < lodCount; ++index) {
        SkinnedMeshLodInfo lod(allocator);
        lod.hasData = true;
        if (!lod.requiredBones.TryPushBack(uint16{0}) ||
            (index < 2 && !lod.requiredBones.TryPushBack(uint16{1})) ||
            !shared.lods.TryPushBack(Move(lod))) {
            return {};
        }
    }

    // 갱신이 뼈대 행렬을 셈할 때 읽는다. 값은 보지 않는다.
    if (!shared.inverseBindMatrices.TryResize(sizeof(bones) / sizeof(bones[0]) *
                                              SkinnedInverseBindMatrixBytes)) {
        return {};
    }

    shared.names = &pool;
    shared.generation = generation;
    return SharedPtr<const SkinnedMeshShared>(Move(made.Value()));
}

} // namespace

TEST(PreviewSkeletonReader_ReadsTheLoadedMesh) {
    SkeletonScene assets;
    REQUIRE(assets.ready);
    Scene& scene = assets.scene;
    NamePool pool(scene.allocator);
    REQUIRE(pool.Initialize(NamePoolConfig{}));
    // 편집기 pool과 번호가 어긋나게 앞에 다른 이름을 둔다.
    for (const StringView text : {"first", "second", "third"}) {
        REQUIRE(pool.TryIntern(text));
    }

    {
        PreviewWorlds worlds;
        REQUIRE(worlds.registered);
        SectionBench bench(scene, MeshEditorKind::Skeletal, worlds);
        REQUIRE(bench.ready);
        const PreviewSkeletonReader reader(*bench.window->window->Preview(),
                                           *scene.Registry().Names());
        SkeletonPose pose(scene.allocator);

        // 로드 전이면 비어 있고 실패가 아니다.
        REQUIRE(reader.Read(pose));
        CHECK(!pose.Key().HasValue() && pose.Joints().IsEmpty());

        const auto loaded = MakeLoaded(scene.allocator, pool, 11);
        REQUIRE(loaded && GiveSkinnedMesh(*worlds.last, loaded));
        REQUIRE(reader.Read(pose));
        const auto key = pose.Key();
        REQUIRE(key.HasValue() && pose.Joints().Size() == 4u && pose.Transforms().Size() == 4u);
        CHECK(key.Value().generation == 11u && key.Value().lod == 0u);
        CHECK(pose.Joints()[0].ref == assets.Ref(SkeletonItemKind::Bone, "root") &&
              pose.Joints()[1].ref == assets.Ref(SkeletonItemKind::Bone, "spine"));
        CHECK(pose.Joints()[0].evaluated && pose.Joints()[1].evaluated &&
              pose.Joints()[1].parent == 0);
        // 편집기가 모르는 이름은 None이고, 이 LOD가 평가하지 않는 본이다.
        CHECK(pose.Joints()[2].ref.name.IsNone() && !pose.Joints()[2].evaluated);
        CHECK(pose.Joints()[3].ref.kind == SkeletonItemKind::VirtualBone &&
              pose.Joints()[3].evaluated);
        CHECK(math::Abs(pose.Transforms()[1].translation.x - 10.0) < 0.01);

        // 같은 메시면 관절을 다시 만들지 않는다.
        const void* const joints = pose.Joints().Data();
        REQUIRE(reader.Read(pose));
        CHECK(pose.Joints().Data() == joints && pose.Key() == key);

        const auto next = MakeLoaded(scene.allocator, pool, 12);
        REQUIRE(next && GiveSkinnedMesh(*worlds.last, next));
        REQUIRE(reader.Read(pose));
        CHECK(pose.Key().HasValue() && pose.Key().Value().generation == 12u);
    }

    CHECK(pool.Shutdown());
}

// 미리보기는 그리는 메시나 LOD의 본이 바뀔 때만 Skeleton 탭의 상태에 알린다.
TEST(MeshPreview_NotifiesTheShownLod) {
    SkeletonScene assets;
    REQUIRE(assets.ready);
    Scene& scene = assets.scene;
    NamePool pool(scene.allocator);
    REQUIRE(pool.Initialize(NamePoolConfig{}));
    {
        PreviewWorlds worlds;
        REQUIRE(worlds.registered);
        PreviewConfig settings(worlds);
        REQUIRE(settings.ready);
        PreviewWindow bench(scene, MeshEditorKind::Skeletal, &worlds);
        REQUIRE(bench.window && bench.window->Preview()->HasScene());

        SkeletonState& state = *bench.window->Skeleton()->State();
        uint32 heard = 0;
        REQUIRE(state.OnModelChanged().TryAddLambda([&heard]() noexcept { ++heard; }));
        const uint32 spine = assets.Find(state, SkeletonItemKind::Bone, "spine");
        REQUIRE(spine != NoSkeletonItem);
        const auto show = [&](int32 lod) noexcept {
            bench.window->PreviewState().SetLod(lod);
            worlds.Frame();
            worlds.Frame();
        };
        show(0);
        CHECK(heard == 0u);

        const auto loaded = MakeLoaded(scene.allocator, pool, 1, 3);
        REQUIRE(loaded && GiveSkinnedMesh(*worlds.last, loaded));
        show(0);
        CHECK(heard == 1u && state.Model().Items()[spine].required);
        // LOD가 달라도 본이 같으면 알리지 않는다.
        show(1);
        CHECK(heard == 1u);
        show(2);
        CHECK(heard == 2u && !state.Model().Items()[spine].required);
        state.OnModelChanged().Clear();
    }

    CHECK(pool.Shutdown());
}

} // namespace preview_skeleton_reader_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
