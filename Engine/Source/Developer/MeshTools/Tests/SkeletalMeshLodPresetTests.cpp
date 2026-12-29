// LOD 설정 에셋의 값을 메시에 쓰는 함수의 시험이다(Docs/Design/MeshAnimationAssets 6.9.2절):
// 적용하는 LOD 수, 뺄 본, 우선 본과 섹션, 축소 기준, 굽는 클립, baked 지우기, 섹션 옮기기, 되돌려
// 쓰기.
#include "SkeletalMeshLodPresetScene.h"

#include <Base/InitializerList.h>
#include <MeshTools/SkeletalMeshLodPreset.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
namespace skeletal_mesh_lod_preset_tests_file {

namespace {

using namespace rocks::skinned_mesh_test;
using namespace rocks::test::skeletal_mesh_lod_preset_test;
using namespace rocks::test::skeletal_mesh_reduction_test;

constexpr AssetId ClipAsset{Guid{0x4c4f445000000000ull, 1}};
constexpr AssetId OtherClip{Guid{0x4c4f445000000000ull, 2}};
constexpr AssetId OverrideClip{Guid{0x4c4f445000000000ull, 3}};

// 메시를 고친다. fn 안에서 REQUIRE를 쓸 수 있다.
template <class Fn>
bool EditMesh(CookScene& scene, Fn&& fn) noexcept {
    return scene.Edit([&](SkeletalMesh& mesh) noexcept {
        fn(mesh);
        return true;
    });
}

// 묶음 이름 없이 쓴다. 떨어지는 천이 없어야 한다.
Result<bool> Apply(SkeletalMesh& mesh, const SkeletalMeshLodSettings& settings) noexcept {
    Array<LostClothBinding> lost(mesh.sourceLods.GetAllocator());
    auto applied = ApplySkeletalMeshLodPresets(mesh, settings, {}, lost);
    CHECK(lost.IsEmpty());
    return applied;
}

// 적용하면 메시가 바뀌는지다.
bool Differs(const SkeletalMesh& mesh, const SkeletalMeshLodSettings& settings) noexcept {
    auto differs = SkeletalMeshLodPresetsDiffer(mesh, settings);
    CHECK(differs);
    return differs && differs.Value();
}

// 본 번호 둘이다. 두 번째 칸은 excludeSelf다.
struct FilterBone {
    int32 bone = 0;
    bool excludeSelf = false;
};

struct FilterCase {
    SkeletalMeshBoneFilter filter = SkeletalMeshBoneFilter::Remove;
    Span<const FilterBone> bones;
    Span<const int32> removed;
};

// 메시에 없는 본의 번호다.
constexpr int32 NoSuchBone = 99;

} // namespace

// 둘 다 가진 LOD와 minLod만 쓴다. 다시 쓰면 바뀐 것이 없다.
TEST(SkeletalMeshLodPreset_AppliesSharedLods) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 1));
    const Name profile = scene.names.TryIntern("Android").Value();
    SkeletalMeshLodSettings settings(scene.allocator);
    settings.minLod.defaultValue = 1;
    REQUIRE(AddFullPreset(settings));
    REQUIRE(AddPreset(settings, [&](SkeletalMeshLodPreset& preset) noexcept {
        preset.screenSize.defaultValue = 0.25f;
        preset.lodHysteresis = 0.02f;
        preset.weightOfPrioritization = 3.0f;
        preset.reduction.percentTriangles = 0.3f;
        return preset.screenSize.perPlatform.Insert(profile, 0.4f).IsOk();
    }));
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        mesh.sourceLods[2].screenSize.defaultValue = 0.1f;
        CHECK(SkeletalMeshLodPresetsChangeReduction(mesh, settings) && Differs(mesh, settings));
        auto applied = Apply(mesh, settings);
        REQUIRE(applied && applied.Value());
        CHECK(!SkeletalMeshLodPresetsChangeReduction(mesh, settings) && !Differs(mesh, settings));
        const SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
        CHECK(mesh.minLod.defaultValue == 1);
        CHECK(lod.screenSize.defaultValue == 0.25f && lod.screenSize.Resolve(profile) == 0.4f);
        CHECK(lod.lodHysteresis == 0.02f && lod.weightOfPrioritization == 3.0f);
        CHECK(lod.reduction.percentTriangles == 0.3f && lod.reduction.baseLod == 0);
        CHECK(mesh.sourceLods[2].screenSize.defaultValue == 0.1f &&
              mesh.sourceLods[2].reduction.percentTriangles == 0.5f);
        auto again = Apply(mesh, settings);
        CHECK(again && !again.Value());

        // 메시의 LOD가 더 적으면 남는 preset은 쓰지 않는다.
        REQUIRE(mesh.sourceLods.TryRemoveAt(1, 2));
        auto fewer = Apply(mesh, settings);
        CHECK(fewer && !fewer.Value() && mesh.sourceLods.Size() == 1);
    }));
}

// 뺄 본은 가지마다 가장 위의 본만, 본 차례로 적는다. 루트는 적지 않는다. 본은 0→1→2→3 사슬에 1의
// 자식 4, 0의 자식 5다.
TEST(SkeletalMeshLodPreset_BoneFilters) {
    using Filter = SkeletalMeshBoneFilter;
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 2, 1));
    const Name missing = scene.names.TryIntern("NoSuchBone").Value();
    constexpr FilterBone Chain[] = {{3}, {2}, {NoSuchBone}, {2}};
    constexpr FilterBone Below2[] = {{2, true}};
    constexpr FilterBone Below1[] = {{1, true}};
    constexpr FilterBone Root[] = {{0}};
    constexpr FilterBone BelowRoot[] = {{0, true}};
    constexpr FilterBone Leaf[] = {{3, true}};
    constexpr FilterBone Bone2[] = {{2}};
    constexpr FilterBone Missing[] = {{NoSuchBone}};
    constexpr int32 Only2[] = {2};
    constexpr int32 Only3[] = {3};
    constexpr int32 Children1[] = {2, 4};
    constexpr int32 Branches[] = {1, 5};
    constexpr int32 Others[] = {3, 4, 5};
    constexpr int32 OthersAnd2[] = {2, 4, 5};
    const FilterCase cases[] = {
        {Filter::Remove, Chain, Only2},        {Filter::Remove, Below2, Only3},
        {Filter::Remove, Below1, Children1},   {Filter::Remove, Root, {}},
        {Filter::Remove, BelowRoot, Branches}, {Filter::Remove, Leaf, {}},
        {Filter::Remove, Missing, {}},         {Filter::Remove, {}, {}},
        {Filter::Keep, Bone2, Others},         {Filter::Keep, Below2, OthersAnd2},
        {Filter::Keep, BelowRoot, Branches},   {Filter::Keep, Missing, Branches},
        {Filter::Keep, {}, Branches},
    };
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        REQUIRE(AddBone(scene.names, mesh.bones, 1, animation_test::PoseFor(4)));
        REQUIRE(AddBone(scene.names, mesh.bones, 0, animation_test::PoseFor(5)));
        for (const FilterCase& one : cases) {
            SkeletalMeshLodSettings settings(scene.allocator);
            REQUIRE(AddPreset(settings, [&](SkeletalMeshLodPreset& preset) noexcept {
                preset.boneFilter = one.filter;
                for (const FilterBone& bone : one.bones) {
                    SkeletalMeshBoneFilterEntry entry;
                    entry.bone = bone.bone == NoSuchBone
                                     ? missing
                                     : mesh.bones.bones[static_cast<usize>(bone.bone)].name;
                    entry.excludeSelf = bone.excludeSelf;
                    if (!preset.bones.TryPushBack(entry)) {
                        return false;
                    }
                }

                return true;
            }));
            REQUIRE(Apply(mesh, settings));
            const Array<Name>& removed = mesh.sourceLods[0].bonesToRemove;
            REQUIRE(removed.Size() == one.removed.Size());
            for (usize index = 0; index < removed.Size(); ++index) {
                CHECK(removed[index] ==
                      mesh.bones.bones[static_cast<usize>(one.removed[index])].name);
            }
        }
    }));
}

// 메시에 있는 본과, LOD가 쓰는 원본에 있는 섹션만 한 번씩 쓴다. 만들 수 없는 LOD에는 섹션이 없다.
TEST(SkeletalMeshLodPreset_FiltersPriorities) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 3, 2));
    const Name missing = scene.names.TryIntern("NoSuchBone").Value();
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        SkeletalMeshLodSettings settings(scene.allocator);
        REQUIRE(AddFullPreset(settings));
        REQUIRE(AddPreset(settings, [&](SkeletalMeshLodPreset& preset) noexcept {
            const Name bone = mesh.bones.bones[2].name;
            for (const Name name : {bone, missing, mesh.bones.bones[1].name, bone}) {
                if (!preset.bonesToPrioritize.TryPushBack(name)) {
                    return false;
                }
            }

            for (const int32 section : {1, 7, -1, 1, 0}) {
                if (!preset.sectionsToPrioritize.TryPushBack(section)) {
                    return false;
                }
            }

            return true;
        }));
        REQUIRE(Apply(mesh, settings));
        const SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
        REQUIRE(lod.bonesToPrioritize.Size() == 2 && lod.sectionsToPrioritize.Size() == 2);
        CHECK(lod.bonesToPrioritize[0] == mesh.bones.bones[2].name &&
              lod.bonesToPrioritize[1] == mesh.bones.bones[1].name);
        CHECK(lod.sectionsToPrioritize[0] == 1 && lod.sectionsToPrioritize[1] == 0);

        mesh.sourceLods[0].hasSource = false;
        REQUIRE(Apply(mesh, settings));
        CHECK(lod.sectionsToPrioritize.IsEmpty());
    }));
}

// 쓸 수 없는 기준은 쓸 수 있는 가장 가까운 번호가 된다. 원본 없는 LOD 0은 지금 값을 지킨다.
TEST(SkeletalMeshLodPreset_ClampsBaseLod) {
    struct BaseCase {
        int32 base = 0;
        // 원본이 있을 때와 없을 때 LOD 1의 기준이다.
        int32 authored = 0;
        int32 generated = 0;
    };
    constexpr BaseCase Cases[] = {{0, 0, 0}, {1, 1, 0}, {5, 1, 0}, {-3, 0, 0}};
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 4, 2));
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        for (const BaseCase& one : Cases) {
            for (const bool authored : {true, false}) {
                SkeletalMeshLodSettings settings(scene.allocator);
                for (uint32 lod = 0; lod < 2; ++lod) {
                    REQUIRE(AddPreset(settings, [&](SkeletalMeshLodPreset& preset) noexcept {
                        preset.reduction.baseLod = one.base;
                        return true;
                    }));
                }

                mesh.sourceLods[1].hasSource = authored;
                REQUIRE(Apply(mesh, settings));
                CHECK(mesh.sourceLods[0].reduction.baseLod == 0);
                CHECK(mesh.sourceLods[1].reduction.baseLod ==
                      (authored ? one.authored : one.generated));
            }
        }

        SkeletalMeshLodSettings settings(scene.allocator);
        REQUIRE(AddPreset(settings, [](SkeletalMeshLodPreset& preset) noexcept {
            preset.reduction.percentTriangles = 0.2f;
            return true;
        }));
        mesh.sourceLods[0].hasSource = false;
        mesh.sourceLods[0].reduction.baseLod = 7;
        auto applied = Apply(mesh, settings);
        CHECK(applied && applied.Value() && mesh.sourceLods[0].reduction.baseLod == 7 &&
              mesh.sourceLods[0].reduction.percentTriangles == 0.2f);
    }));
}

// 클립은 에셋의 것으로 바꾸고(비었으면 비운다) 덮어쓰는 클립은 지킨다. 축소 설정이 그대로면 baked
// 원본이 남고, 바뀌면 지운다.
TEST(SkeletalMeshLodPreset_BakePoseAndBakedSource) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 5, 2));
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
        MeshSource sheet(scene.allocator);
        lod.hasBakedSource = true;
        REQUIRE(BuildSheet(sheet, 8) &&
                sheet.Store(scene.sourceBulk, scene.names, lod.bakedSource) &&
                lod.bakePose.TryAssign(ClipAsset, "") &&
                lod.bakePoseOverride.TryAssign(OverrideClip, ""));
        SkeletalMeshLodSettings settings(scene.allocator);
        REQUIRE(AddFullPreset(settings));
        REQUIRE(AddPreset(settings, [&](SkeletalMeshLodPreset& preset) noexcept {
            preset.reduction = lod.reduction;
            return preset.bakePose.TryAssign(OtherClip, "Pose").IsOk();
        }));
        REQUIRE(Apply(mesh, settings));
        CHECK(lod.bakePose.asset == OtherClip &&
              lod.bakePose.objectPath.View() == StringView("Pose") &&
              lod.bakePoseOverride.asset == OverrideClip && lod.hasBakedSource);

        REQUIRE(settings.lods[1].bakePose.TryAssign(AssetId{}, ""));
        settings.lods[1].reduction.percentTriangles = 0.1f;
        REQUIRE(Apply(mesh, settings));
        CHECK(lod.bakePose.IsNull() && lod.bakePoseOverride.asset == OverrideClip &&
              !lod.hasBakedSource && lod.bakedSource.polygonGroupCount == 0);
    }));
}

// 축소 설정이 바뀌어 쓰는 원본이 달라지면 머티리얼 맵은 묶음 이름을 따라간다. 우선 섹션은 에셋의
// 번호 그대로다.
TEST(SkeletalMeshLodPreset_MovesSectionsByName) {
    constexpr StringView BodyHat[] = {"Body", "Hat"};
    constexpr StringView HatBody[] = {"Hat", "Body"};
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 6, 2));
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
        MeshSource sheet(scene.allocator);
        lod.hasSource = true;
        lod.reduction.baseLod = 1;
        REQUIRE(BuildSheet(sheet, SheetCells, true) &&
                sheet.Store(scene.sourceBulk, scene.names, lod.source) &&
                lod.lodMaterialMap.TryPushBack(2) && lod.sectionsToPrioritize.TryPushBack(1));
        SkeletalMeshLodSettings settings(scene.allocator);
        REQUIRE(AddFullPreset(settings));
        REQUIRE(AddPreset(settings, [](SkeletalMeshLodPreset& preset) noexcept {
            return preset.sectionsToPrioritize.TryPushBack(1).IsOk();
        }));
        const SkeletalLodGroupNames names[] = {{.source = BodyHat, .bakedSource = {}},
                                               {.source = HatBody, .bakedSource = {}}};
        auto applied = ApplySkeletalMeshLodPresets(mesh, settings, names, lost);
        REQUIRE(applied && applied.Value() && lost.IsEmpty());
        REQUIRE(lod.reduction.baseLod == 0 && lod.lodMaterialMap.Size() == 2);
        CHECK(lod.lodMaterialMap[0] == SkeletalMeshNoMaterialRemap && lod.lodMaterialMap[1] == 2);
        REQUIRE(lod.sectionsToPrioritize.Size() == 1);
        CHECK(lod.sectionsToPrioritize[0] == 1);
    }));
}

// 메시에서 만든 에셋을 그 메시에 쓰면 바뀌는 것이 없고, 메시를 고친 뒤에 쓰면 되돌아간다.
TEST(SkeletalMeshLodPreset_MakeRoundTrip) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 7));
    const Name profile = scene.names.TryIntern("Android").Value();
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        SkeletalMeshSourceLod& lod = mesh.sourceLods[2];
        mesh.minLod.defaultValue = 1;
        lod.screenSize.defaultValue = 0.2f;
        lod.lodHysteresis = 0.01f;
        lod.weightOfPrioritization = 2.0f;
        lod.reduction.lockEdges = true;
        REQUIRE(mesh.minLod.perPlatform.Insert(profile, 2) &&
                lod.screenSize.perPlatform.Insert(profile, 0.6f) &&
                lod.bonesToRemove.TryPushBack(mesh.bones.bones[3].name) &&
                lod.bonesToPrioritize.TryPushBack(mesh.bones.bones[1].name) &&
                lod.sectionsToPrioritize.TryPushBack(1) && lod.bakePose.TryAssign(ClipAsset, "") &&
                lod.bakePoseOverride.TryAssign(OverrideClip, ""));
        SkeletalMeshLodSettings settings(scene.allocator);
        REQUIRE(AddFullPreset(settings));
        REQUIRE(MakeSkeletalMeshLodPresets(mesh, settings));
        REQUIRE(settings.lods.Size() == 3);
        CHECK(settings.lods[2].boneFilter == SkeletalMeshBoneFilter::Remove &&
              settings.lods[2].bones.Size() == 1);
        auto same = Apply(mesh, settings);
        CHECK(same && !same.Value());

        lod.screenSize.perPlatform.Clear();
        lod.reduction.lockEdges = false;
        lod.bonesToRemove.Clear();
        mesh.minLod.defaultValue = 0;
        auto restored = Apply(mesh, settings);
        CHECK(restored && restored.Value());
        CHECK(lod.screenSize.Resolve(profile) == 0.6f && lod.reduction.lockEdges &&
              lod.bonesToRemove.Size() == 1 && mesh.minLod.defaultValue == 1);
    }));
}

// 어느 값 하나만 달라도 다르다고 하고, 메시는 그대로 둔다.
TEST(SkeletalMeshLodPreset_DiffersInAnyValue) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 9));
    const Name profile = scene.names.TryIntern("Android").Value();
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        SkeletalMeshLodSettings settings(scene.allocator);
        REQUIRE(MakeSkeletalMeshLodPresets(mesh, settings));
        REQUIRE(settings.lods.Size() == 3 && !Differs(mesh, settings));
        using Change = Delegate<bool(SkeletalMeshLodSettings&)>;
        const Change changes[] = {
            Change::CreateLambda([](SkeletalMeshLodSettings& value) noexcept {
                value.minLod.defaultValue = 1;
                return true;
            }),
            Change::CreateLambda([](SkeletalMeshLodSettings& value) noexcept {
                value.lods[1].reduction.lockEdges = true;
                return true;
            }),
            Change::CreateLambda([profile](SkeletalMeshLodSettings& value) noexcept {
                return value.lods[2].screenSize.perPlatform.Insert(profile, 0.7f).IsOk();
            }),
            Change::CreateLambda([](SkeletalMeshLodSettings& value) noexcept {
                value.lods[2].lodHysteresis = 0.03f;
                return true;
            }),
            Change::CreateLambda([](SkeletalMeshLodSettings& value) noexcept {
                value.lods[2].weightOfPrioritization = 4.0f;
                return true;
            }),
            Change::CreateLambda([&mesh](SkeletalMeshLodSettings& value) noexcept {
                return value.lods[2].bonesToPrioritize.TryPushBack(mesh.bones.bones[1].name).IsOk();
            }),
            Change::CreateLambda([](SkeletalMeshLodSettings& value) noexcept {
                return value.lods[2].sectionsToPrioritize.TryPushBack(1).IsOk();
            }),
            Change::CreateLambda([](SkeletalMeshLodSettings& value) noexcept {
                return value.lods[2].bakePose.TryAssign(ClipAsset, "").IsOk();
            })};
        for (const Change& change : changes) {
            SkeletalMeshLodSettings other(scene.allocator);
            REQUIRE(MakeSkeletalMeshLodPresets(mesh, other));
            REQUIRE(change.Execute(other));
            CHECK(Differs(mesh, other));
            CHECK(!Differs(mesh, settings));
        }
    }));
}

// 새 에셋의 기본값은 UE와 같다. 할당에 실패하면 에셋은 그대로다.
TEST(SkeletalMeshLodPreset_Defaults) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    SkeletalMeshLodSettings settings(failing);
    failing.FailOnAttempt(1);
    auto failed = MakeDefaultSkeletalMeshLodPresets(settings);
    failing.DisableFailure();
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory && settings.lods.IsEmpty());
    REQUIRE(MakeDefaultSkeletalMeshLodPresets(settings));
    REQUIRE(settings.lods.Size() == 4);
    const float screenSizes[] = {1.0f, 0.3f, 0.15f, 0.1f};
    const float percents[] = {0.5f, 0.25f, 0.125f, 0.06f};
    for (usize lod = 0; lod < 4; ++lod) {
        CHECK(settings.lods[lod].screenSize.defaultValue == screenSizes[lod]);
        CHECK(settings.lods[lod].reduction.percentTriangles == percents[lod]);
    }
}

// 할당에 실패한 되돌려 쓰기는 에셋을 바꾸지 않는다.
TEST(SkeletalMeshLodPreset_MakeKeepsAssetOnFailure) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 8));
    test::NFailAllocator failing(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        REQUIRE(mesh.sourceLods[1].bonesToRemove.TryPushBack(mesh.bones.bones[3].name));
        SkeletalMeshLodSettings settings(failing);
        settings.minLod.defaultValue = 5;
        REQUIRE(AddFullPreset(settings));
        uint64 attempt = 1;
        for (; attempt < 64; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto made = MakeSkeletalMeshLodPresets(mesh, settings);
            failing.DisableFailure();
            if (made) {
                break;
            }

            CHECK(made.Error() == ErrorCode::OutOfMemory);
            CHECK(settings.lods.Size() == 1 && settings.minLod.defaultValue == 5);
        }

        CHECK(attempt > 1 && attempt < 64);
        CHECK(settings.lods.Size() == 3 && settings.minLod.defaultValue == 0);
    }));
}

} // namespace skeletal_mesh_lod_preset_tests_file
