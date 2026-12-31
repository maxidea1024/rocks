#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <TerrainTools/Display/TerrainDisplayMaterials.h>
#include <TestSupport/Test.h>

// 편집 표시 머티리얼의 테이블과 저장소 에셋의 대조다(Docs/Design/Terrain 7.8.5절·7.8.6절). 에셋이
// 지금 원본으로 가져온 것인지 확인하므로, 사용 대상과 파라미터는 원본에서 읽는다. 원본만 고치고
// 다시 가져오지 않으면 실패한다(다시 만들기: Engine/SourceArt/Editor/Terrain/
// import_terrain_editor.sh).
namespace rocks::terrain_display_materials_tests_file {

namespace {

constexpr uint64 DisplayAssetMaxBytes = 4u * 1024u * 1024u;
constexpr StringView DisplayMountPrefix = "/Engine/";

// 저장소 Engine 폴더 아래 relative의 경로다(이 파일은 Engine/Source/Developer/TerrainTools/Tests에
// 있다).
bool DisplayEnginePath(StringView relative, String& out) noexcept {
    constexpr uint32 LevelsBelowEngine = 5;
    const StringView source(__FILE__);
    usize cut = source.ByteCount();
    for (uint32 level = 0; level < LevelsBelowEngine && cut > 0; ++level) {
        --cut;
        while (cut > 0 && source.Data()[cut - 1] != '/' && source.Data()[cut - 1] != '\\') {
            --cut;
        }
    }

    return out.TryAssign(StringView(source.Data(), cut)).IsOk() && out.TryAppend(relative).IsOk();
}

bool ReadDisplayFile(StringView relative, Allocator& allocator, Array<uint8>& out) noexcept {
    String path(allocator);
    bool existed = false;
    return DisplayEnginePath(relative, path) &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), DisplayAssetMaxBytes, out,
                         existed)
               .IsOk() &&
           existed;
}

// type 노드들의 파라미터 이름이 expected와 정확히 같은가(순서는 보지 않는다).
bool HasExactParameters(const JsonValue& nodes, StringView type,
                        Span<const StringView> expected) noexcept {
    usize count = 0;
    bool known = true;
    for (usize index = 0; index < nodes.Size(); ++index) {
        const JsonValue node = nodes.At(index);
        if (node.Find("type").GetString() != type) {
            continue;
        }

        const StringView name =
            node.Find("properties").Find("value").Find("parameterName").GetString();
        bool listed = false;
        for (const StringView one : expected) {
            listed = listed || one == name;
        }

        known = known && listed;
        ++count;
    }

    // 이름이 겹치는 노드는 하나로 합쳐지지 않으므로 수가 같으면 목록이 같다.
    return known && count == expected.Size();
}

void CheckDisplayMaterial(const TerrainDisplayMaterialInfo& info) noexcept {
    SystemAllocator allocator;
    REQUIRE(info.path.StartsWith(DisplayMountPrefix, StringComparison::CaseSensitive));
    const StringView relative(info.path.Data() + DisplayMountPrefix.ByteCount(),
                              info.path.ByteCount() - DisplayMountPrefix.ByteCount());
    StringBuilder<> file(allocator);
    REQUIRE(file.TryAppendFormat("Content/{}.rasset", relative));
    Array<uint8> bytes(allocator);
    REQUIRE(ReadDisplayFile(file.View(), allocator, bytes));
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    auto contents = ReadPackage(allocator, bytes.View(), options);
    REQUIRE(contents);
    CHECK(contents.Value().header.assetId == info.asset);

    auto record = ReadImportRecord(allocator, info.asset, contents.Value().importRecord);
    REQUIRE(record);
    CHECK(record.Value().OwnedBy(info.asset));
    REQUIRE(record.Value().sources.Size() == 1);
    const ImportSource& source = record.Value().sources[0];
    StringBuilder<> expected(allocator);
    REQUIRE(expected.TryAppendFormat("SourceArt/{}.rmaterial", relative));
    CHECK(source.relativePath.View() == expected.View());
    String sourcePath(allocator);
    REQUIRE(DisplayEnginePath(expected.View(), sourcePath));
    Array<uint8> buffer(allocator);
    REQUIRE(buffer.TryResize(ImportStatusReadBytes));
    ErrorCode error = ErrorCode::None;
    CHECK(CheckImportSource(platform::PhysicalFileSystem(), sourcePath.View(), source.bytes,
                            source.hash, buffer.View(), error) == AssetDiagnosticCode::None);

    Array<uint8> text(allocator);
    REQUIRE(ReadDisplayFile(expected.View(), allocator, text));
    JsonDocument json(allocator);
    JsonReadOptions syntax;
    syntax.syntax = JsonSyntax::Json5;
    REQUIRE(json.Parse(StringView(reinterpret_cast<const char*>(text.Data()), text.Size()), syntax)
                .code == JsonErrorCode::None);
    CHECK(json.Root().Find("properties").Find("usage.vertexInputs").GetString() ==
          StringView("Terrain"));
    const JsonValue graphs = json.Root().Find("graph").Find("graphs");
    REQUIRE(graphs.IsArray() && graphs.Size() == 1);
    const JsonValue nodes = graphs.At(0).Find("nodes");
    REQUIRE(nodes.IsArray());
    CHECK(HasExactParameters(nodes, "Material.VectorParameter", info.vectors));
    CHECK(HasExactParameters(nodes, "Material.ScalarParameter", info.scalars));
    CHECK(HasExactParameters(nodes, "Material.TextureSampleParameter2D", info.textures));
}

} // namespace

TEST(TerrainDisplayMaterials_EngineAssets) {
    for (usize index = 0; index < static_cast<usize>(TerrainDisplayMaterial::Count); ++index) {
        CheckDisplayMaterial(
            TerrainDisplayMaterials::Info(static_cast<TerrainDisplayMaterial>(index)));
    }
}

} // namespace rocks::terrain_display_materials_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
