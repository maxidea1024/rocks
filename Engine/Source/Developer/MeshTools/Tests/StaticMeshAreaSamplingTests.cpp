#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Math/WeightedAliasTable.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <MeshTools/StaticMeshAreaSamplingBuild.h>
#include <MeshTools/StaticMeshPacking.h>
#include <Platform/Memory.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 정적 메시 면적 가중 표본 표 만들기와 로드 검증 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.20.8-Pu8g3SampleTables.ko.md): 섹션 셋(넓이 1·3, 삼각형 없음, 넓이 2)의 삼각형 표와 섹션 표가
// Core 표와 같은 값, 섹션 없음, 넓이가 넘치는 위치, 할당 실패, 표가 있는 LOD의 손상 꼴.
using namespace rocks;
namespace static_mesh_area_sampling_tests_file {

using rocks::test::NFailAllocator;

namespace {

// 삼각형 하나의 꼭짓점이다(넓이 = 밑변 × 높이 / 2 — 밑변은 x축, 꼭짓점은 y축).
struct TriangleShape {
    float base = 0.0f;
    float height = 0.0f;
};

// 섹션 0: 넓이 1(1 × 2 / 2)·3(3 × 2 / 2), 섹션 1: 삼각형 없음, 섹션 2: 넓이 2(2 × 2 / 2)다.
constexpr TriangleShape Section0[] = {{1.0f, 2.0f}, {3.0f, 2.0f}};
constexpr TriangleShape Section2[] = {{2.0f, 2.0f}};
constexpr float Section0Areas[] = {1.0f, 3.0f};
constexpr float Section2Areas[] = {2.0f};
constexpr float SectionAreas[] = {4.0f, 0.0f, 2.0f};
constexpr uint32 SectionCount = 3;

void AddSection(StaticMeshBuildResult& built, Span<const TriangleShape> shapes,
                float scale) noexcept {
    MeshBuildSection section;
    // 빈 섹션은 0, 0이다(빌드 결과와 같다).
    section.firstIndex = shapes.IsEmpty() ? 0 : static_cast<uint32>(built.indices.Size());
    section.triangleCount = static_cast<uint32>(shapes.Size());
    section.minVertex = shapes.IsEmpty() ? 0 : static_cast<uint32>(built.positions.Size());
    for (const TriangleShape& shape : shapes) {
        const Vec3 corners[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(shape.base * scale, 0.0f, 0.0f),
                                Vec3(0.0f, shape.height * scale, 0.0f)};
        for (const Vec3& corner : corners) {
            CHECK(built.indices.TryPushBack(static_cast<uint32>(built.positions.Size())));
            CHECK(built.positions.TryPushBack(corner));
            CHECK(built.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)));
            CHECK(built.tangents.TryPushBack(Vec3(1.0f, 0.0f, 0.0f)));
            CHECK(built.binormalSigns.TryPushBack(1.0f));
        }
    }

    section.maxVertex = shapes.IsEmpty() ? 0 : static_cast<uint32>(built.positions.Size()) - 1;
    CHECK(built.sections.TryPushBack(section));
}

// 섹션 셋의 쿠킹 LOD와 덩어리 byte다(scale은 위치 배율).
struct PackedLod {
    explicit PackedLod(Allocator& allocator) noexcept : lod(allocator), bytes(allocator) {
    }

    StaticMeshRenderLod lod;
    Array<uint8> bytes;
};

bool Pack(Allocator& allocator, float scale, PackedLod& out) noexcept {
    StaticMeshBuildResult built(allocator);
    AddSection(built, Span<const TriangleShape>(Section0), scale);
    AddSection(built, Span<const TriangleShape>(), scale);
    AddSection(built, Span<const TriangleShape>(Section2), scale);
    if (!PackStaticMeshLod(built, MeshBuildSettings{}, {}, MeshColorFormat::Bgra8Unorm, out.bytes,
                           out.lod)) {
        return false;
    }

    out.lod.data.bulkId = 1;
    out.lod.data.rawBytes = out.bytes.Size();
    return true;
}

// 표가 Core 표(같은 가중치)와 bit 단위로 같은가.
bool MatchesCore(Allocator& allocator, const MeshAliasTableData& table,
                 Span<const float> weights) noexcept {
    math::WeightedAliasTable expected(allocator);
    if (!expected.Build(weights) || table.probabilities.Size() != weights.Size() ||
        table.aliases.Size() != weights.Size() ||
        platform::BitCast<uint32>(table.totalWeight) !=
            platform::BitCast<uint32>(expected.TotalWeight())) {
        return false;
    }

    for (usize index = 0; index < weights.Size(); ++index) {
        if (platform::BitCast<uint32>(table.probabilities[index]) !=
                platform::BitCast<uint32>(expected.Probabilities()[index]) ||
            table.aliases[index] != expected.Aliases()[index]) {
            return false;
        }
    }

    return true;
}

bool IsEmptySampling(const StaticMeshAreaSampling& sampling) noexcept {
    return !sampling.HasTables() && sampling.sections.probabilities.IsEmpty() &&
           sampling.sections.aliases.IsEmpty() && sampling.sections.totalWeight == 0.0f;
}

// lod 하나의 renderData를 검증하고 실패면 그 진단을 돌려준다.
Result<void> ValidateOne(Allocator& allocator, StaticMeshRenderLod& lod,
                         MeshDiagnostic& failure) noexcept {
    StaticMeshRenderData data(allocator);
    if (auto pushed = data.lods.TryPushBack(Move(lod)); !pushed) {
        return pushed;
    }

    Result<void> checked = ValidateStaticMeshRenderData(data, &failure);
    lod = Move(data.lods[0]);
    return checked;
}

} // namespace

// 섹션마다 삼각형 넓이 표, 섹션 넓이 합 표다. 값은 Core 표와 같고, 삼각형 없는 섹션은 빈 표(합
// 0)다. 표가 있는 LOD는 로드 검증을 통과한다.
TEST(StaticMeshAreaSampling_Build) {
    SystemAllocator allocator;
    PackedLod packed(allocator);
    REQUIRE(Pack(allocator, 1.0f, packed));
    StaticMeshAreaSampling& sampling = packed.lod.areaWeightedSampling;
    REQUIRE(static_cast<bool>(
        BuildStaticMeshAreaSampling(packed.lod, packed.bytes.View(), allocator, sampling)));
    REQUIRE(sampling.HasTables() && sampling.sectionTriangles.Size() == SectionCount);
    CHECK(MatchesCore(allocator, sampling.sectionTriangles[0], Span<const float>(Section0Areas)));
    CHECK(MatchesCore(allocator, sampling.sectionTriangles[1], Span<const float>()));
    CHECK(MatchesCore(allocator, sampling.sectionTriangles[2], Span<const float>(Section2Areas)));
    CHECK(MatchesCore(allocator, sampling.sections, Span<const float>(SectionAreas)));
    // 넓이 1·3: 칸 0은 확률 0.5로 자신, 아니면 삼각형 1이다(UE Initialize를 손으로 따른 값).
    CHECK(sampling.sectionTriangles[0].probabilities[0] == 0.5f &&
          sampling.sectionTriangles[0].aliases[0] == 1 &&
          sampling.sectionTriangles[0].probabilities[1] == 1.0f &&
          sampling.sectionTriangles[0].aliases[1] == 1);
    CHECK(sampling.sections.totalWeight == 6.0f);
    MeshDiagnostic failure;
    CHECK(ValidateOne(allocator, packed.lod, failure).IsOk());

    // 다시 만들면 앞 표를 바꾼다(같은 값).
    REQUIRE(static_cast<bool>(
        BuildStaticMeshAreaSampling(packed.lod, packed.bytes.View(), allocator, sampling)));
    CHECK(sampling.sectionTriangles.Size() == SectionCount &&
          MatchesCore(allocator, sampling.sections, Span<const float>(SectionAreas)));
}

// 섹션이 없는 LOD는 표가 없다.
TEST(StaticMeshAreaSampling_NoSections) {
    SystemAllocator allocator;
    StaticMeshBuildResult built(allocator);
    PackedLod packed(allocator);
    REQUIRE(PackStaticMeshLod(built, MeshBuildSettings{}, {}, MeshColorFormat::Bgra8Unorm,
                              packed.bytes, packed.lod));
    REQUIRE(static_cast<bool>(BuildStaticMeshAreaSampling(
        packed.lod, packed.bytes.View(), allocator, packed.lod.areaWeightedSampling)));
    CHECK(IsEmptySampling(packed.lod.areaWeightedSampling));
}

// 넓이가 float 범위를 넘는 위치는 InvalidArgument이고 표는 빈다(앞 표도 버린다).
TEST(StaticMeshAreaSampling_Overflow) {
    SystemAllocator allocator;
    PackedLod good(allocator);
    REQUIRE(Pack(allocator, 1.0f, good));
    PackedLod huge(allocator);
    REQUIRE(Pack(allocator, 1.0e20f, huge));
    StaticMeshAreaSampling sampling(allocator);
    REQUIRE(static_cast<bool>(
        BuildStaticMeshAreaSampling(good.lod, good.bytes.View(), allocator, sampling)));
    auto built = BuildStaticMeshAreaSampling(huge.lod, huge.bytes.View(), allocator, sampling);
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(IsEmptySampling(sampling));
}

// 할당마다 실패시키면 OutOfMemory이고 표는 빈다(scratch·결과 배열 모두).
TEST(StaticMeshAreaSampling_AllocationFailure) {
    SystemAllocator backing;
    PackedLod packed(backing);
    REQUIRE(Pack(backing, 1.0f, packed));
    NFailAllocator allocator(backing);
    // 할당 수는 새 표에서 센다(성공한 Build가 남긴 용량은 다음 Build의 할당을 줄인다 — 차례마다 새
    // 표를 쓴다).
    {
        StaticMeshAreaSampling sampling(allocator);
        allocator.DisableFailure();
        REQUIRE(static_cast<bool>(
            BuildStaticMeshAreaSampling(packed.lod, packed.bytes.View(), allocator, sampling)));
    }

    const uint64 attempts = allocator.Attempts();
    CHECK(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        StaticMeshAreaSampling sampling(allocator);
        allocator.FailOnAttempt(attempt);
        auto built =
            BuildStaticMeshAreaSampling(packed.lod, packed.bytes.View(), allocator, sampling);
        CHECK(!built && built.Error() == ErrorCode::OutOfMemory);
        // 중간까지 만든 표도 비운다.
        CHECK(IsEmptySampling(sampling));
    }
}

// 표가 섹션·삼각형 수와 다름, 확률·alias·합이 범위 밖, data 없는 LOD의 표는 RenderAreaSampling
// 손상이다(index = LOD, count = 섹션 — 섹션 표·표 수 위반은 섹션 수).
TEST(StaticMeshAreaSampling_ValidateCorrupt) {
    SystemAllocator allocator;
    PackedLod packed(allocator);
    REQUIRE(Pack(allocator, 1.0f, packed));
    StaticMeshAreaSampling& sampling = packed.lod.areaWeightedSampling;
    REQUIRE(static_cast<bool>(
        BuildStaticMeshAreaSampling(packed.lod, packed.bytes.View(), allocator, sampling)));
    // 한 가지를 망가뜨리고 검증한 뒤 표를 다시 만든다.
    const auto expectCorrupt = [&](uint64 count, auto&& breakIt) noexcept {
        breakIt(sampling);
        MeshDiagnostic failure;
        auto checked = ValidateOne(allocator, packed.lod, failure);
        CHECK(!checked && checked.Error() == ErrorCode::CorruptData &&
              failure.issue == MeshIssue::RenderAreaSampling && failure.index == 0 &&
              failure.count == count && failure.code == AssetDiagnosticCode::CorruptPackage);
        REQUIRE(static_cast<bool>(
            BuildStaticMeshAreaSampling(packed.lod, packed.bytes.View(), allocator, sampling)));
    };

    expectCorrupt(SectionCount, [](StaticMeshAreaSampling& value) noexcept {
        value.sections.probabilities[1] = 1.5f;
    });
    expectCorrupt(SectionCount, [](StaticMeshAreaSampling& value) noexcept {
        value.sections.aliases[0] = static_cast<int32>(SectionCount);
    });
    expectCorrupt(SectionCount, [](StaticMeshAreaSampling& value) noexcept {
        value.sections.totalWeight = -1.0f;
    });
    expectCorrupt(SectionCount, [](StaticMeshAreaSampling& value) noexcept {
        (void)value.sectionTriangles.TryPopBack();
    });
    expectCorrupt(0, [](StaticMeshAreaSampling& value) noexcept {
        value.sectionTriangles[0].aliases[1] = -1;
    });
    expectCorrupt(2, [](StaticMeshAreaSampling& value) noexcept {
        (void)value.sectionTriangles[2].probabilities.TryPushBack(1.0f);
        (void)value.sectionTriangles[2].aliases.TryPushBack(0);
    });
    // 빈 삼각형 표의 합은 0이어야 한다.
    expectCorrupt(1, [](StaticMeshAreaSampling& value) noexcept {
        value.sectionTriangles[1].totalWeight = 1.0f;
    });

    // 표가 없는 LOD의 섹션 표는 비어 있어야 한다.
    expectCorrupt(SectionCount,
                  [](StaticMeshAreaSampling& value) noexcept { value.sectionTriangles.Clear(); });

    // data 없는 LOD(장치 없는 프로파일)는 표가 없어야 한다.
    StaticMeshRenderLod streamless(allocator);
    streamless.vertexCount = packed.lod.vertexCount;
    REQUIRE(static_cast<bool>(streamless.sections.TryAppend(packed.lod.sections.View())));
    MeshDiagnostic failure;
    CHECK(ValidateOne(allocator, streamless, failure).IsOk());
    streamless.areaWeightedSampling = Move(packed.lod.areaWeightedSampling);
    auto checked = ValidateOne(allocator, streamless, failure);
    CHECK(!checked && failure.issue == MeshIssue::RenderAreaSampling &&
          failure.count == SectionCount);
}

} // namespace static_mesh_area_sampling_tests_file
