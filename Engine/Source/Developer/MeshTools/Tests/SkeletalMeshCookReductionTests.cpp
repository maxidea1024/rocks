// 줄여 만드는 스킨 LOD의 쿠킹 시험이다(Docs/Design/MeshAnimationAssets 6.8절): 기준 LOD를 차례로
// 줄이기, 제 원본 줄이기, 못 쓰는 기준, 빼는 섹션, 섹션 정보 이어받기, 머티리얼 맵, morph, 천
// 바인딩, 본 빼기, 너겟 적중과 키, 서버 프로파일.
#include "MeshCookNuggetScene.h"
#include "SkeletalMeshCookScene.h"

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
using rocks::test::skeletal_mesh_cook_test::TestBones;

constexpr uint32 SheetCells = 16;
constexpr uint32 SheetSections = 2;
constexpr uint32 SheetBones = 4;
constexpr uint32 SheetTriangles = SheetCells * SheetCells * 2;
constexpr float SheetSize = 100.0f;
constexpr float SmileHeight = 5.0f;

// 100 × 100cm 물결 판이다. 아래 절반이 섹션 0, 위 절반이 섹션 1이고, 왼쪽에서 오른쪽으로 본 넷에
// 차례로 붙는다(열마다 본 하나). morph Smile은 모든 정점을 든다.
bool BuildSheet(MeshSource& mesh, uint32 cells) noexcept {
    const uint32 side = cells + 1;
    const float step = SheetSize / static_cast<float>(cells);
    Array<Vec3> positions(mesh.GetAllocator());
    Array<uint32> corners(mesh.GetAllocator());
    Array<PolygonSpec> polygons(mesh.GetAllocator());
    if (!corners.TryResize(usize{cells} * cells * 4)) {
        return false;
    }

    for (uint32 y = 0; y < side; ++y) {
        for (uint32 x = 0; x < side; ++x) {
            const float height = 0.3f * static_cast<float>((x * 7 + y * 13) % 5);
            if (!positions.TryPushBack(
                    Vec3(step * static_cast<float>(x), step * static_cast<float>(y), height))) {
                return false;
            }
        }
    }

    for (uint32 y = 0; y < cells; ++y) {
        for (uint32 x = 0; x < cells; ++x) {
            uint32* quad = corners.Data() + usize{y * cells + x} * 4;
            quad[0] = y * side + x;
            quad[1] = y * side + x + 1;
            quad[2] = (y + 1) * side + x + 1;
            quad[3] = (y + 1) * side + x;
            const uint32 section = y * SheetSections / cells;
            if (!polygons.TryPushBack(PolygonSpec{Span<const uint32>(quad, 4), section})) {
                return false;
            }
        }
    }

    if (!BuildPolygonMesh(mesh, positions.View(), polygons.View(), SheetSections, true)) {
        return false;
    }

    const uint32 weights = AddWeights(mesh, MeshAttributeName::SkinWeights);
    const uint32 smile = AddSparse(mesh, MeshElement::Vertex, "Morph-Smile");
    if (weights == MeshNoAttribute || smile == MeshNoAttribute) {
        return false;
    }

    for (uint32 vertex = 0; vertex < positions.Size(); ++vertex) {
        const uint32 bone = math::Min((vertex % side) * SheetBones / cells, SheetBones - 1);
        const BoneInfluence influence{static_cast<uint16>(bone), BoneWeightTotal};
        if (!SetWeights(mesh, weights, vertex, Span<const BoneInfluence>(&influence, 1)) ||
            !mesh.SetSparseValue(smile, vertex, Vec3(0.0f, 0.0f, SmileHeight))) {
            return false;
        }
    }

    return true;
}

bool StoreSheet(CookScene& scene, SkeletalMeshSourceLod& lod, uint32 cells) noexcept {
    MeshSource sheet(scene.allocator);
    lod.hasSource = true;
    return BuildSheet(sheet, cells) && sheet.Store(scene.sourceBulk, scene.names, lod.source);
}

// LOD 0만 판 원본을 갖고, 뒤 LOD는 바로 앞 LOD의 절반이다. 머티리얼 슬롯은 셋이다.
bool MakeReduced(CookScene& scene, uint64 id, uint32 lods = 3) noexcept {
    return scene.Make(id, lods, 3) && scene.Edit([&](SkeletalMesh& value) noexcept {
        for (uint32 bone = TestBones; bone < SheetBones; ++bone) {
            if (!AddBone(scene.names, value.bones, static_cast<int32>(bone) - 1,
                         animation_test::PoseFor(bone))) {
                return false;
            }
        }

        for (uint32 lod = 1; lod < lods; ++lod) {
            value.sourceLods[lod].hasSource = false;
            value.sourceLods[lod].source = MeshSourceData(scene.allocator);
            value.sourceLods[lod].reduction.percentTriangles = 0.5f;
            value.sourceLods[lod].reduction.baseLod = static_cast<int32>(lod) - 1;
        }

        return StoreSheet(scene, value.sourceLods[0], SheetCells);
    });
}

uint32 Triangles(const SkinnedRenderLod& lod) noexcept {
    uint32 count = 0;
    for (const MeshRenderSection& section : lod.sections) {
        count += section.triangleCount;
    }

    return count;
}

bool Contains(const Array<uint16>& bones, uint16 bone) noexcept {
    for (const uint16 each : bones) {
        if (each == bone) {
            return true;
        }
    }

    return false;
}

MeshSectionInfoEntry EntryFor(int32 lod, int32 section, int32 material) noexcept {
    MeshSectionInfoEntry entry;
    entry.lod = lod;
    entry.section = section;
    entry.info.materialIndex = material;
    return entry;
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
    const SkinnedRenderLod& last = mesh->renderData.lods[2];
    CHECK(last.boneMap.Size() == 1 && last.boneMap[0] == 0);
    CHECK(last.requiredBones.Size() == 2 && Contains(last.requiredBones, 1));
    CHECK(mesh->bones.bones.Size() == SheetBones);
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
