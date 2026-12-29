// 스킨 메시 표본 표·영역 만들기 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.7-Pu8g4Foundation.ko.md): LOD 전체 표(원본 LOD flag), 영역의 LOD 고르기(−1 = 마지막, 원본
// 번호 옮기기, 범위 밖 경고), 뼈 필터(자식 포함·제외·없는 뼈 경고), 무게 0 칸 무시(PUD368 (a)),
// 면적 표, 크기 불일치, 할당 실패 뒤 비움.
#include <Animation/BoneHierarchy.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <Mesh/Tests/SkinnedLodTestSupport.h>
#include <MeshTools/SkeletalMeshSamplingBuild.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace skeletal_mesh_sampling_build_tests_file {

using namespace skinned_lod_test_support;
using rocks::test::NFailAllocator;

namespace {

// 뼈: root(0) → arm(1) → hand(2), root → leg(3).
enum SamplingBone : uint16 {
    Root = 0,
    Arm = 1,
    Hand = 2,
    Leg = 3
};
constexpr usize SamplingBones = 4;
constexpr uint32 SamplingTriangles = 4;
constexpr uint32 SamplingVertices = SamplingTriangles * 3;
// 삼각형마다 뼈다(정점 셋이 모두 그 뼈 하나에 붙는다).
constexpr uint16 TriangleBone[SamplingTriangles] = {Arm, Root, Hand, Leg};
// 원본 LOD 셋 중 1을 건너뛰었다(렌더 LOD 0 ← 원본 0, 1 ← 원본 2).
constexpr uint32 SourceOfRender[] = {0, 2};
constexpr usize RenderLods = 2;
constexpr usize SourceLods = 3;

// 삼각형 k의 넓이는 (k + 1)² / 2다.
float TriangleArea(uint32 triangle) noexcept {
    const auto leg = static_cast<float>(triangle + 1);
    return leg * leg * 0.5f;
}

// 스킨 메시 하나와 렌더 LOD 둘(같은 기하)이다. 섹션 둘: 삼각형 0·1(머티리얼 0), 2·3(머티리얼 1).
struct SamplingScene {
    explicit SamplingScene(Allocator& allocator) noexcept
        : names(allocator), mesh(allocator), data(allocator),
          bytes{Array<uint8>(allocator), Array<uint8>(allocator)}, warned(allocator) {
        ready = names.Initialize().IsOk() && MakeBones() && MakeLods(allocator);
        for (usize source = 0; ready && source < SourceLods; ++source) {
            ready = static_cast<bool>(mesh.sourceLods.TryEmplaceBack(allocator));
        }
    }

    ~SamplingScene() noexcept {
        CHECK(names.Shutdown());
    }

    bool MakeBones() noexcept {
        const char* const boneNames[SamplingBones] = {"root", "arm", "hand", "leg"};
        const int32 parents[SamplingBones] = {NoParentBone, Root, Arm, Root};
        for (usize bone = 0; bone < SamplingBones; ++bone) {
            BoneInfo info(mesh.bones.bones.GetAllocator());
            auto name = names.TryIntern(boneNames[bone]);
            if (!name) {
                return false;
            }

            info.name = name.Value();
            info.parentIndex = parents[bone];
            if (!mesh.bones.bones.TryPushBack(Move(info)) ||
                !mesh.bones.referencePose.TryPushBack(Transform::Identity())) {
                return false;
            }
        }

        return true;
    }

    bool MakeLods(Allocator& allocator) noexcept {
        SkinnedLodVertex vertices[SamplingVertices];
        uint32 indices[SamplingVertices];
        for (uint32 triangle = 0; triangle < SamplingTriangles; ++triangle) {
            const auto leg = static_cast<float>(triangle + 1);
            const auto height = 10.0f * static_cast<float>(triangle);
            const Vec3 corners[3] = {Vec3(0.0f, 0.0f, height), Vec3(leg, 0.0f, height),
                                     Vec3(0.0f, leg, height)};
            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 vertex = triangle * 3 + corner;
                vertices[vertex].base.position = corners[corner];
                vertices[vertex].bones[0] = TriangleBone[triangle];
                vertices[vertex].weights[0] = 255;
                indices[vertex] = vertex;
            }
        }

        // 마지막 정점의 칸 1은 hand지만 무게가 0이다(영역 판정에서 빠진다).
        vertices[SamplingVertices - 1].bones[1] = Hand;
        SkinnedLodLayout layout;
        layout.boneMapSize = SamplingBones;
        for (usize render = 0; render < RenderLods; ++render) {
            auto lod = data.lods.TryEmplaceBack(allocator);
            if (!lod || !WriteSkinnedLod(*lod.Value(), bytes[render],
                                         Span<const SkinnedLodVertex>(vertices),
                                         Span<const uint32>(indices), layout)) {
                return false;
            }

            SkinnedRenderLod& written = *lod.Value();
            written.sections.Clear();
            for (uint32 section = 0; section < 2; ++section) {
                MeshRenderSection value;
                value.materialIndex = section;
                value.firstIndex = section * 6;
                value.triangleCount = 2;
                value.minVertex = section * 6;
                value.maxVertex = section * 6 + 5;
                if (!written.sections.TryPushBack(value)) {
                    return false;
                }
            }
        }

        data.box = Box<double>(Vec3d(-10.0, -10.0, -10.0), Vec3d(10.0, 10.0, 40.0));
        data.sphereRadius = 50.0;
        return true;
    }

    // 영역 하나를 더한다(LOD 번호, flag).
    SkeletalMeshSamplingRegion* AddRegion(int32 lodIndex, bool uniform = false) noexcept {
        auto added = mesh.samplingRegions.TryEmplaceBack(mesh.samplingRegions.GetAllocator());
        if (!added) {
            return nullptr;
        }

        added.Value()->lodIndex = lodIndex;
        added.Value()->supportUniformlyDistributedSampling = uniform;
        return added.Value();
    }

    bool AddFilter(SkeletalMeshSamplingRegion& region, const char* bone, bool include,
                   bool children) noexcept {
        auto name = names.TryIntern(bone);
        if (!name) {
            return false;
        }

        SkeletalMeshSamplingBoneFilter filter;
        filter.boneName = name.Value();
        filter.includeOrExclude = include;
        filter.applyToChildren = children;
        return region.boneFilters.TryPushBack(filter).IsOk();
    }

    Result<void> Build(Allocator& scratch) noexcept {
        const Span<const uint8> views[RenderLods] = {bytes[0].View(), bytes[1].View()};
        warned.Clear();
        return BuildSkeletalMeshSampling(mesh, Span<const uint32>(SourceOfRender),
                                         Span<const Span<const uint8>>(views), {}, scratch, data,
                                         warned);
    }

    bool Validates() const noexcept {
        return ValidateSkeletalMeshRenderData(data, SamplingBones,
                                              Span<const ClothingData* const>{})
            .IsOk();
    }

    NamePool names;
    SkeletalMesh mesh;
    SkeletalMeshRenderData data;
    Array<uint8> bytes[RenderLods];
    Array<uint32> warned;
    bool ready = false;
};

// alias 표가 원소 i를 고를 확률이다((확률_i + Σ alias_j = i (1 − 확률_j)) / n).
float ImpliedProbability(const MeshAliasTableData& table, usize index) noexcept {
    const usize count = table.probabilities.Size();
    float mass = table.probabilities[index];
    for (usize other = 0; other < count; ++other) {
        if (static_cast<usize>(table.aliases[other]) == index) {
            mass += 1.0f - table.probabilities[other];
        }
    }

    return mass / static_cast<float>(count);
}

// 표가 triangles의 넓이에 비례해 고르는지다.
bool TableMatchesAreas(const MeshAliasTableData& table, Span<const int32> triangles) noexcept {
    if (table.probabilities.Size() != triangles.Size() ||
        !IsValidMeshAliasTable(table, triangles.Size())) {
        return false;
    }

    float total = 0.0f;
    for (const int32 triangle : triangles) {
        total += TriangleArea(static_cast<uint32>(triangle));
    }

    if (math::Abs(table.totalWeight - total) > 1e-4f) {
        return false;
    }

    for (usize at = 0; at < triangles.Size(); ++at) {
        const float expected = TriangleArea(static_cast<uint32>(triangles[at])) / total;
        if (math::Abs(ImpliedProbability(table, at) - expected) > 1e-5f) {
            return false;
        }
    }

    return true;
}

bool Same(const Array<int32>& values, Span<const int32> expected) noexcept {
    if (values.Size() != expected.Size()) {
        return false;
    }

    for (usize at = 0; at < values.Size(); ++at) {
        if (values[at] != expected[at]) {
            return false;
        }
    }

    return true;
}

bool IsEmptyRegion(const SkeletalMeshRegionSampling& region) noexcept {
    return region.lodTriangleCount == 0 && region.triangles.IsEmpty() &&
           region.vertices.IsEmpty() && region.areaWeighted.probabilities.IsEmpty() &&
           region.areaWeighted.totalWeight == 0.0f;
}

bool IsSamplingCleared(const SkeletalMeshRenderData& data) noexcept {
    for (const SkinnedRenderLod& lod : data.lods) {
        if (!lod.areaWeightedSampling.probabilities.IsEmpty() ||
            !lod.areaWeightedSampling.aliases.IsEmpty() ||
            lod.areaWeightedSampling.totalWeight != 0.0f) {
            return false;
        }
    }

    return data.samplingRegions.IsEmpty();
}

// 영역 여덟을 더한다(아래 Regions 시험의 기대값 차례).
bool AddEveryRegion(SamplingScene& scene) noexcept {
    SkeletalMeshSamplingRegion* all = scene.AddRegion(-1);
    SkeletalMeshSamplingRegion* armTree = scene.AddRegion(0);
    SkeletalMeshSamplingRegion* armOnly = scene.AddRegion(0);
    SkeletalMeshSamplingRegion* notArm = scene.AddRegion(0, true);
    SkeletalMeshSamplingRegion* skipped = scene.AddRegion(1);
    SkeletalMeshSamplingRegion* last = scene.AddRegion(2);
    SkeletalMeshSamplingRegion* outside = scene.AddRegion(3);
    SkeletalMeshSamplingRegion* missing = scene.AddRegion(-1, true);
    return all && armTree && armOnly && notArm && skipped && last && outside && missing &&
           scene.AddFilter(*armTree, "arm", true, true) &&
           scene.AddFilter(*armOnly, "arm", true, false) &&
           scene.AddFilter(*notArm, "root", true, true) &&
           scene.AddFilter(*notArm, "arm", false, true) &&
           scene.AddFilter(*missing, "tail", true, true);
}

} // namespace

// LOD 전체 표는 원본 flag가 참인 렌더 LOD에만 생긴다(원본 0 → 렌더 0). 넓이 비례다.
TEST(SkeletalMeshSamplingBuild_WholeLodTable) {
    SystemAllocator allocator;
    SamplingScene scene(allocator);
    REQUIRE(scene.ready);
    REQUIRE(scene.Build(allocator));
    CHECK(scene.data.lods[0].areaWeightedSampling.probabilities.IsEmpty());
    CHECK(scene.data.samplingRegions.IsEmpty() && scene.warned.IsEmpty());
    scene.mesh.sourceLods[0].supportUniformlyDistributedSampling = true;
    REQUIRE(scene.Build(allocator));
    const int32 every[] = {0, 1, 2, 3};
    CHECK(TableMatchesAreas(scene.data.lods[0].areaWeightedSampling, Span<const int32>(every)));
    CHECK(scene.data.lods[1].areaWeightedSampling.probabilities.IsEmpty());
    // 건너뛴 원본 1의 flag는 어느 렌더 LOD에도 닿지 않는다.
    scene.mesh.sourceLods[0].supportUniformlyDistributedSampling = false;
    scene.mesh.sourceLods[1].supportUniformlyDistributedSampling = true;
    REQUIRE(scene.Build(allocator));
    CHECK(scene.data.lods[0].areaWeightedSampling.probabilities.IsEmpty());
    CHECK(scene.data.lods[1].areaWeightedSampling.probabilities.IsEmpty());
    scene.mesh.sourceLods[2].supportUniformlyDistributedSampling = true;
    REQUIRE(scene.Build(allocator));
    CHECK(TableMatchesAreas(scene.data.lods[1].areaWeightedSampling, Span<const int32>(every)));
    CHECK(scene.Validates());
}

// 영역: 기본(LOD −1 = 마지막 렌더 LOD, 필터 없음 = 모두), arm과 자식, arm만, root 자식에서 arm
// 자식 빼기(+ 넓이 표), 건너뛴 원본 1 → 그 뒤 렌더 LOD, 원본 2, 범위 밖 원본 3(경고, 빈 영역),
// 없는 뼈 필터(경고, 아무것도 포함 안 함). 마지막 정점의 무게 0 hand 칸은 보지 않는다.
TEST(SkeletalMeshSamplingBuild_Regions) {
    SystemAllocator allocator;
    SamplingScene scene(allocator);
    REQUIRE(scene.ready);
    REQUIRE(AddEveryRegion(scene));
    REQUIRE(scene.Build(allocator));
    REQUIRE(scene.data.samplingRegions.Size() == 8);
    const auto& regions = scene.data.samplingRegions;
    const int32 every[] = {0, 1, 2, 3};
    const int32 allVertices[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    CHECK(regions[0].lod == 1 && regions[0].lodTriangleCount == SamplingTriangles);
    CHECK(Same(regions[0].triangles, Span<const int32>(every)));
    CHECK(Same(regions[0].vertices, Span<const int32>(allVertices)));
    CHECK(regions[0].areaWeighted.probabilities.IsEmpty());

    const int32 armTreeTriangles[] = {0, 2};
    const int32 armTreeVertices[] = {0, 1, 2, 6, 7, 8};
    CHECK(regions[1].lod == 0 && regions[1].lodTriangleCount == SamplingTriangles);
    CHECK(Same(regions[1].triangles, Span<const int32>(armTreeTriangles)));
    CHECK(Same(regions[1].vertices, Span<const int32>(armTreeVertices)));

    const int32 armTriangles[] = {0};
    const int32 armVertices[] = {0, 1, 2};
    CHECK(Same(regions[2].triangles, Span<const int32>(armTriangles)));
    CHECK(Same(regions[2].vertices, Span<const int32>(armVertices)));

    const int32 notArmTriangles[] = {1, 3};
    const int32 notArmVertices[] = {3, 4, 5, 9, 10, 11};
    CHECK(Same(regions[3].triangles, Span<const int32>(notArmTriangles)));
    CHECK(Same(regions[3].vertices, Span<const int32>(notArmVertices)));
    CHECK(TableMatchesAreas(regions[3].areaWeighted, Span<const int32>(notArmTriangles)));

    CHECK(regions[4].lod == 1 && Same(regions[4].triangles, Span<const int32>(every)));
    CHECK(regions[5].lod == 1 && Same(regions[5].triangles, Span<const int32>(every)));
    CHECK(regions[6].lod == -1 && IsEmptyRegion(regions[6]));
    // 없는 뼈만 거르는 영역은 LOD는 고르되 아무 삼각형도 없다(UE와 같다 — 표도 없음).
    CHECK(regions[7].lod == 1 && regions[7].lodTriangleCount == SamplingTriangles);
    CHECK(regions[7].triangles.IsEmpty() && regions[7].vertices.IsEmpty());
    CHECK(regions[7].areaWeighted.probabilities.IsEmpty());
    REQUIRE(scene.warned.Size() == 2);
    CHECK(scene.warned[0] == 6 && scene.warned[1] == 7);
    CHECK(scene.Validates());

    // 다시 만들면 앞 결과를 비우고 새로 쓴다.
    scene.mesh.samplingRegions.Clear();
    REQUIRE(scene.Build(allocator));
    CHECK(scene.data.samplingRegions.IsEmpty() && scene.warned.IsEmpty());
}

// 두 필터가 같은 뼈를 고르면 한 번만 센다. 제외가 포함을 이긴다(순서와 무관).
TEST(SkeletalMeshSamplingBuild_FilterOverlap) {
    SystemAllocator allocator;
    SamplingScene scene(allocator);
    REQUIRE(scene.ready);
    SkeletalMeshSamplingRegion* region = scene.AddRegion(0);
    REQUIRE(region != nullptr);
    REQUIRE(scene.AddFilter(*region, "hand", false, false));
    REQUIRE(scene.AddFilter(*region, "arm", true, true));
    REQUIRE(scene.AddFilter(*region, "hand", true, false));
    REQUIRE(scene.Build(allocator));
    const int32 triangles[] = {0};
    CHECK(Same(scene.data.samplingRegions[0].triangles, Span<const int32>(triangles)));
    CHECK(scene.warned.IsEmpty());
}

// 정점 없이 쿠킹한 렌더 LOD를 가리키는 영역은 빈 영역(LOD −1)이고, 그 LOD의 전체 표는 없다.
TEST(SkeletalMeshSamplingBuild_DatalessLod) {
    SystemAllocator allocator;
    SamplingScene scene(allocator);
    REQUIRE(scene.ready);
    REQUIRE(scene.data.lods.TryEmplaceBack(allocator));
    REQUIRE(scene.mesh.sourceLods.TryEmplaceBack(allocator));
    scene.mesh.sourceLods[3].supportUniformlyDistributedSampling = true;
    REQUIRE(scene.AddRegion(-1) != nullptr);
    const uint32 sources[] = {0, 2, 3};
    const Span<const uint8> views[] = {scene.bytes[0].View(), scene.bytes[1].View(), {}};
    REQUIRE(BuildSkeletalMeshSampling(scene.mesh, Span<const uint32>(sources),
                                      Span<const Span<const uint8>>(views), {}, allocator,
                                      scene.data, scene.warned));
    CHECK(scene.data.lods[2].areaWeightedSampling.probabilities.IsEmpty());
    REQUIRE(scene.data.samplingRegions.Size() == 1);
    CHECK(scene.data.samplingRegions[0].lod == -1 && IsEmptyRegion(scene.data.samplingRegions[0]));
    CHECK(scene.warned.IsEmpty() && scene.Validates());
}

// 경고는 LOD 창과 상관없다(영역마다 한 번): byte 없는 LOD를 고른 영역의 없는 뼈 필터, 범위 밖 LOD
// 번호와 없는 뼈 필터가 함께 있는 영역, 렌더 LOD가 하나도 없는 메시의 범위 밖 LOD 번호.
TEST(SkeletalMeshSamplingBuild_WarningsWithoutLodWindow) {
    SystemAllocator allocator;
    SamplingScene scene(allocator);
    REQUIRE(scene.ready);
    REQUIRE(scene.data.lods.TryEmplaceBack(allocator));
    REQUIRE(scene.mesh.sourceLods.TryEmplaceBack(allocator));
    SkeletalMeshSamplingRegion* dataless = scene.AddRegion(-1);
    REQUIRE(dataless != nullptr && scene.AddFilter(*dataless, "tail", true, false));
    SkeletalMeshSamplingRegion* both = scene.AddRegion(9);
    REQUIRE(both != nullptr && scene.AddFilter(*both, "tail", true, false));
    REQUIRE(scene.AddRegion(9) != nullptr);
    const uint32 sources[] = {0, 2, 3};
    const Span<const uint8> views[] = {scene.bytes[0].View(), scene.bytes[1].View(), {}};
    REQUIRE(BuildSkeletalMeshSampling(scene.mesh, Span<const uint32>(sources),
                                      Span<const Span<const uint8>>(views), {}, allocator,
                                      scene.data, scene.warned));
    const auto& regions = scene.data.samplingRegions;
    REQUIRE(regions.Size() == 3);
    CHECK(regions[0].lod == -1 && IsEmptyRegion(regions[0]));
    CHECK(regions[1].lod == -1 && regions[2].lod == -1);
    REQUIRE(scene.warned.Size() == 3);
    CHECK(scene.warned[0] == 0 && scene.warned[1] == 1 && scene.warned[2] == 2);
    CHECK(scene.Validates());

    scene.data.lods.Clear();
    scene.warned.Clear();
    REQUIRE(BuildSkeletalMeshSampling(scene.mesh, {}, {}, {}, allocator, scene.data, scene.warned));
    REQUIRE(scene.data.samplingRegions.Size() == 3);
    REQUIRE(scene.warned.Size() == 3);
    CHECK(scene.warned[2] == 2 && scene.data.samplingRegions[2].lod == -1);
}

// 원본 번호·byte 목록 수가 렌더 LOD 수와 다르면 InvalidArgument이고 앞 결과도 비운다. 깨진 byte는
// 그 오류(CorruptData)다.
TEST(SkeletalMeshSamplingBuild_RejectsMismatch) {
    SystemAllocator allocator;
    SamplingScene scene(allocator);
    REQUIRE(scene.ready);
    REQUIRE(AddEveryRegion(scene));
    REQUIRE(scene.Build(allocator));
    REQUIRE(!scene.data.samplingRegions.IsEmpty());
    const uint32 oneSource[] = {0};
    const Span<const uint8> views[] = {scene.bytes[0].View(), scene.bytes[1].View()};
    auto built = BuildSkeletalMeshSampling(scene.mesh, Span<const uint32>(oneSource),
                                           Span<const Span<const uint8>>(views), {}, allocator,
                                           scene.data, scene.warned);
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(IsSamplingCleared(scene.data));
    built = BuildSkeletalMeshSampling(scene.mesh, Span<const uint32>(SourceOfRender),
                                      Span<const Span<const uint8>>(views).Left(1), {}, allocator,
                                      scene.data, scene.warned);
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    const Span<const uint8> shortViews[] = {scene.bytes[0].View().Left(16), scene.bytes[1].View()};
    built = BuildSkeletalMeshSampling(scene.mesh, Span<const uint32>(SourceOfRender),
                                      Span<const Span<const uint8>>(shortViews), {}, allocator,
                                      scene.data, scene.warned);
    CHECK(!built && built.Error() == ErrorCode::CorruptData);
    CHECK(IsSamplingCleared(scene.data));
}

// 모든 할당 자리의 실패가 OutOfMemory이고 표·영역을 비운다.
TEST(SkeletalMeshSamplingBuild_AllocationFailure) {
    SystemAllocator backing;
    NFailAllocator allocator(backing);
    auto prepare = [&](SamplingScene& scene) noexcept {
        scene.mesh.sourceLods[0].supportUniformlyDistributedSampling = true;
        return scene.ready && AddEveryRegion(scene);
    };
    uint64 attempts = 0;
    {
        allocator.DisableFailure();
        SamplingScene scene(allocator);
        REQUIRE(prepare(scene));
        allocator.DisableFailure();
        REQUIRE(scene.Build(allocator));
        attempts = allocator.Attempts();
    }

    CHECK(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        allocator.DisableFailure();
        SamplingScene scene(allocator);
        REQUIRE(prepare(scene));
        allocator.FailOnAttempt(attempt);
        auto built = scene.Build(allocator);
        CHECK(!built && built.Error() == ErrorCode::OutOfMemory);
        CHECK(IsSamplingCleared(scene.data));
        allocator.DisableFailure();
    }
}

} // namespace skeletal_mesh_sampling_build_tests_file
