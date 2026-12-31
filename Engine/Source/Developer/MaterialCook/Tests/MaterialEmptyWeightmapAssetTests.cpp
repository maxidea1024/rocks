#include "MaterialCookProcessorTestSupport.h"

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/Compiler.h>
#include <Core/Build/BuildInfo.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <Object/ConstructionContext.h>

// 엔진 에셋 `/Engine/Materials/T_EmptyWeightmap`의 시험이다(Docs/Design/Terrain 14.6.2절): 저장소
// 패키지의 id, 원본, 설정, 픽셀과 `EngineContent.json5` 항목.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
namespace {

constexpr uint64 EmptyWeightmapMaxBytes = 1024u * 1024u;
constexpr uint32 EmptyWeightmapSize = 4;
constexpr uint32 EmptyWeightmapPixelBytes = 4;
constexpr StringView EmptyWeightmapSource = "SourceArt/Materials/T_EmptyWeightmap.png";

// 저장소 Engine 폴더 아래 relative의 경로다(이 파일은 Engine/Source/Developer/MaterialCook/Tests에
// 있다).
bool EmptyWeightmapEnginePath(StringView relative, String& out) noexcept {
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

bool ReadEmptyWeightmapFile(StringView relative, Allocator& allocator, Array<uint8>& out) noexcept {
    String path(allocator);
    bool existed = false;
    return EmptyWeightmapEnginePath(relative, path) &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), EmptyWeightmapMaxBytes, out,
                         existed)
               .IsOk() &&
           existed;
}

} // namespace

// 패키지가 지금 원본으로 가져온 것이고, 모든 채널이 0인 선형 텍스처이며 압축과 mip이 없다.
TEST(MaterialCook_EngineEmptyWeightmapAsset) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    ObjectRegistry& registry = *scene.env.source;
    Array<uint8> bytes(allocator);
    REQUIRE(ReadEmptyWeightmapFile("Content/Materials/T_EmptyWeightmap.rasset", allocator, bytes));
    PackageLoadOptions options;
    options.read.expectedKind = PackageKind::Editor;
    options.read.engineVersion = build::CurrentEngineVersion();
    PackageLoadState state(allocator, registry, scene.env.types, registry.OwnerAccess(), options);
    AssetDiagnostic failure;
    REQUIRE(state.Prepare(Move(bytes), &failure));
    CHECK(!state.IsReadOnly());
    CHECK(state.Id() == material::EmptyWeightmapTextureId);

    auto record = ReadImportRecord(allocator, material::EmptyWeightmapTextureId,
                                   state.Contents().importRecord);
    REQUIRE(record);
    REQUIRE(record.Value().sources.Size() == 1);
    const ImportSource& source = record.Value().sources[0];
    CHECK(source.relativePath.View() == EmptyWeightmapSource);
    String sourcePath(allocator);
    REQUIRE(EmptyWeightmapEnginePath(EmptyWeightmapSource, sourcePath));
    Array<uint8> buffer(allocator);
    REQUIRE(buffer.TryResize(ImportStatusReadBytes));
    ErrorCode error = ErrorCode::None;
    CHECK(CheckImportSource(platform::PhysicalFileSystem(), sourcePath.View(), source.bytes,
                            source.hash, buffer.View(), error) == AssetDiagnosticCode::None);

    Array<uint8> pixels(allocator);
    Array<PackageBulkSlot> slots(allocator);
    REQUIRE(DecodePackageBulk(state.Contents(), pixels, slots, EmptyWeightmapMaxBytes));
    REQUIRE(pixels.Size() == EmptyWeightmapSize * EmptyWeightmapSize * EmptyWeightmapPixelBytes);
    for (const uint8 value : pixels) {
        CHECK(value == 0);
    }

    ConstructionContext transaction(registry, registry.OwnerAccess());
    PackageLoadState* states[] = {&state};
    ObjectHandle packages[1];
    REQUIRE(InstantiatePackages(transaction, states, nullptr, packages, &failure));
    RootRef<Object> roots[1];
    REQUIRE(transaction.Commit(packages, roots));
    auto representative = registry.FindChild(registry.OwnerAccess(), packages[0], "");
    REQUIRE(representative);
    CHECK(asset_test::WithBorrow<Texture2D>(
        registry, representative.Value(), [](const Texture2D& value) noexcept {
            return value.source.sizeX == EmptyWeightmapSize &&
                   value.source.sizeY == EmptyWeightmapSize && value.srgb == 0 &&
                   value.compressionNone == 1 && value.neverStream == 1 &&
                   value.mipGenSettings == TextureMipGenSettings::NoMipmaps;
        }));

    // 쿠킹이 언제나 담는 필수 항목이다.
    Array<uint8> contentBytes(allocator);
    REQUIRE(ReadEmptyWeightmapFile("Config/EngineContent.json5", allocator, contentBytes));
    JsonDocument json(allocator);
    JsonReadOptions syntax;
    syntax.syntax = JsonSyntax::Json5;
    REQUIRE(json.Parse(StringView(reinterpret_cast<const char*>(contentBytes.Data()),
                                  contentBytes.Size()),
                       syntax)
                .code == JsonErrorCode::None);
    StringBuilder<> id(allocator);
    REQUIRE(id.TryAppendFormat("{}", material::EmptyWeightmapTextureId));
    const JsonValue required = json.Root().Find("requiredAssets");
    REQUIRE(required.IsArray());
    bool listed = false;
    for (usize index = 0; index < required.Size(); ++index) {
        const JsonValue entry = required.At(index);
        listed = listed || (entry.Find("path").GetString() ==
                                StringView("/Engine/Materials/T_EmptyWeightmap") &&
                            entry.Find("id").GetString() == id.View() &&
                            entry.Find("type").GetString() == StringView("Texture2D"));
    }

    CHECK(listed);
}
#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks::material_cook_test
