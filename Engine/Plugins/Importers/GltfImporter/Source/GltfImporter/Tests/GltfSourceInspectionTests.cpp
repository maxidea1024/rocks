#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <GltfImporter/GltfMeshImporter.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// glTF 원본 미리 보기 시험이다(Docs/Design/MeshEditor 10.12절 4·5): 스킨 판정, 외부 파일 목록과
// 경로 풀기, 읽을 수 없는 문서, 할당 실패.
using namespace rocks;

namespace {

AssetImportSource GltfInspectSource(StringView text) noexcept {
    return {"source",
            "C:/Art/Model.gltf",
            {reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()}};
}

constexpr StringView GltfExternalDocument = R"fixture({
    "asset": {"version": "2.0"},
    "buffers": [
        {"byteLength": 4, "uri": "data:application/octet-stream;base64,AAAAAA=="},
        {"byteLength": 4, "uri": "My%20Model.bin"}
    ],
    "images": [
        {"uri": "data:image/png;base64,AAAA"},
        {"uri": "Textures\/Wood%2.png"},
        {"uri": "\uc7ac\uc9c8/%EB%82%98%EB%AC%B4.png"},
        {"uri": "%FF.png"},
        {"mimeType": "image/png"}
    ]
})fixture";

} // namespace

TEST(GltfSourceInspection_ExternalFiles) {
    SystemAllocator allocator;
    GltfMeshImporter importer;
    {
        AssetImportInspection inspection(allocator);
        auto inspected = importer.Inspect(GltfInspectSource(GltfExternalDocument), inspection);
        REQUIRE(inspected);
        CHECK(inspection.importer.IsEmpty());
        // data: 원본과 URI 없는 image는 빠지고 번호는 문서 배열의 번호다. 잘못된 '%'와 UTF-8이 아닌
        // 결과는 적힌 그대로다.
        const auto& sources = inspection.sources;
        REQUIRE(sources.Size() == 4);
        CHECK(sources[0].role.View() == "buffer:1" && sources[0].path.View() == "My Model.bin" &&
              sources[0].required);
        CHECK(sources[1].role.View() == "image:1" &&
              sources[1].path.View() == "Textures/Wood%2.png" && !sources[1].required);
        CHECK(sources[2].role.View() == "image:2" && sources[2].path.View() == "재질/나무.png" &&
              !sources[2].required);
        CHECK(sources[3].role.View() == "image:3" && sources[3].path.View() == "%FF.png");
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 메시를 단 노드에 스킨이 있을 때만 스킨 임포터를 답한다. 쓰지 않는 skins만으로는 아니다.
TEST(GltfSourceInspection_ChoosesSkeletalImporter) {
    SystemAllocator allocator;
    GltfMeshImporter importer;
    struct Case {
        StringView nodes;
        StringView expected;
    };
    const Case cases[] = {{R"([{"mesh": 0}, {"name": "Root"}])", ""},
                          {R"([{"name": "Root"}, {"mesh": 0, "skin": 0}])", "gltf_skeletal_mesh"}};
    for (const Case& one : cases) {
        String text(allocator);
        REQUIRE(text.TryAppend(R"({"asset": {"version": "2.0"}, "meshes": [{"primitives": []}],)"
                               R"( "skins": [{"joints": [0]}], "nodes": )") &&
                text.TryAppend(one.nodes) && text.TryAppend("}"));
        AssetImportInspection inspection(allocator);
        REQUIRE(importer.Inspect(GltfInspectSource(text.View()), inspection));
        CHECK(inspection.importer == one.expected && inspection.sources.IsEmpty());
    }

    AssetImportInspection inspection(allocator);
    CHECK(importer.Inspect(GltfInspectSource("{"), inspection).Error() == ErrorCode::CorruptData);
    CHECK(importer.Info().inspectsSource && GltfMeshImporter(true).Info().inspectsSource);
}

TEST(GltfSourceInspection_AllocationFailures) {
    SystemAllocator allocator;
    GltfMeshImporter importer;
    test::NFailAllocator failing(allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetImportInspection inspection(failing);
        failing.FailOnAttempt(attempt);
        auto inspected = importer.Inspect(GltfInspectSource(GltfExternalDocument), inspection);
        const bool triggered = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!triggered) {
            CHECK(inspected && inspection.sources.Size() == 4);
            break;
        }

        CHECK(!inspected && inspected.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 0);
}
