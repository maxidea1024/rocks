#include "../Private/MeshEditorAssets.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/File.h>
#include <Projects/EngineDirectory.h>
#include <TestSupport/Test.h>

// 메시 편집기가 쓰는 엔진 에셋의 시험이다(Docs/Design/MeshEditor 21.4절): 코드의 고정 id가 저장소의
// 에셋 파일과 같다. 어긋나면 마스크 보기가 조용히 기본 머티리얼로 보인다.
namespace mesh_editor_assets_tests_file {

using namespace rocks;

namespace {

constexpr usize EnginePathBytes = 1024;

} // namespace

TEST(MeshEditorAssets_FileHasTheFixedId) {
    SystemAllocator allocator;
    char engine[EnginePathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(engine));
    REQUIRE(found);
    const StringView root(engine, found.Value());
    ProjectLayout layout(allocator);
    REQUIRE(layout.Initialize(root, root));
    AssetIndex index(allocator, layout);
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    options.engineVersion = build::CurrentEngineVersion();
    REQUIRE(index.Refresh(platform::PhysicalFileSystem(), AssetMount::Engine,
                          "Editor/Mesh/M_MaterialMaskView.rasset", options));
    auto entry = index.FindById(editor::MaterialMaskViewId);
    REQUIRE(entry);
    CHECK(entry.Value()->path.View() == "/Engine/Editor/Mesh/M_MaterialMaskView");
}

} // namespace mesh_editor_assets_tests_file
