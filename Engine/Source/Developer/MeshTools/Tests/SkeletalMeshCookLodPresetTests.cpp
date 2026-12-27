// LOD 설정 에셋을 쓰는 스킨 메시의 쿠킹 시험이다(Docs/Design/MeshAnimationAssets 6.9.3절 4): 낡은
// 메시도 에셋을 따르기, 끝난 뒤와 실패한 뒤의 되돌림, 섹션 이름 짝짓기, 너겟 키, 에셋의 클립 굽기.
#include "MeshCookNuggetScene.h"
#include "SkeletalMeshBakeScene.h"
#include "SkeletalMeshLodPresetScene.h"

#include <Base/InitializerList.h>
#include <MeshTools/SkeletalMeshLodPreset.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
namespace skeletal_mesh_cook_lod_preset_tests_file {

namespace {

using namespace rocks::skinned_mesh_test;
using namespace rocks::test::skeletal_mesh_bake_test;
using namespace rocks::test::skeletal_mesh_lod_preset_test;
using rocks::test::mesh_cook_nugget_test::NuggetScene;
using rocks::test::skeletal_mesh_cook_test::AddCape;
using rocks::test::skeletal_mesh_cook_test::CapeUntouched;
using rocks::test::skeletal_mesh_cook_test::CookAndLoad;
using rocks::test::skeletal_mesh_cook_test::CookOut;
using rocks::test::skeletal_mesh_cook_test::Loaded;
using rocks::test::skeletal_mesh_cook_test::SameBytes;

constexpr float PresetScreen = 0.2f;
constexpr float PresetPercent = 0.25f;

// LOD 1을 1/4로 줄이고 본 3을 빼는 LOD 둘짜리 값이다. minLod는 1이다.
bool FillPresets(CookScene& scene, SkeletalMeshLodSettings& settings) noexcept {
    Name bone;
    const bool read = scene.Edit([&](SkeletalMesh& mesh) noexcept {
        bone = mesh.bones.bones[3].name;
        return true;
    });
    settings.minLod.defaultValue = 1;
    return read && AddFullPreset(settings) &&
           AddPreset(settings, [&](SkeletalMeshLodPreset& preset) noexcept {
               SkeletalMeshBoneFilterEntry entry;
               entry.bone = bone;
               preset.screenSize.defaultValue = PresetScreen;
               preset.reduction.percentTriangles = PresetPercent;
               return preset.bones.TryPushBack(entry).IsOk();
           });
}

// MakeReduced가 만든 LOD 값과 섹션 정보 수가 그대로인지다.
bool PresetValuesUntouched(CookScene& scene, usize sectionEntries = 0) noexcept {
    return scene.EditorUntouched() && scene.Edit([&](SkeletalMesh& mesh) noexcept {
        const SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
        return lod.reduction.percentTriangles == 0.5f && lod.bonesToRemove.IsEmpty() &&
               lod.screenSize.defaultValue == SkeletalMeshSourceLod::DefaultScreenSize &&
               mesh.sectionInfo.Size() == sectionEntries && !mesh.lodSettings.Handle().IsNull();
    });
}

} // namespace

// 메시에 옮겨 둔 값이 낡았어도 결과는 값을 옮긴 메시와 byte까지 같고, 편집 객체는 그대로다.
TEST(SkeletalMeshCookLodPreset_FollowsTheAsset) {
    CookScene applied;
    REQUIRE(applied.ready && MakeReduced(applied, 1, 2));
    {
        SkeletalMeshLodSettings settings(applied.allocator);
        Array<LostClothBinding> lost(applied.allocator);
        REQUIRE(FillPresets(applied, settings));
        REQUIRE(applied.Edit([&](SkeletalMesh& mesh) noexcept {
            return ApplySkeletalMeshLodPresets(mesh, settings, {}, lost).IsOk();
        }));
    }

    CookScene stale;
    REQUIRE(stale.ready && MakeReduced(stale, 1, 2));
    LodSettingsAsset asset(stale);
    REQUIRE(asset.ready && asset.Assign());
    REQUIRE(asset.Edit(
        [&](SkeletalMeshLodSettings& settings) noexcept { return FillPresets(stale, settings); }));
    SkeletalMeshCookProcessor processor;
    CookOut expected(applied.allocator);
    REQUIRE(applied.Cook(processor, expected));
    CookOut out(stale.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(stale, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
    CHECK(SameBytes(out.sink.Bytes(), expected.sink.Bytes()));
    CHECK(mesh->minLod.defaultValue == 1 && mesh->renderData.lods[1].screenSize == PresetScreen);
    CHECK(mesh->renderData.lods[1].requiredBones.Size() == SheetBones - 1);
    CHECK(Triangles(mesh->renderData.lods[1]) <= SheetTriangles / 4);
    CHECK(PresetValuesUntouched(stale));
}

// 에셋이 LOD 1의 원본을 바꾸면 섹션 값은 원본의 묶음 이름을 따라간다. LOD 1의 섹션 0(Hat)에 준
// 머티리얼이 LOD 0의 섹션 1(Hat)로 간다.
TEST(SkeletalMeshCookLodPreset_MovesSectionsByName) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 2, 2));
    const auto store = [&](SkeletalMeshSourceLod& lod, bool swapped) noexcept {
        MeshSource sheet(scene.allocator);
        if (!BuildSheet(sheet, SheetCells, swapped)) {
            return false;
        }

        uint32 attribute =
            sheet.FindAttribute(MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName);
        if (attribute == MeshNoAttribute) {
            auto added =
                sheet.AddAttribute(MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName,
                                   MeshValueType::Name, 1);
            if (!added) {
                return false;
            }

            attribute = added.Value();
        }

        lod.hasSource = true;
        return sheet.SetNameValue(attribute, 0, swapped ? 1 : 0, "Body").IsOk() &&
               sheet.SetNameValue(attribute, 0, swapped ? 0 : 1, "Hat").IsOk() &&
               sheet.Store(scene.sourceBulk, scene.names, lod.source).IsOk();
    };
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh) noexcept {
        mesh.sourceLods[1].reduction.baseLod = 1;
        return store(mesh.sourceLods[0], false) && store(mesh.sourceLods[1], true) &&
               mesh.sourceLods[1].lodMaterialMap.TryPushBack(2).IsOk();
    }));
    LodSettingsAsset asset(scene);
    REQUIRE(asset.ready && asset.Assign());
    REQUIRE(asset.Edit(
        [&](SkeletalMeshLodSettings& settings) noexcept { return FillPresets(scene, settings); }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
    const Array<MeshRenderSection>& sections = mesh->renderData.lods[1].sections;
    REQUIRE(sections.Size() == SheetSections);
    CHECK(sections[1].materialIndex == 2 && sections[0].materialIndex != 2);
    CHECK(scene.Edit([](SkeletalMesh& value) noexcept {
        const SkeletalMeshSourceLod& lod = value.sourceLods[1];
        return lod.lodMaterialMap.Size() == 1 && lod.lodMaterialMap[0] == 2 &&
               lod.reduction.baseLod == 1;
    }));
}

// 쓰기에 실패해도, 어느 할당이 실패해도 메시는 전의 값이다. 천이 있으면 천도 그대로다.
TEST(SkeletalMeshCookLodPreset_RestoresOnFailure) {
    class FailingSink final : public PackageSink {
    public:
        Result<void> Append(Span<const uint8>) noexcept override {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        Result<void> WriteAt(uint64, Span<const uint8>) noexcept override {
            return Result<void>::Failure(ErrorCode::IoError);
        }
    };

    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 3, 2) && AddCape(scene));
    REQUIRE(scene.Edit([](SkeletalMesh& mesh) noexcept {
        return mesh.sectionInfo.TryPushBack(EntryFor(0, 1, 2)).IsOk();
    }));
    LodSettingsAsset asset(scene);
    REQUIRE(asset.ready && asset.Assign());
    REQUIRE(asset.Edit(
        [&](SkeletalMeshLodSettings& settings) noexcept { return FillPresets(scene, settings); }));
    SkeletalMeshCookProcessor processor;
    FailingSink sink;
    scene.sinkOverride = &sink;
    CookOut write(scene.allocator);
    CHECK(!scene.Cook(processor, write));
    scene.sinkOverride = nullptr;
    CHECK(PresetValuesUntouched(scene, 1) && CapeUntouched(scene));

    // 앞의 할당들은 사본 만들기와 적용이다.
    constexpr uint64 Attempts = 80;
    test::NFailAllocator failing(scene.allocator);
    scene.cookAllocator = &failing;
    for (uint64 attempt = 1; attempt <= Attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        CookOut out(scene.allocator);
        auto cooked = scene.Cook(processor, out);
        failing.DisableFailure();
        CHECK(!cooked && cooked.Error() == ErrorCode::OutOfMemory);
        REQUIRE(PresetValuesUntouched(scene, 1) && CapeUntouched(scene));
    }

    scene.cookAllocator = nullptr;
}

// 에셋만 고쳐도 너겟 키가 바뀐다. 같은 값이면 적중한다. 화면 크기는 키에 없어 빌드 없이 새 값이다.
TEST(SkeletalMeshCookLodPreset_NuggetKey) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 4, 2));
    LodSettingsAsset asset(scene);
    REQUIRE(asset.ready && asset.Assign());
    REQUIRE(asset.Edit(
        [&](SkeletalMeshLodSettings& settings) noexcept { return FillPresets(scene, settings); }));
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-lod-preset-nuggets");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    const auto cook = [&]() noexcept {
        CookOut out(scene.allocator);
        const uint64 before = processor.Builds();
        CHECK(scene.Cook(processor, out, nuggets.cache.Get()));
        return processor.Builds() - before;
    };
    CHECK(cook() == 2);
    CHECK(cook() == 0);
    const auto setPreset = [&](float screen, float percent) noexcept {
        return asset.Edit([&](SkeletalMeshLodSettings& settings) noexcept {
            settings.lods[1].screenSize.defaultValue = screen;
            settings.lods[1].reduction.percentTriangles = percent;
            return true;
        });
    };
    REQUIRE(setPreset(0.1f, PresetPercent));
    CHECK(cook() == 0);
    REQUIRE(setPreset(0.1f, 0.4f));
    CHECK(cook() == 2);
    CHECK(PresetValuesUntouched(scene));
}

// 에셋이 고른 클립을 연다. 뺄 본도 에셋의 것이다. 메시의 값만 보면 굽는 LOD가 없다.
TEST(SkeletalMeshCookLodPreset_BakesTheClipOfTheAsset) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 5, 2));
    BakeAssets assets(scene);
    const ObjectHandle skeleton = assets.AddSkeleton(SkeletonSeed);
    Vec3 first(animation_test::PoseFor(3).translation);
    first.z += 40.0f;
    REQUIRE(assets.UseSkeleton(skeleton) && assets.AddClip(ClipSeed, skeleton, 3, first));
    LodSettingsAsset asset(scene);
    REQUIRE(asset.ready && asset.Assign());
    REQUIRE(asset.Edit([&](SkeletalMeshLodSettings& settings) noexcept {
        return FillPresets(scene, settings) &&
               settings.lods[1].bakePose.TryAssign(MeshId(ClipSeed), "").IsOk();
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
    CHECK(assets.Opens(ClipSeed) == 1u && out.warnings.IsEmpty());
    CHECK(PresetValuesUntouched(scene));
}

} // namespace skeletal_mesh_cook_lod_preset_tests_file
