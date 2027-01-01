// 줄여 만드는 스킨 LOD의 쿠킹 시험이다(Docs/Design/MeshAnimationAssets 6.8절): 기준 LOD를 차례로
// 줄이기, 제 원본 줄이기, 못 쓰는 기준, 빼는 섹션, 섹션 정보 이어받기, 머티리얼 맵, morph, 천
// 바인딩, 본 빼기, 뺀 본의 pose 굽기, 너겟 적중과 키, 서버 프로파일.
#include "MeshCookNuggetScene.h"
#include "SkeletalMeshBakeScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <MeshTools/MeshSectionEditing.h>

using namespace rocks;
namespace skeletal_mesh_cook_reduction_tests_file {

namespace {

using namespace rocks::skinned_mesh_test;
using rocks::test::mesh_cook_nugget_test::NuggetScene;
using rocks::test::skeletal_mesh_cook_test::AddCape;
using rocks::test::skeletal_mesh_cook_test::CapeUntouched;
using rocks::test::skeletal_mesh_cook_test::CookAndLoad;
using rocks::test::skeletal_mesh_cook_test::CookOut;
using rocks::test::skeletal_mesh_cook_test::CookScene;
using rocks::test::skeletal_mesh_cook_test::CountWarnings;
using rocks::test::skeletal_mesh_cook_test::Loaded;
using rocks::test::skeletal_mesh_cook_test::SameBytes;
using namespace rocks::test::skeletal_mesh_bake_test;

bool Contains(const Array<uint16>& bones, uint16 bone) noexcept {
    for (const uint16 each : bones) {
        if (each == bone) {
            return true;
        }
    }

    return false;
}

// 쿠킹한 LOD의 정점 위치다. 읽지 못하면 비어 있다.
Span<const Vec3> PositionsOf(CookScene& scene, const Loaded& loaded,
                             const SkinnedRenderLod& lod) noexcept {
    const Package* const package = scene.LoadedPackage(loaded);
    if (package == nullptr || lod.positions.byteSize != uint64{lod.vertexCount} * sizeof(Vec3)) {
        return {};
    }

    auto bytes = package->BulkBytes(lod.data);
    return bytes ? Span<const Vec3>(
                       reinterpret_cast<const Vec3*>(bytes.Value().Data() + lod.positions.offset),
                       lod.vertexCount)
                 : Span<const Vec3>{};
}

// 본 0에 붙은 왼쪽 정점은 제자리에, 나머지는 lift만큼 올라가 있는지다.
bool LiftedRight(Span<const Vec3> positions, float lift) noexcept {
    // 본 0의 마지막 열과 본 1의 첫 열 사이다. 축소는 정점을 새 자리에 두지 않는다.
    constexpr float Column = SheetSize / static_cast<float>(SheetCells);
    constexpr float FirstMovedX = SheetSize / static_cast<float>(SheetBones) - Column * 0.5f;
    constexpr float Wave = 1.3f;
    bool left = false;
    bool right = false;
    for (const Vec3& position : positions) {
        const bool moved = position.x > FirstMovedX;
        const float height = moved ? position.z - lift : position.z;
        if (height < -0.1f || height > Wave) {
            return false;
        }

        left = left || !moved;
        right = right || moved;
    }

    return left && right;
}

} // namespace

// LOD 1은 LOD 0의, LOD 2는 LOD 1의 절반이다. 본·필요 본·화면 크기는 LOD 정보대로이고 경고가 없다.
TEST(SkeletalMeshCookReduction_ChainsLods) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 1));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sourceLods[1].screenSize.defaultValue = 0.4f;
        value.sourceLods[2].screenSize.defaultValue = 0.2f;
        value.sourceLods[1].lodHysteresis = 0.05f;
        return true;
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
    CHECK(processor.Builds() == 3 && out.warnings.IsEmpty());
    const uint32 half = Triangles(mesh->renderData.lods[1]);
    const uint32 quarter = Triangles(mesh->renderData.lods[2]);
    CHECK(Triangles(mesh->renderData.lods[0]) == SheetTriangles);
    CHECK(half <= SheetTriangles / 2 && half >= SheetTriangles * 45 / 100);
    CHECK(quarter <= half / 2 + 1 && quarter >= half * 40 / 100);
    CHECK(mesh->renderData.lods[1].screenSize == 0.4f &&
          mesh->renderData.lods[1].lodHysteresis == 0.05f &&
          mesh->renderData.lods[2].screenSize == 0.2f);
    for (const SkinnedRenderLod& lod : mesh->renderData.lods) {
        CHECK(lod.sections.Size() == SheetSections && lod.boneMap.Size() == SheetBones &&
              lod.requiredBones.Size() == SheetBones);
    }

    CHECK(scene.EditorUntouched());
}

// 기준이 자기 번호면 제 원본을 줄인다. 뒤 LOD는 그 결과를 줄인다.
TEST(SkeletalMeshCookReduction_ReducesOwnSource) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 2));
    constexpr uint32 OwnCells = 8;
    REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
        value.sourceLods[1].reduction.baseLod = 1;
        return StoreSheet(scene, value.sourceLods[1], OwnCells);
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
    CHECK(out.warnings.IsEmpty());
    const uint32 own = Triangles(mesh->renderData.lods[1]);
    constexpr uint32 OwnTriangles = OwnCells * OwnCells * 2;
    CHECK(own <= OwnTriangles / 2 && own >= OwnTriangles * 40 / 100);
    CHECK(Triangles(mesh->renderData.lods[2]) <= own / 2 + 1);
}

// 못 쓰는 기준(뒤 LOD, 음수, 원본 없는 자기 번호)은 LOD 0으로 바꾸고 경고한다.
TEST(SkeletalMeshCookReduction_ReplacesUnusableBase) {
    CookScene plain;
    REQUIRE(plain.ready && MakeReduced(plain, 3, 2));
    SkeletalMeshCookProcessor processor;
    CookOut expected(plain.allocator);
    REQUIRE(plain.Cook(processor, expected));
    for (const int32 base : {1, 2, -1}) {
        CookScene scene;
        REQUIRE(scene.ready && MakeReduced(scene, 3, 2));
        REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
            value.sourceLods[1].reduction.baseLod = base;
            return true;
        }));
        CookOut out(scene.allocator);
        REQUIRE(scene.Cook(processor, out));
        CHECK(out.warnings.Size() == 1 &&
              CountWarnings(out, AssetDiagnosticCode::UnsupportedSetting) == 1);
        CHECK(!out.warnings.IsEmpty() && out.warnings[0].setting == 1);
        CHECK(SameBytes(out.sink.Bytes(), expected.sink.Bytes()));
    }
}

// 원본이 없는 LOD 0과 그것을 줄이는 LOD는 빠진다. 남은 LOD의 기준은 쿠킹 LOD 번호로 이어진다.
TEST(SkeletalMeshCookReduction_DropsLodsWithoutBase) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 4, 4));
    REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
        value.sourceLods[0].hasSource = false;
        value.sourceLods[1].reduction.percentTriangles = 1.0f;
        value.sourceLods[1].reduction.percentVertices = 1.0f;
        value.sourceLods[2].reduction.baseLod = 0;
        value.sourceLods[3].reduction.baseLod = 1;
        value.minLod.defaultValue = 3;
        return StoreSheet(scene, value.sourceLods[1], SheetCells);
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
    CHECK(CountWarnings(out, AssetDiagnosticCode::UnsupportedSetting) == 2);
    CHECK(mesh->minLod.defaultValue == 1);
    CHECK(Triangles(mesh->renderData.lods[0]) == SheetTriangles);
    CHECK(Triangles(mesh->renderData.lods[1]) <= SheetTriangles / 2);
}

// 기준에서 끈 섹션과 generateUpToLodIndex가 자기보다 앞인 섹션은 줄인 LOD에서 비고, 비율은 남은
// 삼각형에 대한 것이다. LOD 0은 그대로다.
TEST(SkeletalMeshCookReduction_DropsSections) {
    for (const bool disabled : {true, false}) {
        CookScene scene;
        REQUIRE(scene.ready && MakeReduced(scene, 5));
        REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
            MeshSectionInfoEntry entry = EntryFor(0, 1, 1);
            entry.info.disabled = disabled;
            entry.info.generateUpToLodIndex = disabled ? -1 : 1;
            return value.sectionInfo.TryPushBack(entry).IsOk();
        }));
        SkeletalMeshCookProcessor processor;
        CookOut out(scene.allocator);
        Loaded loaded;
        const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
        CHECK(Triangles(mesh->renderData.lods[0]) == SheetTriangles);
        const Array<MeshRenderSection>& middle = mesh->renderData.lods[1].sections;
        const Array<MeshRenderSection>& last = mesh->renderData.lods[2].sections;
        REQUIRE(middle.Size() == SheetSections && last.Size() == SheetSections);
        // generateUpToLodIndex 1은 LOD 1까지 남긴다.
        CHECK((middle[1].triangleCount == 0) == disabled);
        CHECK(last[1].triangleCount == 0 && last[0].triangleCount != 0);
        CHECK(middle[1].disabled == disabled);
        if (disabled) {
            CHECK(middle[0].triangleCount <= SheetTriangles / 4 &&
                  middle[0].triangleCount >= SheetTriangles / 4 * 80 / 100);
        }
    }
}

// 표에 자기 섹션이 모두 없는 LOD는 기준의 섹션 정보를 쓴다. 일부만 있어도 그렇다. LOD 머티리얼 맵은
// 그 뒤에 굽는다.
TEST(SkeletalMeshCookReduction_InheritsSections) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 6));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        MeshSectionInfoEntry first = EntryFor(0, 0, 2);
        first.info.castShadow = false;
        MeshSectionInfoEntry partial = EntryFor(1, 0, 0);
        MeshSectionInfoEntry own = EntryFor(2, 0, 1);
        own.info.recomputeTangent = true;
        for (const MeshSectionInfoEntry& entry :
             {first, EntryFor(0, 1, 1), partial, own, EntryFor(2, 1, 0)}) {
            if (!value.sectionInfo.TryPushBack(entry)) {
                return false;
            }
        }

        // LOD 2의 섹션 0만 슬롯 2로 바꾼다.
        return value.sourceLods[2].lodMaterialMap.TryPushBack(2).IsOk();
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
    const Array<MeshRenderSection>& inherited = mesh->renderData.lods[1].sections;
    const Array<MeshRenderSection>& own = mesh->renderData.lods[2].sections;
    CHECK(inherited[0].materialIndex == 2 && !inherited[0].castShadow &&
          !inherited[0].recomputeTangent && inherited[1].materialIndex == 1);
    CHECK(own[0].materialIndex == 2 && own[0].castShadow && own[0].recomputeTangent &&
          own[1].materialIndex == 0);
}

// 편집 함수가 쓴 섹션 값을 쿠킹이 쓴다. 섹션 하나를 고쳐도 다른 섹션은 이어받던 값을 지킨다.
TEST(SkeletalMeshCookReduction_UsesEditedSections) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 7));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        if (!value.sectionInfo.TryPushBack(EntryFor(0, 1, 2))) {
            return false;
        }

        CHECK(SkeletalMeshSectionLod(value, 1) == 0 && SkeletalMeshSectionLod(value, 2) == 0);
        MeshSectionInfo info = SkeletalMeshSectionInfoForEdit(value, 1, 0);
        info.castShadow = false;
        auto written = SetSkeletalMeshSectionInfo(value, 1, 0, info);
        CHECK(SkeletalMeshSectionLod(value, 1) == 1 && SkeletalMeshSectionLod(value, 2) == 1);
        return written && written.Value();
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
    CHECK(mesh->renderData.lods[0].sections[0].castShadow);
    for (const uint32 lod : {1u, 2u}) {
        CHECK(!mesh->renderData.lods[lod].sections[0].castShadow &&
              mesh->renderData.lods[lod].sections[1].castShadow &&
              mesh->renderData.lods[lod].sections[1].materialIndex == 2);
    }
}

// morph는 옮기는 설정을 켠 단계가 끊기지 않을 때만 남는다.
TEST(SkeletalMeshCookReduction_KeepsMorphTargets) {
    for (const bool first : {false, true}) {
        CookScene scene;
        REQUIRE(scene.ready && MakeReduced(scene, 8));
        REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
            value.sourceLods[1].reduction.remapMorphTargets = first;
            value.sourceLods[2].reduction.remapMorphTargets = true;
            return true;
        }));
        SkeletalMeshCookProcessor processor;
        CookOut out(scene.allocator);
        Loaded loaded;
        const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
        REQUIRE(mesh->renderData.lods[0].morphTargets.Size() == 1);
        for (const uint32 lod : {1u, 2u}) {
            const SkinnedRenderLod& reduced = mesh->renderData.lods[lod];
            REQUIRE(reduced.morphTargets.Size() == (first ? 1u : 0u));
            if (first) {
                CHECK(reduced.morphTargets[0].name ==
                      mesh->renderData.lods[0].morphTargets[0].name);
                CHECK(reduced.morphTargets[0].deltaCount == reduced.vertexCount);
            }
        }
    }
}

// 줄인 LOD의 천은 줄인 정점에 묶는다. 그 섹션을 빼면 바인딩도 빼고 경고한다.
TEST(SkeletalMeshCookReduction_ClothBindings) {
    for (const bool dropped : {false, true}) {
        CookScene scene;
        REQUIRE(scene.ready && MakeReduced(scene, 9) && AddCape(scene));
        REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
            MeshSectionInfoEntry entry = EntryFor(0, 0, 0);
            entry.info.generateUpToLodIndex = dropped ? 0 : -1;
            return value.sectionInfo.TryPushBack(entry).IsOk();
        }));
        SkeletalMeshCookProcessor processor;
        CookOut out(scene.allocator);
        Loaded loaded;
        const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
        REQUIRE(mesh->renderData.lods[0].clothSections.Size() == 1);
        CHECK(CountWarnings(out, AssetDiagnosticCode::UnsupportedSetting) == (dropped ? 1u : 0u));
        const SkinnedRenderLod& last = mesh->renderData.lods[2];
        REQUIRE(last.clothSections.Size() == (dropped ? 0u : 1u));
        if (!dropped) {
            const MeshRenderSection& section = last.sections[0];
            CHECK(last.clothSections[0].clothLod == 1 &&
                  last.clothSections[0].mappings.byteSize ==
                      uint64{section.maxVertex - section.minVertex + 1} *
                          ClothRenderInfluencesSingle * ClothRenderMappingBytes);
        }

        CHECK(CapeUntouched(scene));
    }
}

// 뺀 본은 bone map과 필요 본에서 빠진다. 묶인 천이 읽는 본은 필요 본에 남는다. 메시에 없는 이름은
// 넘어간다. 줄이지 않는 LOD에서도 뺀다.
TEST(SkeletalMeshCookReduction_RemovesBones) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 10) && AddCape(scene));
    const Name missing = scene.names.TryIntern("NoSuchBone").Value();
    REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
        // LOD 2(천 바인딩 있음)는 본 1부터 끝까지, LOD 0은 본 3만 뺀다.
        return value.sourceLods[2].bonesToRemove.TryPushBack(value.bones.bones[1].name).IsOk() &&
               value.sourceLods[2].bonesToRemove.TryPushBack(missing).IsOk() &&
               value.sourceLods[0].bonesToRemove.TryPushBack(value.bones.bones[3].name).IsOk();
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
    const SkinnedRenderLod& first = mesh->renderData.lods[0];
    CHECK(first.boneMap.Size() == 3 && !Contains(first.boneMap, 3) &&
          !Contains(first.requiredBones, 3) && first.requiredBones.Size() == 3);
    // LOD 1은 본을 뺀 LOD 0의 결과를 줄이므로 정점이 본 3에 붙지 않는다.
    const SkinnedRenderLod& second = mesh->renderData.lods[1];
    CHECK(!Contains(second.boneMap, 3));
    // 그래도 LOD 1의 뺄 본 목록에는 없으므로 본 3을 계산한다.
    CHECK(second.requiredBones.Size() == SheetBones && Contains(second.requiredBones, 3));
    const SkinnedRenderLod& last = mesh->renderData.lods[2];
    CHECK(last.boneMap.Size() == 1 && last.boneMap[0] == 0);
    CHECK(last.requiredBones.Size() == 2 && Contains(last.requiredBones, 1));
    CHECK(mesh->bones.bones.Size() == SheetBones);
}

// 뺀 본은 클립의 첫 프레임 자리에 굽는다. LOD 1을 줄이는 LOD 2는 구운 모양에서 시작한다. LOD 0은
// 그대로다.
TEST(SkeletalMeshCookReduction_BakesTheRemovedBonePose) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 21));
    BakeAssets assets(scene);
    const ObjectHandle skeleton = assets.AddSkeleton(SkeletonSeed);
    constexpr float Lift = 40.0f;
    Vec3 first(animation_test::PoseFor(1).translation);
    first.z += Lift;
    REQUIRE(assets.UseSkeleton(skeleton) && assets.AddClip(ClipSeed, skeleton, 1, first) &&
            BakeLod(scene, 1, 1, ClipSeed));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
    CHECK(out.warnings.IsEmpty() && assets.Opens(ClipSeed) == 1u);
    const SkinnedRenderLod& baked = mesh->renderData.lods[1];
    CHECK(baked.boneMap.Size() == 1 && baked.requiredBones.Size() == 1);
    CHECK(LiftedRight(PositionsOf(scene, loaded, mesh->renderData.lods[0]), 0.0f));
    CHECK(LiftedRight(PositionsOf(scene, loaded, baked), Lift));
    CHECK(LiftedRight(PositionsOf(scene, loaded, mesh->renderData.lods[2]), Lift));
    CHECK(scene.EditorUntouched());
}

// 줄이기는 구운 모양을 본다(UE와 같다). 위로만 옮기는 pose이므로, 줄인 뒤에 구웠다면 남은 정점의 x,
// y가 굽지 않은 것과 같았을 것이다. 원본을 바로 줄이는 LOD와 앞 LOD를 줄이는 LOD 모두 본다.
TEST(SkeletalMeshCookReduction_BakesBeforeReducing) {
    for (const uint32 lod : {0u, 1u}) {
        CookScene flatScene;
        CookScene raisedScene;
        REQUIRE(flatScene.ready && raisedScene.ready);
        BakeAssets flatAssets(flatScene);
        BakeAssets raisedAssets(raisedScene);
        SkeletalMeshCookProcessor processor;
        Loaded flatLoaded;
        Loaded raisedLoaded;
        const auto cook = [&](CookScene& scene, BakeAssets& assets, uint64 clip,
                              Loaded& loaded) noexcept -> const SkeletalMesh* {
            Vec3 lifted(animation_test::PoseFor(1).translation);
            lifted.z += 40.0f;
            const bool made = MakeReduced(scene, 25, 2);
            const ObjectHandle skeleton = assets.AddSkeleton(SkeletonSeed);
            CHECK(made && assets.UseSkeleton(skeleton) &&
                  assets.AddClip(ClipSeed, skeleton, 1, lifted) && BakeLod(scene, lod, 1, clip));
            CHECK(scene.Edit([&](SkeletalMesh& value) noexcept {
                value.sourceLods[0].reduction.percentTriangles = lod == 0 ? 0.5f : 1.0f;
                return true;
            }));
            CookOut out(scene.allocator);
            return CookAndLoad(scene, processor, out, loaded);
        };
        const SkeletalMesh* flatMesh = cook(flatScene, flatAssets, 0, flatLoaded);
        const SkeletalMesh* raisedMesh = cook(raisedScene, raisedAssets, ClipSeed, raisedLoaded);
        REQUIRE(flatMesh != nullptr && flatMesh->renderData.lods.Size() == 2 &&
                raisedMesh != nullptr && raisedMesh->renderData.lods.Size() == 2);
        const Span<const Vec3> flat =
            PositionsOf(flatScene, flatLoaded, flatMesh->renderData.lods[lod]);
        const Span<const Vec3> raised =
            PositionsOf(raisedScene, raisedLoaded, raisedMesh->renderData.lods[lod]);
        REQUIRE(!flat.IsEmpty() && !raised.IsEmpty());
        bool sameVertices = flat.Size() == raised.Size();
        for (usize vertex = 0; sameVertices && vertex < flat.Size(); ++vertex) {
            sameVertices = flat[vertex].x == raised[vertex].x && flat[vertex].y == raised[vertex].y;
        }

        CHECK(!sameVertices && LiftedRight(flat, 0.0f) && LiftedRight(raised, 40.0f));
        // 앞 LOD의 결과에는 굽지 않는다.
        CHECK(lod == 0 ||
              LiftedRight(PositionsOf(raisedScene, raisedLoaded, raisedMesh->renderData.lods[0]),
                          0.0f));
    }
}

// 기준 pose와 같은 클립은 굽지 않은 것과 결과가 같다. 스켈레톤이 다른 클립은 굽지 않고 그 LOD에
// 경고한다. 클립을 열 수 없으면 쿠킹이 실패한다.
TEST(SkeletalMeshCookReduction_BakePoseFallbacks) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 22));
    BakeAssets assets(scene);
    const ObjectHandle skeleton = assets.AddSkeleton(SkeletonSeed);
    const ObjectHandle other = assets.AddSkeleton(OtherSkeletonSeed);
    REQUIRE(assets.UseSkeleton(skeleton) && !other.IsNull() &&
            assets.AddClip(ClipSeed, skeleton, 1, Vec3(animation_test::PoseFor(1).translation)) &&
            assets.AddClip(OtherClipSeed, other, 1, Vec3(0.0f, 0.0f, 90.0f)));
    REQUIRE(BakeLod(scene, 2, 1, 0));
    const auto setClip = [&](uint64 seed) noexcept {
        return scene.Edit([&](SkeletalMesh& value) noexcept {
            return value.sourceLods[2].bakePose.TryAssign(MeshId(seed), "").IsOk();
        });
    };
    SkeletalMeshCookProcessor processor;
    CookOut plain(scene.allocator);
    REQUIRE(scene.Cook(processor, plain));
    REQUIRE(setClip(ClipSeed));
    CookOut same(scene.allocator);
    REQUIRE(scene.Cook(processor, same));
    CHECK(same.warnings.IsEmpty() && SameBytes(same.sink.Bytes(), plain.sink.Bytes()));

    REQUIRE(setClip(OtherClipSeed));
    CookOut mismatched(scene.allocator);
    REQUIRE(scene.Cook(processor, mismatched));
    CHECK(mismatched.warnings.Size() == 1 &&
          CountWarnings(mismatched, AssetDiagnosticCode::SkeletonMismatch) == 1);
    CHECK(!mismatched.warnings.IsEmpty() && mismatched.warnings[0].setting == 2);
    CHECK(SameBytes(mismatched.sink.Bytes(), plain.sink.Bytes()));

    REQUIRE(setClip(AbsentSeed));
    CookOut absent(scene.allocator);
    auto failed = scene.Cook(processor, absent);
    CHECK(!failed && failed.Error() == ErrorCode::NotFound);
    CHECK(absent.failure.code == AssetDiagnosticCode::MissingDependency &&
          absent.failure.related == MeshId(AbsentSeed));
    CHECK(scene.EditorUntouched());
}

// 우선 섹션의 정점이 다른 섹션보다 많이 남는다.
TEST(SkeletalMeshCookReduction_PrioritizesSections) {
    uint32 kept[2] = {};
    for (const bool prioritized : {false, true}) {
        CookScene scene;
        REQUIRE(scene.ready && MakeReduced(scene, 23, 2));
        REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
            value.sourceLods[1].weightOfPrioritization = 1000.0f;
            // 없는 섹션 번호는 건너뛴다.
            return !prioritized ||
                   (value.sourceLods[1].sectionsToPrioritize.TryPushBack(-1).IsOk() &&
                    value.sourceLods[1].sectionsToPrioritize.TryPushBack(9).IsOk() &&
                    value.sourceLods[1].sectionsToPrioritize.TryPushBack(1).IsOk());
        }));
        SkeletalMeshCookProcessor processor;
        CookOut out(scene.allocator);
        Loaded loaded;
        const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
        CHECK(out.warnings.IsEmpty() && Triangles(mesh->renderData.lods[1]) <= SheetTriangles / 2);
        kept[prioritized ? 1 : 0] = mesh->renderData.lods[1].sections[1].triangleCount;
    }

    CHECK(kept[1] > kept[0] && kept[1] >= SheetTriangles / 2 * 80 / 100);
}

// 미적중 → 적중(빌드 없음, 같은 byte) → verify. 축소·본 설정과 기준 LOD의 섹션 정보는 키를 바꾸고,
// 쓰지 않는 축소 설정은 그대로다.
TEST(SkeletalMeshCookReduction_Nuggets) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 11));
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-reduction");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    CookOut miss(scene.allocator);
    REQUIRE(scene.Cook(processor, miss, nuggets.cache.Get()));
    CHECK(processor.Builds() == 3);
    CookOut hit(scene.allocator);
    REQUIRE(scene.Cook(processor, hit, nuggets.cache.Get()));
    CHECK(processor.Builds() == 3 && SameBytes(miss.sink.Bytes(), hit.sink.Bytes()));
    CookOut verify(scene.allocator);
    REQUIRE(scene.Cook(processor, verify, nuggets.cache.Get(), true));

    ContentHash key = processor.LastNuggetKey();
    auto changesKey = [&](auto&& edit) noexcept {
        CHECK(scene.Edit(edit));
        CookOut out(scene.allocator);
        CHECK(scene.Cook(processor, out, nuggets.cache.Get()));
        const bool changed = processor.LastNuggetKey() != key;
        key = processor.LastNuggetKey();
        return changed;
    };
    CHECK(!changesKey([](SkeletalMesh& value) noexcept {
        // 줄이지 않는 LOD 0의 설정과, 메시에 없는 본이다.
        value.sourceLods[0].weightOfPrioritization = 3.0f;
        value.sourceLods[1].reduction.volumeImportance = 0.5f;
        value.sourceLods[1].screenSize.defaultValue = 0.3f;
        return true;
    }));
    CHECK(changesKey([](SkeletalMesh& value) noexcept {
        value.sourceLods[1].reduction.percentTriangles = 0.4f;
        return true;
    }));
    CHECK(changesKey([](SkeletalMesh& value) noexcept {
        value.sourceLods[2].reduction.baseLod = 0;
        return true;
    }));
    CHECK(changesKey([](SkeletalMesh& value) noexcept {
        value.sourceLods[1].reduction.lockEdges = true;
        return true;
    }));
    CHECK(changesKey([](SkeletalMesh& value) noexcept {
        return value.sourceLods[1].bonesToPrioritize.TryPushBack(value.bones.bones[2].name).IsOk();
    }));
    CHECK(changesKey([](SkeletalMesh& value) noexcept {
        value.sourceLods[1].weightOfPrioritization = 2.5f;
        return true;
    }));
    CHECK(changesKey([](SkeletalMesh& value) noexcept {
        return value.sourceLods[2].bonesToRemove.TryPushBack(value.bones.bones[3].name).IsOk();
    }));
    CHECK(changesKey([](SkeletalMesh& value) noexcept {
        MeshSectionInfoEntry entry = EntryFor(0, 1, 1);
        entry.info.generateUpToLodIndex = 0;
        return value.sectionInfo.TryPushBack(entry).IsOk();
    }));
}

// 결과를 바꾸는 축소 설정은 하나하나 키를 바꾼다. 줄이는 중간 LOD의 섹션 정보도 그렇다.
TEST(SkeletalMeshCookReduction_NuggetKeyHoldsEverySetting) {
    using Settings = SkeletalMeshReductionSettings;
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 13));
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-reduction-settings");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get()));
    ContentHash key = processor.LastNuggetKey();
    void (*const edits[])(Settings&) = {
        [](Settings& value) { value.percentVertices = 0.3f; },
        [](Settings& value) { value.maxTriangles = 300; },
        [](Settings& value) { value.maxVertices = 300; },
        [](Settings& value) { value.maxTrianglesFromPercent = 300; },
        [](Settings& value) { value.maxVerticesFromPercent = 300; },
        [](Settings& value) { value.remapMorphTargets = !value.remapMorphTargets; },
        [](Settings& value) { value.maxBonesPerVertex = 2; },
        [](Settings& value) { value.enforceBoneBoundaries = true; },
        [](Settings& value) { value.mergeCoincidentVertexBones = false; },
        [](Settings& value) { value.lockColorBoundaries = true; },
        [](Settings& value) {
            value.terminationCriterion = SkeletalMeshReductionTermination::Vertices;
        }};
    for (void (*const edit)(Settings&) : edits) {
        REQUIRE(scene.Edit([&](SkeletalMesh& value) noexcept {
            edit(value.sourceLods[2].reduction);
            return true;
        }));
        CookOut out(scene.allocator);
        REQUIRE(scene.Cook(processor, out, nuggets.cache.Get()));
        CHECK(processor.LastNuggetKey() != key);
        key = processor.LastNuggetKey();
    }

    // LOD 1이 자기 값을 모두 적으면 LOD 2가 그것을 이어받는다.
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        MeshSectionInfo info = SkeletalMeshSectionInfoForEdit(value, 1, 1);
        info.generateUpToLodIndex = 1;
        return SetSkeletalMeshSectionInfo(value, 1, 1, info).IsOk();
    }));
    CookOut last(scene.allocator);
    REQUIRE(scene.Cook(processor, last, nuggets.cache.Get()));
    CHECK(processor.LastNuggetKey() != key);
}

// 우선 섹션과 굽는 pose의 값이 키를 바꾼다. 기준 LOD에 없는 섹션과, 값이 같은 다른 클립은 키가
// 그대로다.
TEST(SkeletalMeshCookReduction_NuggetKeyHoldsPriorityAndPose) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 24));
    BakeAssets assets(scene);
    constexpr uint64 TwinSeed = 0xba13;
    const ObjectHandle skeleton = assets.AddSkeleton(SkeletonSeed);
    const Vec3 moved(1.0f, 2.0f, 30.0f);
    REQUIRE(assets.UseSkeleton(skeleton) && assets.AddClip(ClipSeed, skeleton, 1, moved) &&
            assets.AddClip(TwinSeed, skeleton, 1, moved) &&
            assets.AddClip(OtherClipSeed, skeleton, 1, Vec3(1.0f, 2.0f, 31.0f)) &&
            BakeLod(scene, 2, 1, 0));
    NuggetScene nuggets(scene.allocator, "skeletal-mesh-cook-reduction-pose");
    REQUIRE(nuggets.ready);
    SkeletalMeshCookProcessor processor;
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get()));
    ContentHash key = processor.LastNuggetKey();
    const auto changesKey = [&](auto&& edit) noexcept {
        CHECK(scene.Edit(edit));
        CookOut out(scene.allocator);
        CHECK(scene.Cook(processor, out, nuggets.cache.Get()));
        const bool changed = processor.LastNuggetKey() != key;
        key = processor.LastNuggetKey();
        return changed;
    };
    const auto prioritize = [&](int32 section) noexcept {
        return changesKey([&](SkeletalMesh& value) noexcept {
            return value.sourceLods[1].sectionsToPrioritize.TryPushBack(section).IsOk();
        });
    };
    const auto bake = [&](uint64 seed) noexcept {
        return changesKey([&](SkeletalMesh& value) noexcept {
            return value.sourceLods[2].bakePose.TryAssign(MeshId(seed), "").IsOk();
        });
    };
    CHECK(!prioritize(7) && prioritize(1));
    CHECK(bake(ClipSeed) && !bake(TwinSeed) && bake(OtherClipSeed));
}

// 섹션이 모두 빠진 LOD도 쿠킹·로드된다. 삼각형이 없다.
TEST(SkeletalMeshCookReduction_DropsEverySection) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 14, 2));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        for (int32 section = 0; section < static_cast<int32>(SheetSections); ++section) {
            MeshSectionInfoEntry entry = EntryFor(0, section, section);
            entry.info.disabled = true;
            if (!value.sectionInfo.TryPushBack(entry)) {
                return false;
            }
        }

        return true;
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 2);
    CHECK(Triangles(mesh->renderData.lods[0]) == SheetTriangles);
    CHECK(Triangles(mesh->renderData.lods[1]) == 0 &&
          mesh->renderData.lods[1].sections.Size() == SheetSections);
}

// 서버 프로파일도 줄인다: stream은 없고 정점·섹션 수는 줄인 값이다.
TEST(SkeletalMeshCookReduction_ServerProfile) {
    CookScene scene("");
    REQUIRE(scene.ready && MakeReduced(scene, 12));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
    const SkinnedRenderLod& half = mesh->renderData.lods[1];
    CHECK(half.data.IsEmpty() && Triangles(half) <= SheetTriangles / 2 &&
          half.vertexCount < mesh->renderData.lods[0].vertexCount &&
          half.boneMap.Size() == SheetBones);
}

} // namespace skeletal_mesh_cook_reduction_tests_file
