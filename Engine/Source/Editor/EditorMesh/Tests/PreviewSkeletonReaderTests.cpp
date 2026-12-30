#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Preview/MeshPreview.h"
#include "../Private/Preview/MeshPreviewState.h"
#include "../Private/Skeleton/MeshSkeletonTools.h"
#include "../Private/Skeleton/PreviewBonePoseWriter.h"
#include "../Private/Skeleton/PreviewSkeletonReader.h"
#include "../Private/Skeleton/SkeletonBoneDetailsPanel.h"
#include "../Private/Skeleton/SkeletonBonePose.h"
#include "../Private/Skeleton/SkeletonBoneRow.h"
#include "../Private/Skeleton/SkeletonBoneRows.h"
#include "../Private/Skeleton/SkeletonDetailsTab.h"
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
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

// 미리보기 컴포넌트의 자세를 읽고 본의 자세를 옮기는 시험이다(Docs/Design/MeshEditor 17.5절 2,
// 17.13절 2): 이름, 가상 본, 지금 LOD가 평가하는 본, 메시가 바뀐 때, 칠하는 동안.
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

// 미리보기의 스킨 메시 컴포넌트로 fn을 부른다. 없으면 거짓이다.
template <class Fn>
bool WithComponent(World& world, Fn&& fn) noexcept {
    bool called = false;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        const auto component =
            world.With<SkeletalMeshActor>(actor, [](SkeletalMeshActor& value) noexcept {
                return value.SkeletalMeshComponentHandle();
            });
        called = called ||
                 (component && world.With<SkeletalMeshComponent>(
                                   component.Value(), [&fn](SkeletalMeshComponent& value) noexcept {
                                       fn(value);
                                       return Result<void>::Success();
                                   }));
    });
    return called;
}

// 본을 Y로 옮기는 자세다.
PreviewBoneOffset MovedBy(Name bone, double y) noexcept {
    Transform offset;
    offset.translation.y = y;
    return {.bone = bone, .offset = offset};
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

// 창의 본 자세는 World가 멈춰 있어도 다음 프레임에 보인다. 메시에 없는 본은 건너뛰고, 메시가
// 바뀌면 다시 넣는다. 기준 자리와 기준 자세는 그대로다.
TEST(MeshPreview_ShowsTheBonePose) {
    SkeletonScene assets;
    REQUIRE(assets.ready);
    Scene& scene = assets.scene;
    NamePool pool(scene.allocator);
    REQUIRE(pool.Initialize(NamePoolConfig{}));
    for (const StringView text : {"first", "second", "third"}) {
        REQUIRE(pool.TryIntern(text));
    }

    {
        PreviewWorlds worlds;
        REQUIRE(worlds.registered);
        PreviewWindow bench(scene, MeshEditorKind::Skeletal, &worlds);
        REQUIRE(bench.window && bench.window->Preview()->HasScene());
        const PreviewSkeletonReader reader(*bench.window->Preview(), *scene.Registry().Names());
        editor::SkeletonBonePose& bones = *bench.window->Skeleton()->BonePose();
        SkeletonPose pose(scene.allocator);

        // 메시를 읽기 전에 정한 자세도 남아 있다.
        const PreviewBoneOffset changes[] = {MovedBy(scene.Intern("spine"), 5.0),
                                             MovedBy(scene.Intern("tail"), 7.0)};
        REQUIRE(bones.Set("Move", changes));
        worlds.Frame();
        for (const uint64 generation : {uint64{1}, uint64{2}}) {
            const auto loaded = MakeLoaded(scene.allocator, pool, generation);
            REQUIRE(loaded && GiveSkinnedMesh(*worlds.last, loaded));
            worlds.Frame();
            REQUIRE(reader.Read(pose) && pose.Joints().Size() == 4u);
            CHECK(pose.Transforms()[1].translation.Equals(Vec3d(10.0, 5.0, 0.0), 0.01) &&
                  pose.Bases()[1].translation.Equals(Vec3d(10.0, 0.0, 0.0), 0.01) &&
                  pose.References()[1].translation.Equals(Vec3d(10.0, 0.0, 0.0), 0.01) &&
                  pose.Bases()[0].translation.Equals(pose.Transforms()[0].translation, 0.01));
            CHECK(WithComponent(*worlds.last, [&](const SkeletalMeshComponent& value) noexcept {
                CHECK(value.PreviewBoneOffsets().Size() == 1u);
            }));
        }

        // 부모를 옮기면 자식의 기준 자리도 따라간다.
        const PreviewBoneOffset root = MovedBy(scene.Intern("root"), 100.0);
        REQUIRE(bones.Set("Move", {&root, 1}));
        worlds.Frame();
        REQUIRE(reader.Read(pose));
        CHECK(pose.Transforms()[1].translation.Equals(Vec3d(10.0, 105.0, 0.0), 0.01) &&
              pose.Bases()[1].translation.Equals(Vec3d(10.0, 100.0, 0.0), 0.01) &&
              pose.Bases()[0].translation.Equals(Vec3d(), 0.01));
        REQUIRE(bones.ResetAll());
        worlds.Frame();
        REQUIRE(reader.Read(pose));
        CHECK(pose.Transforms()[1].translation.Equals(Vec3d(10.0, 0.0, 0.0), 0.01));
    }

    CHECK(pool.Shutdown());
}

// 그리는 메시가 생기거나 없어지면 고른 본의 Details도 따라간다. 없어진 메시의 값이 남지 않는다.
TEST(MeshPreview_DetailsFollowTheMesh) {
    SkeletonScene assets;
    REQUIRE(assets.ready);
    Scene& scene = assets.scene;
    NamePool pool(scene.allocator);
    REQUIRE(pool.Initialize(NamePoolConfig{}));
    {
        PreviewWorlds worlds;
        REQUIRE(worlds.registered);
        PreviewWindow bench(scene, MeshEditorKind::Skeletal, &worlds);
        REQUIRE(bench.window && bench.window->Preview()->HasScene());
        editor::MeshSkeletonTools& tools = *bench.window->Skeleton();
        REQUIRE(tools.DetailsTab()->Content() &&
                tools.State()->Selection().SelectOne(
                    {.kind = editor::SkeletonItemKind::Bone, .name = scene.Intern("spine")}));
        const editor::SkeletonBoneRows& rows = *tools.DetailsTab()->BonePanel()->Rows();
        const auto shown = [&]() noexcept {
            worlds.Frame();
            worlds.Frame();
            ui::PropertyGridItem item;
            CHECK(rows.Describe(
                editor::SkeletonBoneRows::KeyOf(editor::SkeletonBoneRow::BoneLocation), item));
            return item.enabled;
        };
        CHECK(!shown());
        const auto loaded = MakeLoaded(scene.allocator, pool, 1);
        REQUIRE(loaded && GiveSkinnedMesh(*worlds.last, loaded));
        CHECK(shown());
        REQUIRE(WithComponent(*worlds.last, [](SkeletalMeshComponent& value) noexcept {
            value.ClearLoadedSkinnedMesh();
        }));
        CHECK(!shown());
    }

    CHECK(pool.Shutdown());
}

// 바뀐 것이 없으면 다시 넣지 않는다. 멈춘 동안에는 자세를 빼고, 풀리면 돌아온다. 컴포넌트가 자세를
// 잃었으면 다시 넣는다.
TEST(PreviewBonePoseWriter_WritesOnlyChanges) {
    SkeletonScene assets;
    REQUIRE(assets.ready);
    Scene& scene = assets.scene;
    NamePool pool(scene.allocator);
    REQUIRE(pool.Initialize(NamePoolConfig{}));
    {
        PreviewWorlds worlds;
        REQUIRE(worlds.registered);
        SectionBench bench(scene, MeshEditorKind::Skeletal, worlds);
        REQUIRE(bench.ready);
        auto made = SharedPtr<editor::SkeletonBonePose>::TryMake(scene.allocator, scene.allocator);
        REQUIRE(made && made.Value()->Start({.document = scene.bodyDoc}));
        bool paused = false;
        editor::PreviewBonePoseWriter writer(
            scene.allocator, made.Value(), *scene.Registry().Names(),
            Delegate<bool()>::CreateLambda([&paused]() noexcept { return paused; }));
        // 쓴 결과와 컴포넌트가 가진 수다.
        usize held = 0;
        const auto write = [&]() noexcept {
            bool wrote = false;
            CHECK(WithComponent(*worlds.last, [&](SkeletalMeshComponent& value) noexcept {
                const auto written = writer.Write(value);
                CHECK(written.IsOk());
                wrote = written && written.Value();
                held = value.PreviewBoneOffsets().Size();
            }));
            return wrote;
        };
        const PreviewBoneOffset change = MovedBy(scene.Intern("spine"), 5.0);
        REQUIRE(made.Value()->Set("Move", {&change, 1}));
        CHECK(!write() && held == 0u);
        const auto loaded = MakeLoaded(scene.allocator, pool, 1);
        REQUIRE(loaded && GiveSkinnedMesh(*worlds.last, loaded));
        CHECK(write() && held == 1u && !write());

        paused = true;
        CHECK(write() && held == 0u && !write());
        paused = false;
        CHECK(write() && held == 1u && !write());
        REQUIRE(WithComponent(*worlds.last, [](SkeletalMeshComponent& value) noexcept {
            value.ClearPreviewBoneOffsets();
        }));
        CHECK(write() && held == 1u && !write());
        REQUIRE(made.Value()->ResetAll());
        CHECK(write() && held == 0u && !write());
        made.Value()->Release();
    }

    CHECK(pool.Shutdown());
}

} // namespace preview_skeleton_reader_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
