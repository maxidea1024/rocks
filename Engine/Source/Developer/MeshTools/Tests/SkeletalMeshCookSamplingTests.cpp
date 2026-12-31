// 스킨 메시 쿠킹의 표본 표·영역 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.7-Pu8g4Foundation.ko.md): 쿠킹 패키지에 LOD 전체 표·영역이 실리고, 머티리얼 필터가 슬롯
// 이름으로 섹션을 거르고, 영역 경고가 InvalidSetting(setting = 영역 번호)이고, 장치 없는 프로파일은
// 표·영역을 만들지 않고, 에디터 객체는 그대로다. 빌더 자체는 SkeletalMeshSamplingBuildTests.cpp다.
#include "SkeletalMeshCookScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Mesh/Common/MeshAliasTableData.h>

namespace skeletal_mesh_cook_sampling_tests_file {

using namespace rocks;
using namespace rocks::test::skeletal_mesh_cook_test;

namespace {

// 사각형 원본의 삼각형 수다.
constexpr uint32 QuadTriangles = 2;

// 슬롯 둘(Body·Cape — 사각형 섹션은 슬롯 0), 영역 다섯: 기본(넓이 표), Body 필터, Cape 필터,
// 없는 원본 LOD 4(경고), 없는 뼈 필터(경고). 원본 LOD 0의 전체 표 flag를 켠다.
bool PrepareRegions(CookScene& scene) noexcept {
    auto body = scene.names.TryIntern("Body");
    auto cape = scene.names.TryIntern("Cape");
    auto tail = scene.names.TryIntern("tail");
    if (!body || !cape || !tail) {
        return false;
    }

    return scene.Edit([&](SkeletalMesh& value) noexcept {
        value.materialSlots[0].slotName = body.Value();
        value.materialSlots[1].slotName = cape.Value();
        value.sourceLods[0].supportUniformlyDistributedSampling = true;
        Allocator& allocator = value.samplingRegions.GetAllocator();
        for (usize region = 0; region < 5; ++region) {
            if (!value.samplingRegions.TryEmplaceBack(allocator)) {
                return false;
            }
        }

        value.samplingRegions[0].supportUniformlyDistributedSampling = true;
        SkeletalMeshSamplingMaterialFilter material;
        material.materialName = body.Value();
        if (!value.samplingRegions[1].materialFilters.TryPushBack(material)) {
            return false;
        }

        material.materialName = cape.Value();
        if (!value.samplingRegions[2].materialFilters.TryPushBack(material)) {
            return false;
        }

        value.samplingRegions[3].lodIndex = 4;
        SkeletalMeshSamplingBoneFilter bone;
        bone.boneName = tail.Value();
        return value.samplingRegions[4].boneFilters.TryPushBack(bone).IsOk();
    });
}

bool HasRegionWarning(const CookOut& out, uint32 region) noexcept {
    for (const CookDiagnostic& warning : out.warnings) {
        if (warning.warning && warning.code == AssetDiagnosticCode::InvalidSetting &&
            warning.setting == region) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(SkeletalMeshCookSampling_CookedTablesAndRegions) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(41, 1, 2));
    REQUIRE(PrepareRegions(scene));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->renderData.lods.Size() == 1);
    const MeshAliasTableData& whole = mesh->renderData.lods[0].areaWeightedSampling;
    CHECK(whole.probabilities.Size() == QuadTriangles && whole.totalWeight > 0.0f);
    CHECK(IsValidMeshAliasTable(whole, QuadTriangles));
    const auto& regions = mesh->renderData.samplingRegions;
    REQUIRE(regions.Size() == 5);
    // 기본 영역: 마지막 LOD, 모든 삼각형·정점, 넓이 표(합은 LOD 전체 표와 같다).
    CHECK(regions[0].lod == 0 && regions[0].lodTriangleCount == QuadTriangles);
    CHECK(regions[0].triangles.Size() == QuadTriangles && regions[0].vertices.Size() == 4);
    CHECK(regions[0].areaWeighted.probabilities.Size() == QuadTriangles &&
          regions[0].areaWeighted.totalWeight == whole.totalWeight);
    // Body는 사각형 섹션의 슬롯이고 Cape는 쓰는 섹션이 없다.
    CHECK(regions[1].triangles.Size() == QuadTriangles && regions[1].vertices.Size() == 4);
    CHECK(regions[1].areaWeighted.probabilities.IsEmpty());
    CHECK(regions[2].lod == 0 && regions[2].triangles.IsEmpty() && regions[2].vertices.IsEmpty());
    CHECK(regions[3].lod == -1 && regions[3].triangles.IsEmpty());
    CHECK(regions[4].lod == 0 && regions[4].triangles.IsEmpty());
    CHECK(CountWarnings(out, AssetDiagnosticCode::InvalidSetting) == 2);
    CHECK(HasRegionWarning(out, 3) && HasRegionWarning(out, 4));
    CHECK(scene.EditorUntouched());
}

// 장치 없는 프로파일: LOD byte가 없어 표·영역이 없고 영역 경고도 없다(로드 검증 — 쿠킹 영역 0개는
// 메시 영역 수와 상관없이 맞다).
TEST(SkeletalMeshCookSampling_ServerProfile) {
    CookScene scene("");
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(42, 1, 2));
    REQUIRE(PrepareRegions(scene));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->renderData.lods.Size() == 1);
    CHECK(mesh->renderData.lods[0].areaWeightedSampling.probabilities.IsEmpty());
    CHECK(mesh->renderData.samplingRegions.IsEmpty());
    CHECK(CountWarnings(out, AssetDiagnosticCode::InvalidSetting) == 0);
    // 영역 정의(EditorOnly 필터 빼고)는 쿠킹 패키지에도 남는다.
    CHECK(mesh->samplingRegions.Size() == 5);
}

// 원본 LOD 번호를 쿠킹 LOD 번호로 옮긴다: 원본 LOD 0이 빠지면(원본 없음) 영역 LOD 0은 그 뒤 첫
// 쿠킹 LOD(원본 1 → 쿠킹 0)이고, LOD 전체 표 flag는 원본 1의 것이다.
TEST(SkeletalMeshCookSampling_SkippedSourceLod) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(43, 2, 1));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sourceLods[0].hasSource = false;
        value.sourceLods[0].supportUniformlyDistributedSampling = true;
        value.sourceLods[1].supportUniformlyDistributedSampling = false;
        if (!value.samplingRegions.TryEmplaceBack(value.samplingRegions.GetAllocator())) {
            return false;
        }

        value.samplingRegions[0].lodIndex = 0;
        return true;
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->renderData.lods.Size() == 1);
    CHECK(mesh->renderData.lods[0].areaWeightedSampling.probabilities.IsEmpty());
    REQUIRE(mesh->renderData.samplingRegions.Size() == 1);
    CHECK(mesh->renderData.samplingRegions[0].lod == 0 &&
          mesh->renderData.samplingRegions[0].triangles.Size() == QuadTriangles);
    CHECK(CountWarnings(out, AssetDiagnosticCode::InvalidSetting) == 0);
}

// 천 + 빠진 원본 LOD: 원본 LOD 셋(Cape lodMap 0, −1, 1)에서 LOD 0을 빼면 쿠킹 lodMap은 −1, 1이고
// 원본과 다르다. 표본 빌드의 창 열기 검증은 렌더 LOD 번호로 센 쿠킹 천 값을 봐야 한다(천 값을
// 맞바꾼 뒤 편집 원본을 넘기면 쿠킹 LOD 1의 천 섹션이 원본 lodMap[1] = −1과 어긋나 CorruptData).
TEST(SkeletalMeshCookSampling_ClothWithSkippedSourceLod) {
    CookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Make(44, 3));
    REQUIRE(AddCape(scene));
    REQUIRE(scene.Edit([](SkeletalMesh& value) noexcept {
        value.sourceLods[0].hasSource = false;
        value.sourceLods[2].supportUniformlyDistributedSampling = true;
        return value.samplingRegions.TryEmplaceBack(value.samplingRegions.GetAllocator()).IsOk();
    }));
    SkeletalMeshCookProcessor processor;
    CookOut out(scene.allocator);
    Loaded loaded;
    const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
    REQUIRE(mesh != nullptr);
    REQUIRE(mesh->renderData.lods.Size() == 2 && mesh->clothing.Size() == 1);
    CHECK(mesh->clothing[0].lodMap.Size() == 2 && mesh->clothing[0].lodMap[1] == 1);
    REQUIRE(mesh->renderData.lods[1].clothSections.Size() == 1);
    CHECK(mesh->renderData.lods[1].areaWeightedSampling.probabilities.Size() == QuadTriangles);
    REQUIRE(mesh->renderData.samplingRegions.Size() == 1);
    // 기본 영역은 마지막 LOD(천 섹션이 있는 쿠킹 LOD 1)다.
    CHECK(mesh->renderData.samplingRegions[0].lod == 1 &&
          mesh->renderData.samplingRegions[0].triangles.Size() == QuadTriangles);
    CHECK(CapeUntouched(scene));
}

} // namespace skeletal_mesh_cook_sampling_tests_file
