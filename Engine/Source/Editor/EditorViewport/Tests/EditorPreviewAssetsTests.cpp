#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <EditorViewport/EditorPreviewAssets.h>
#include <Platform/File.h>
#include <Projects/EngineDirectory.h>
#include <TestSupport/Test.h>

// 미리보기 에셋 id 시험이다(Docs/Design/RocksStrata 48.4절 1): 코드의 고정 id가 엔진 필수 에셋 표와
// 같다. 어긋나면 미리보기의 하늘·바닥이 조용히 사라진다.
namespace editor_preview_assets_tests_file {

using namespace rocks;

namespace {

constexpr uint64 MaxEngineContentBytes = 1024u * 1024u;
constexpr usize EnginePathBytes = 1024;

struct RequiredAsset {
    StringView path;
    AssetId id;
};

constexpr RequiredAsset RequiredAssets[] = {
    {"/Engine/Editor/Preview/T_PreviewStudio", editor::PreviewStudioCubemapId},
    {"/Engine/Editor/Preview/M_PreviewSky", editor::PreviewSkyMaterialId},
    {"/Engine/Editor/Preview/M_PreviewFloor", editor::PreviewFloorMaterialId},
    {"/Engine/BasicShapes/Sphere", editor::PreviewSphereMeshId},
    {"/Engine/BasicShapes/Cylinder", editor::PreviewCylinderMeshId}};

} // namespace

TEST(EditorPreviewAssets_AreRequiredEngineContent) {
    SystemAllocator allocator;
    char engine[EnginePathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(engine));
    REQUIRE(found);
    StringBuilder<> path(allocator);
    REQUIRE(
        path.TryAppendFormat("{}/Config/EngineContent.json5", StringView(engine, found.Value())));
    Array<uint8> bytes(allocator);
    bool existed = false;
    REQUIRE(ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxEngineContentBytes, bytes,
                          existed));
    REQUIRE(existed);
    JsonDocument json(allocator);
    REQUIRE(
        json.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())).code ==
        JsonErrorCode::None);
    const JsonValue required = json.Root().Find("requiredAssets");
    REQUIRE(required.IsArray());
    for (const RequiredAsset& asset : RequiredAssets) {
        StringBuilder<> id(allocator);
        REQUIRE(id.TryAppendFormat("{}", asset.id));
        bool matched = false;
        for (usize index = 0; index < required.Size(); ++index) {
            const JsonValue entry = required.At(index);
            if (entry.Find("path").GetString() == asset.path) {
                matched = entry.Find("id").GetString() == id.View();
            }
        }

        CHECK(matched);
    }
}

} // namespace editor_preview_assets_tests_file
