#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UsdImporter/UsdMeshImporter.h>

// USD 원본 미리 보기 시험이다(Docs/Design/MeshEditor 10.12절 4·5): 스킨 판정, 그림 목록의 번호,
// 읽을 수 없는 문서, 할당 실패.
using namespace rocks;

namespace {

AssetImportSource UsdInspectSource(StringView text) noexcept {
    return {"source",
            "C:/Art/Model.usda",
            {reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()}};
}

constexpr StringView UsdImageDocument = R"fixture(#usda 1.0
def Mesh "Panel" {
    int[] faceVertexCounts = [3]
    int[] faceVertexIndices = [0,1,2]
    point3f[] points = [(0,0,0),(1,0,0),(1,1,0)]
}
def Material "Paint" {
    def Shader "First" {
        uniform token info:id = "UsdUVTexture"
        asset inputs:file = @./Textures/Wood.png@
    }
    def Shader "Reader" {
        uniform token info:id = "UsdPrimvarReader_float2"
        asset inputs:file = @NotATexture.png@
    }
    def Shader "Again" {
        uniform token info:id = "UsdUVTexture"
        asset inputs:file = @./Textures/Wood.png@
    }
}
def Material "Metal" {
    def Shader "Second" {
        uniform token info:id = "UsdUVTexture"
        asset inputs:file = @C:/Shared/Steel.png@
    }
}
)fixture";

constexpr StringView UsdMeshHead = R"fixture(#usda 1.0
def Mesh "Panel" {
    int[] faceVertexCounts = [3]
    int[] faceVertexIndices = [0,1,2]
    point3f[] points = [(0,0,0),(1,0,0),(1,1,0)]
)fixture";

} // namespace

TEST(UsdSourceInspection_Images) {
    SystemAllocator allocator;
    UsdMeshImporter importer;
    {
        AssetImportInspection inspection(allocator);
        auto inspected = importer.Inspect(UsdInspectSource(UsdImageDocument), inspection);
        REQUIRE(inspected);
        CHECK(inspection.importer.IsEmpty());
        // 같은 경로는 한 번이고 그림 셰이더만 센다. 번호는 처음 나온 순서다.
        REQUIRE(inspection.sources.Size() == 2);
        CHECK(inspection.sources[0].role.View() == "image:0" &&
              inspection.sources[0].path.View() == "./Textures/Wood.png" &&
              !inspection.sources[0].required);
        CHECK(inspection.sources[1].role.View() == "image:1" &&
              inspection.sources[1].path.View() == "C:/Shared/Steel.png");
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// Skeleton prim이나 스켈레톤 관계 하나만 있어도 스킨 임포터를 답한다.
TEST(UsdSourceInspection_ChoosesSkeletalImporter) {
    SystemAllocator allocator;
    UsdMeshImporter importer;
    struct Case {
        StringView tail;
        StringView expected;
    };
    const Case cases[] = {{"}\n", ""},
                          {"    rel skel:skeleton = </Rig>\n}\n", "usd_skeletal_mesh"},
                          {"}\ndef Skeleton \"Rig\" {\n}\n", "usd_skeletal_mesh"}};
    for (const Case& one : cases) {
        String text(allocator);
        REQUIRE(text.TryAppend(UsdMeshHead) && text.TryAppend(one.tail));
        AssetImportInspection inspection(allocator);
        REQUIRE(importer.Inspect(UsdInspectSource(text.View()), inspection));
        CHECK(inspection.importer == one.expected && inspection.sources.IsEmpty());
    }

    AssetImportInspection inspection(allocator);
    CHECK(importer.Inspect(UsdInspectSource("PXR-USDC"), inspection).Error() ==
          ErrorCode::Unsupported);
    CHECK(importer.Inspect(UsdInspectSource("#usda 1.0\n}"), inspection).Error() ==
          ErrorCode::CorruptData);
    CHECK(importer.Info().inspectsSource && UsdMeshImporter(true).Info().inspectsSource);
}

TEST(UsdSourceInspection_AllocationFailures) {
    SystemAllocator allocator;
    UsdMeshImporter importer;
    test::NFailAllocator failing(allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetImportInspection inspection(failing);
        failing.FailOnAttempt(attempt);
        auto inspected = importer.Inspect(UsdInspectSource(UsdImageDocument), inspection);
        const bool triggered = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!triggered) {
            CHECK(inspected && inspection.sources.Size() == 2);
            break;
        }

        CHECK(!inspected && inspected.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 0);
}
