#include "EngineFileTestSupport.h"
#include "MaterialBundleCompileTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Font/EngineFontAssets.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>

// 월드 글자의 엔진 머티리얼 M_TextOpaque와 M_TextTranslucent의 시험이다(Docs/Design/Font 18.8절).
// M_TextTranslucent는 사용자가 골라 쓰는 에셋이라 엔진의 필수 목록에 없고, 가리키는 에셋이 없으면
// 쿠킹에도 들지 않는다. 그래서 셰이더가 컴파일되는지를 여기서 본다.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
namespace {

constexpr uint64 TextMaterialIdValue = 0xb60;
constexpr uint64 TextPageIdValue = 0xb61;
constexpr AssetId TranslucentTextMaterialId{Guid{0xc18e6b3d7a404d95ull, 0xb2f195e07c4a8d16ull}};

struct TextMaterialCase {
    StringView name;
    StringView package;
    StringView source;
    AssetId asset;
    BlendMode blendMode;
};

constexpr TextMaterialCase TextMaterials[] = {
    {"Opaque", "Content/Materials/M_TextOpaque.rasset",
     "SourceArt/Materials/M_TextOpaque.rmaterial", EngineTextMaterialId, BlendMode::Masked},
    {"Translucent", "Content/Materials/M_TextTranslucent.rasset",
     "SourceArt/Materials/M_TextTranslucent.rmaterial", TranslucentTextMaterialId,
     BlendMode::Translucent}};

// 머티리얼이 가리키는 엔진 글꼴을 페이지 하나로 대신한 장면이다.
struct TextMaterialScene : ProcessorScene {
    TextMaterialScene() noexcept {
        ObjectHandle page;
        ObjectHandle font;
        ready = ready && Add<Texture2D>(asset_test::FixedId(TextPageIdValue), pagePackage, page) &&
                Add<Font>(EngineTextFontId, fontPackage, font) && FillFont(font, page);
    }

    template <typename T>
    bool Add(AssetId id, RootRef<Package>& package, ObjectHandle& out) noexcept {
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), id, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        out = asset_test::Make<T>(registry, GeneratedType<T>::Id(), package.Handle(), "");
        return opener.Add(id, package.Handle()) && !out.IsNull();
    }

    bool FillFont(ObjectHandle font, ObjectHandle page) noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<Font>(registry, font, [&](Font& value) noexcept {
            value.cacheType = FontCacheType::Prebaked;
            return registry.AddReference(registry.OwnerAccess(), font, value.prebaked.pages, page)
                .IsOk();
        });
    }

    RootRef<Package> pagePackage;
    RootRef<Package> fontPackage;
};

// 원본을 임포트하고 한 형식으로 쿠킹해 셰이더를 모두 컴파일한다.
void CheckTextMaterialCompiles(const TextMaterialCase& one, StringView format, StringView backend,
                               StringView worker, StringView workRoot) noexcept {
    Allocator& allocator = manager_test::TestAllocator();
    TextMaterialScene scene;
    REQUIRE(scene.ready);
    Array<uint8> text(scene.env.allocator);
    REQUIRE(ReadEngineFile(one.source, scene.env.allocator, text));
    MaterialSourceImporter importer;
    SourceImportContext imported(
        scene, StringView(reinterpret_cast<const char*>(text.Data()), text.Size()),
        TextMaterialIdValue);
    REQUIRE(importer.Import(imported));
    CHECK(asset_test::WithBorrow<Material>(
        *scene.env.source, imported.output,
        [&](Material& value) noexcept { return value.traits.blendMode == one.blendMode; }));

    shader::ShaderFormatSnapshot snapshot(allocator);
    REQUIRE(shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, format, snapshot));
    REQUIRE(scene.UseFormat(shader::MakeShaderFormatFacts(snapshot.definition), backend));
    MaterialShaderBundleTable table(scene.env.allocator);
    MaterialCookProcessor processor(scene.env.allocator,
                                    Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
    processor.SetBundleTable(&table);
    CookOut out(scene.env.allocator);
    CookContext context = scene.Context(scene.packages[3].Handle(), TextMaterialIdValue, out);
    REQUIRE(processor.Cook(context));
    // 연결했지만 쓰이지 않는 핀 같은 번역 경고가 없다.
    CHECK(out.warnings.IsEmpty());

    shader::ShaderLibraryCookReport report(allocator);
    const Result<void> compiled =
        CompileMaterialBundles(scene, table, asset_test::FixedId(TextMaterialIdValue),
                               GeneratedType<Material>::Id(), snapshot, worker, workRoot, report);
    if (HasUnsupportedFormat(report)) {
        printf("[SKIP] MaterialCook_EngineTextMaterialsCompile: this host cannot build %.*s\n",
               static_cast<int>(format.ByteCount()), format.Data());
        return;
    }

    for (const shader::ShaderLibraryCookJobFailure& failure : report.failures) {
        fprintf(stderr, "%.*s %s %s: %.*s\n", static_cast<int>(one.name.ByteCount()),
                one.name.Data(), failure.formatId, failure.typeName,
                static_cast<int>(failure.diagnostics.ByteCount()), failure.diagnostics.Data());
    }

    CHECK(compiled.IsOk());
    CHECK(report.failures.IsEmpty());
    CHECK(report.bundleProblems.IsEmpty());
}

} // namespace

// 저장소의 두 에셋은 고정 id를 쓰고 지금의 원본으로 임포트한 것이다.
TEST(MaterialCook_EngineTextMaterialAssets) {
    for (const TextMaterialCase& one : TextMaterials) {
        CHECK(IsEngineAssetImportedFrom(one.package, one.source, one.asset,
                                        manager_test::TestAllocator()));
    }
}

// 두 머티리얼이 PC의 셰이더 형식마다 렌더러의 모든 pass로 컴파일된다.
TEST(MaterialCook_EngineTextMaterialsCompile) {
    char worker[manager_test::ManagerPathBytes];
    if (!manager_test::WorkerExecutable(worker)) {
        printf("[SKIP] MaterialCook_EngineTextMaterialsCompile: no ShaderCompileWorker\n");
        return;
    }

    shader_source_test::Fixture work;
    REQUIRE(work.Make("materialcooktext"));
    if (!manager_test::ToolsReady(worker, work)) {
        printf("[SKIP] MaterialCook_EngineTextMaterialsCompile: shader tool store is not "
               "bootstrapped\n");
        return;
    }

    const struct {
        StringView format;
        StringView backend;
    } formats[] = {{"D3D12_SM6", "D3D12"},
                   {"D3D11_SM5", "D3D11"},
                   {"VULKAN_SM5", "Vulkan"},
                   {"GLES31_PC", "OpenGL"}};
    for (const TextMaterialCase& one : TextMaterials) {
        for (const auto& target : formats) {
            char workRoot[manager_test::ManagerPathBytes];
            REQUIRE(snprintf(workRoot, sizeof(workRoot), "%s/%.*s%.*s", work.Path(),
                             static_cast<int>(one.name.ByteCount()), one.name.Data(),
                             static_cast<int>(target.backend.ByteCount()),
                             target.backend.Data()) > 0);
            CheckTextMaterialCompiles(one, target.format, target.backend, StringView(worker),
                                      StringView(workRoot));
        }
    }
}
#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks::material_cook_test
