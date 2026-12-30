// LOD 설정 에셋을 쓰는 스킨 메시의 쿠킹 시험이다(Docs/Design/MeshAnimationAssets 6.9.3절 4): 낡은
// 메시도 에셋을 따르기, 끝난 뒤와 실패한 뒤의 되돌림, 섹션 이름 짝짓기, 너겟 키, 에셋의 클립 굽기.
#include "MeshCookNuggetScene.h"
#include "SkeletalMeshBakeScene.h"
#include "SkeletalMeshLodPresetScene.h"

#include <Base/InitializerList.h>
#include <MeshTools/SkeletalMeshLodPreset.h>
#include <MeshTools/SkeletalMeshLodPresetValues.h>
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
constexpr float BakedLift = 40.0f;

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

// LOD lod에 묶음 이름이 slot 차례인 판 원본을 준다. swapped면 섹션 둘의 자리가 반대다.
bool StoreNamedSheet(CookScene& scene, SkeletalMeshSourceLod& lod, bool swapped,
                     Span<const StringView> names) noexcept {
    MeshSource sheet(scene.allocator);
    if (!BuildSheet(sheet, SheetCells, swapped)) {
        return false;
    }

    uint32 attribute =
        sheet.FindAttribute(MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName);
    if (attribute == MeshNoAttribute) {
        auto added = sheet.AddAttribute(
            MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName, MeshValueType::Name, 1);
        if (!added) {
            return false;
        }

        attribute = added.Value();
    }

    for (uint32 section = 0; section < names.Size(); ++section) {
        if (!sheet.SetNameValue(attribute, 0, section, names[section])) {
            return false;
        }
    }

    lod.hasSource = true;
    return sheet.Store(scene.sourceBulk, scene.names, lod.source).IsOk();
}

// 천을 묶은 두 LOD가 제 원본을 갖고, 에셋은 LOD 1이 LOD 0을 줄이게 하는 장면이다. LOD 1에서 천이
// 묶인 섹션의 이름은 clothName이다.
bool MakeMovedCape(CookScene& scene, uint64 id, StringView clothName) noexcept {
    return MakeReduced(scene, id, 2) && AddCape(scene) &&
           scene.Edit([&](SkeletalMesh& mesh) noexcept {
               const StringView first[] = {"Body", "Hat"};
               const StringView second[] = {clothName, "Hat"};
               mesh.sourceLods[1].reduction.baseLod = 1;
               return StoreNamedSheet(scene, mesh.sourceLods[0], false, first) &&
                      StoreNamedSheet(scene, mesh.sourceLods[1], false, second) &&
                      mesh.sectionInfo.TryPushBack(EntryFor(1, 1, 2)).IsOk();
           });
}

// MakeMovedCape가 만든 값이 그대로인지다.
bool MovedCapeUntouched(CookScene& scene) noexcept {
    return PresetValuesUntouched(scene, 1) && CapeUntouched(scene) &&
           scene.Edit([](SkeletalMesh& mesh) noexcept {
               const SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
               const MeshSectionInfoEntry& entry = mesh.sectionInfo[0];
               return lod.reduction.baseLod == 1 && lod.clothBindings.Size() == 1 &&
                      lod.clothBindings[0].section == 0 && entry.lod == 1 && entry.section == 1 &&
                      entry.info.materialIndex == 2;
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
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh) noexcept {
        const StringView first[] = {"Body", "Hat"};
        const StringView second[] = {"Hat", "Body"};
        mesh.sourceLods[1].reduction.baseLod = 1;
        return StoreNamedSheet(scene, mesh.sourceLods[0], false, first) &&
               StoreNamedSheet(scene, mesh.sourceLods[1], true, second) &&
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

// 에셋이 천을 묶은 LOD의 원본을 바꾸면 이름이 같은 섹션에 다시 묶어 쿠킹하고, 그런 섹션이 없으면 그
// LOD에는 천이 없다. 어느 쪽이든 메시의 천과 섹션 값은 쿠킹 전으로 돌아온다.
TEST(SkeletalMeshCookLodPreset_RestoresMovedCloth) {
    struct Case {
        StringView name;
        bool bound;
    };

    for (const Case& one : {Case{"Body", true}, Case{"Cape", false}}) {
        // 적용이 기준 본을 다시 정한다는 것을 먼저 본다. 아니면 아래의 되돌림을 시험하지 못한다.
        CookScene applied;
        REQUIRE(applied.ready && MakeMovedCape(applied, 6, one.name));
        SkeletalMeshLodSettings direct(applied.allocator);
        Array<LostClothBinding> lost(applied.allocator);
        REQUIRE(FillPresets(applied, direct));
        const StringView first[] = {"Body", "Hat"};
        const StringView second[] = {one.name, "Hat"};
        const SkeletalLodGroupNames groups[] = {{.source = first, .bakedSource = {}},
                                                {.source = second, .bakedSource = {}}};
        REQUIRE(applied.Edit([&](SkeletalMesh& mesh) noexcept {
            return ApplySkeletalMeshLodPresets(mesh, direct, groups, lost).IsOk() &&
                   (mesh.clothing[0].referenceBoneIndex != 0) == one.bound &&
                   (mesh.clothing[0].lodMap[1] != ClothNoLod) == one.bound;
        }));
        CHECK(lost.IsEmpty() == one.bound);

        CookScene scene;
        REQUIRE(scene.ready && MakeMovedCape(scene, 6, one.name));
        LodSettingsAsset asset(scene);
        REQUIRE(asset.ready && asset.Assign());
        REQUIRE(asset.Edit([&](SkeletalMeshLodSettings& settings) noexcept {
            return FillPresets(scene, settings);
        }));
        SkeletalMeshCookProcessor processor;
        CookOut out(scene.allocator);
        Loaded loaded;
        const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
        CHECK(!mesh->renderData.lods[0].clothSections.IsEmpty());
        CHECK(mesh->renderData.lods[1].clothSections.IsEmpty() != one.bound);
        CHECK(MovedCapeUntouched(scene));

        constexpr uint64 Attempts = 80;
        test::NFailAllocator failing(scene.allocator);
        scene.cookAllocator = &failing;
        for (uint64 attempt = 1; attempt <= Attempts; ++attempt) {
            failing.FailOnAttempt(attempt);
            CookOut broken(scene.allocator);
            auto cooked = scene.Cook(processor, broken);
            failing.DisableFailure();
            CHECK(!cooked && cooked.Error() == ErrorCode::OutOfMemory);
            REQUIRE(MovedCapeUntouched(scene));
        }

        scene.cookAllocator = nullptr;
    }
}

// 떠 둔 값과 맞바꾸면 적용하기 전의 메시이고, 다시 맞바꾸면 적용한 메시다. 뜨다가 실패해도 메시는
// 그대로다.
TEST(SkeletalMeshLodPresetValues_SwapsAroundApply) {
    CookScene scene;
    REQUIRE(scene.ready && MakeMovedCape(scene, 6, "Body"));
    // MovedCapeUntouched는 메시가 설정 에셋을 가리키는지도 본다.
    LodSettingsAsset asset(scene);
    REQUIRE(asset.ready && asset.Assign());
    SkeletalMeshLodSettings settings(scene.allocator);
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(FillPresets(scene, settings));
    const StringView names[] = {"Body", "Hat"};
    const SkeletalLodGroupNames groups[] = {{.source = names, .bakedSource = {}},
                                            {.source = names, .bakedSource = {}}};
    test::NFailAllocator failing(scene.allocator);
    failing.FailOnAttempt(1);
    SkeletalMeshLodPresetValues broken(failing);
    SkeletalMeshLodPresetValues values(scene.allocator);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh) noexcept {
        const auto copied = broken.Copy(mesh);
        CHECK(!copied && copied.Error() == ErrorCode::OutOfMemory);
        return values.Copy(mesh).IsOk() &&
               ApplySkeletalMeshLodPresets(mesh, settings, groups, lost).IsOk() &&
               mesh.clothing[0].referenceBoneIndex != 0;
    }));
    CHECK(!MovedCapeUntouched(scene));
    const auto swap = [&values](SkeletalMesh& mesh) noexcept {
        values.Swap(mesh);
        return true;
    };
    REQUIRE(scene.Edit(swap));
    CHECK(MovedCapeUntouched(scene));
    REQUIRE(scene.Edit(swap));
    CHECK(!MovedCapeUntouched(scene));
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

// 에셋이 고른 클립을 굽는다. 뺄 본도 에셋의 것이다. 메시의 값만 보면 굽는 LOD가 없다.
TEST(SkeletalMeshCookLodPreset_BakesTheClipOfTheAsset) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 5, 2));
    BakeAssets assets(scene);
    const ObjectHandle skeleton = assets.AddSkeleton(SkeletonSeed);
    Vec3 first(animation_test::PoseFor(3).translation);
    first.z += BakedLift;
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
    // 마지막 본의 열만 클립의 자리로 올라간다. 판의 물결보다 훨씬 높다.
    const auto isRaised = [&](const SkinnedRenderLod& lod) noexcept {
        const Package* package = scene.LoadedPackage(loaded);
        auto bytes = package->BulkBytes(lod.data);
        if (!bytes) {
            return false;
        }

        const auto* const positions =
            reinterpret_cast<const Vec3*>(bytes.Value().Data() + lod.positions.offset);
        for (uint32 vertex = 0; vertex < lod.vertexCount; ++vertex) {
            if (positions[vertex].z > BakedLift * 0.5f) {
                return true;
            }
        }

        return false;
    };
    CHECK(!isRaised(mesh->renderData.lods[0]) && isRaised(mesh->renderData.lods[1]));
    CHECK(PresetValuesUntouched(scene));
}

} // namespace skeletal_mesh_cook_lod_preset_tests_file
