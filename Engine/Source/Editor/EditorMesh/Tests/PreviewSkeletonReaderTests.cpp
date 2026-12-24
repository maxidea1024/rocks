#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/MeshPreview.h"
#include "../Private/Skeleton/PreviewSkeletonReader.h"
#include "../Private/Skeleton/SkeletonPose.h"
#include "MeshPreviewSectionTestSupport.h"
#include "MeshSkeletonTestSupport.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// 미리보기 컴포넌트의 자세를 읽는 함수의 시험이다(Docs/Design/MeshEditor 17.5절 2): 이름, 가상 본,
// 지금 LOD가 평가하는 본, 메시가 바뀐 때.
namespace preview_skeleton_reader_tests_file {

using namespace mesh_preview_section_test;
using editor::PreviewSkeletonReader;
using editor::SkeletonItemKind;
using editor::SkeletonPose;
using mesh_skeleton_test::RigBone;
using mesh_skeleton_test::SkeletonScene;

namespace {

// 본이 root → spine → unknown이고 가상 본 "VB spine"이 있는 로드 사본이다. LOD 하나가 root와
// spine만 평가한다. "unknown"은 편집기 pool에 없는 이름이다.
SharedPtr<const SkinnedMeshShared> MakeLoaded(Allocator& allocator, NamePool& pool,
                                              uint64 generation) noexcept {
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

    SkinnedMeshLodInfo lod(allocator);
    lod.hasData = true;
    if (!lod.requiredBones.TryPushBack(uint16{0}) || !lod.requiredBones.TryPushBack(uint16{1}) ||
        !shared.lods.TryPushBack(Move(lod))) {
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

} // namespace preview_skeleton_reader_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
