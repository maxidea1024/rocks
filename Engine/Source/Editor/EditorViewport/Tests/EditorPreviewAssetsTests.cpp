#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <EditorViewport/EditorPreviewAssets.h>
#include <Platform/File.h>
#include <Projects/EngineDirectory.h>
#include <TestSupport/Test.h>

// 미리보기 에셋 id 시험이다(Docs/Design/RocksStrata 48.4절 1): 코드의 고정 id가 저장소의 에셋
// 파일과 같다. 어긋나면 미리보기의 하늘·바닥이 조용히 사라진다.
namespace editor_preview_assets_tests_file {

using namespace rocks;

namespace {

constexpr uint64 MaxEngineContentBytes = 1024u * 1024u;
constexpr usize EnginePathBytes = 1024;
constexpr StringView ContentMount = "/Engine/";

struct PreviewAsset {
    StringView path;
    AssetId id;
};

constexpr PreviewAsset PreviewAssets[] = {
    {"/Engine/Editor/Preview/T_PreviewStudio", editor::PreviewStudioCubemapId},
    {"/Engine/Editor/Preview/M_PreviewSky", editor::PreviewSkyMaterialId},
    {"/Engine/Editor/Preview/M_PreviewFloor", editor::PreviewFloorMaterialId},
    {"/Engine/BasicShapes/Sphere", editor::PreviewSphereMeshId},
    {"/Engine/BasicShapes/Cylinder", editor::PreviewCylinderMeshId}};

} // namespace

TEST(EditorPreviewAssets_FilesHaveTheFixedIds) {
    SystemAllocator allocator;
    char engine[EnginePathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(engine));
    REQUIRE(found);
    const StringView engineRoot(engine, found.Value());
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(engineRoot, engineRoot));
    AssetIndex index(allocator, layout);
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    options.engineVersion = build::CurrentEngineVersion();
    for (const PreviewAsset& asset : PreviewAssets) {
        StringBuilder<> file(allocator);
        const usize mount = ContentMount.ByteCount();
        REQUIRE(file.TryAppendFormat("{}.rasset",
                                     asset.path.SliceBytes(mount, asset.path.ByteCount() - mount)));
        REQUIRE(index.Refresh(platform::PhysicalFileSystem(), AssetMount::Engine, file.View(),
                              options));
        auto entry = index.FindById(asset.id);
        REQUIRE(entry);
        CHECK(entry.Value()->path.View() == asset.path);
    }
}

// 에디터 전용 에셋은 게임 쿠킹의 필수 목록에 넣지 않는다. 하나라도 있으면 쿠킹 설정 읽기가 목록
// 전체를 거부해 에디터의 에셋 원천이 시작하지 못한다(AssetSystem 10.5절 결정 4).
TEST(EditorPreviewAssets_AreNotRequiredGameContent) {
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
    const StringView content(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    CHECK(content.Contains("/Engine/BasicShapes/Sphere") && !content.Contains("/Engine/Editor/"));
}

} // namespace editor_preview_assets_tests_file
