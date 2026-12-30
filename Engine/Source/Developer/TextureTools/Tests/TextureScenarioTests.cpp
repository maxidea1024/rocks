#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/MemoryFileSystem.h"
#include "TextureImportTestSupport.h"

#include <AssetCooker/AssetCooker.module.generated.h>
#include <AssetCooker/CookProject.h>
#include <AssetDatabase/AssetService.h>
#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageLoad.h>
#include <GraphicsTypes/GraphicsBackend.h>
#include <GraphicsTypes/GraphicsPlatform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <ReflectionText/TextAssignments.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <TextureTools/TextureBuild.h>
#include <TextureTools/TextureCook.h>
#include <TextureTools/TextureFormatSelect.h>
#include <TextureTools/TextureImport.h>
#include <TargetProfiles/TargetProfile.h>

#include <stdio.h>
#include <string.h>
#include <ContentHashing/ContentHasher.h>

// 텍스처 시나리오다(Docs/Design/AssetSystem 12.15절 A5k — 14절 1·2·10·11·13·21·24번의 텍스처 경로):
// 제품 부품(AssetService·TextureTools 임포터·타입 hook·AssetCooker
// CookProject·TextureCookProcessor· 패키지 로드)을 이어 PNG 임포트 → 다시 열기(같은 id·픽셀) → 묶음
// 배열 → 설정 편집(Masks·LODBias — SRGB 정규화) → 원본 삭제 → 쿠킹 → 쿠킹 패키지 로드
// 대조(형식·mip·R·mip 0 상자 평균·EditorOnly 부재) → 다시 쿠킹(전부 재사용·같은 매니페스트 byte).
// 처리 단계 시나리오(12.18.4)는 단계별 대표 텍스처를 쿠킹해 로드한 mip byte가 해석 + BuildTexture
// 기대값과 같은지 본다.
using namespace rocks;
namespace texture_scenario_tests_file {

using graphics::PixelFormat;

using rocks::asset_database_test::ManualAssetClock;
using rocks::asset_database_test::MemoryFileSystem;
using rocks::asset_database_test::TempProject;
using texture_import_test::MakePng;
using texture_import_test::PngColor;

namespace {

constexpr int64 ScenarioStartTicks = 639000000000000000ll;
constexpr uint32 Side = 16;
constexpr uint8 Alpha = 200;
// 이 값 이상의 seed는 알파가 texel마다 [40, 240]으로 변한다(alpha coverage 임계 0.5를 걸치게 —
// 0이 아니라 PNG 채움을 피한다).
constexpr uint32 AlphaRampSeed = 100;
constexpr StringView CookedRoot = "Saved/Cooked/Windows";
constexpr StringView ManifestPath = "Saved/Cooked/Windows/CookedManifest.rman";

// texel (x, y)의 채널 c 값이다(seed마다 다르다 — 알파는 0이 아닌 값이라 PNG 채움을 피한다).
uint8 Texel(uint32 x, uint32 y, uint32 c, uint32 seed) noexcept {
    if (c == 3) {
        return seed >= AlphaRampSeed ? static_cast<uint8>(40 + (x * 29 + y * 13) % 201) : Alpha;
    }

    return static_cast<uint8>((x * 13 + y * 7 + c * 50 + seed * 31) & 0xFF);
}

Array<uint8> Png(Allocator& allocator, uint32 seed) noexcept {
    Array<uint32> texels(allocator);
    CHECK(texels.TryResize(usize{Side} * Side * 4));
    for (uint32 y = 0; y < Side; ++y) {
        for (uint32 x = 0; x < Side; ++x) {
            for (uint32 c = 0; c < 4; ++c) {
                texels[(usize{y} * Side + x) * 4 + c] = Texel(x, y, c, seed);
            }
        }
    }

    return MakePng(allocator, Side, Side, PngColor::Rgba, 8, texels.View());
}

// 선형 8비트 2×2 상자 평균의 UE 식이다(12.5절 — ((A + B) + C) + D) × 0.25, (uint8)(0.5 + v × 255)).
uint8 BoxAverage(uint8 a, uint8 b, uint8 c, uint8 d) noexcept {
    const float value = ((((a / 255.0f) + (b / 255.0f)) + (c / 255.0f)) + (d / 255.0f)) * 0.25f;
    return static_cast<uint8>(0.5f + value * 255.0f);
}

// 대입 목록이다.
struct Assignments {
    explicit Assignments(Allocator& allocator) noexcept : list(allocator) {
    }

    Assignments& Add(StringView text) noexcept {
        reflection_text::TextAssignment assignment;
        CHECK(reflection_text::MakeTextAssignment(text, static_cast<uint32>(list.Size()),
                                                  assignment));
        CHECK(list.TryPushBack(assignment));
        return *this;
    }

    Array<reflection_text::TextAssignment> list;
};

// 시나리오 장면이다: 타입(AssetCooker 집계 — Texture·AssetRuntime 포함), 프로젝트(임시 루트 +
// 메모리 파일 시스템), 텍스처 임포터·hook, 서비스, 쿠킹 처리기 표, 쿠킹 로드 Registry.
struct ScenarioScene {
    ScenarioScene() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          root("texture-scenario"), layout(allocator), files(allocator, Initialized(layout, root)),
          hooks(allocator, types), hookTokens(allocator), importers(allocator, types),
          importerTokens(allocator), clock(ScenarioStartTicks),
          processors(allocator, types, fallback), profile(allocator), settings(allocator),
          engineContent(allocator) {
        ready = static_cast<bool>(generated::AssetCooker::RegisterModuleTypes(registration)) &&
                static_cast<bool>(names.Initialize()) && root.made && files.Ready() &&
                files.AddDirectory("Content") && files.AddDirectory("Config") &&
                files.AddDirectory("SourceArt") &&
                static_cast<bool>(RegisterTextureTypeHooks(nullptr, hooks, hookTokens)) &&
                static_cast<bool>(
                    RegisterTextureImporters(&textureImporters, importers, importerTokens)) &&
                static_cast<bool>(RegisterTextureCookProcessors(&textureCook, processors)) &&
                static_cast<bool>(lock.Acquire(layout, 0)) &&
                static_cast<bool>(cookLock.Acquire(allocator, layout.SavedDirectory(),
                                                   CookRootKind::Game, "Windows", 0)) &&
                static_cast<bool>(profile.id.TryAssign("Windows"));
        String everything(allocator);
        ready = ready && everything.TryAssign("/Game/") &&
                settings.alwaysCook.TryPushBack(Move(everything));
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x54584353ull, 2}, options);
        if (made) {
            cooked = Move(made.Value());
        }

        ready = ready && cooked.Get() != nullptr;
        if (ready) {
            auto created = UniquePtr<AssetService>::TryMake(allocator, allocator, layout, Config());
            if (created) {
                service = Move(created.Value());
            }

            ready = service.Get() != nullptr && static_cast<bool>(service->Initialize());
        }
    }

    ~ScenarioScene() noexcept {
        loaded.Clear();
        service.Reset();
        cooked.Reset();
        hookTokens.Clear();
        importerTokens.Clear();
        CHECK(registration.Unregister());
    }

    static StringView Initialized(ProjectLayout& layout, const TempProject& project) noexcept {
        return layout.Initialize(project.Root(), StringView()) ? layout.Root() : project.Root();
    }

    AssetServiceConfig Config() noexcept {
        AssetServiceConfig config;
        config.packages.types = &types;
        config.packages.files = &files;
        config.packages.hooks = &hooks;
        config.packages.read.engineVersion = asset_test::TestEngineVersion;
        config.packages.registryContext = ContextId{0x54584353ull, 1};
        config.packages.registryOptions.names = &names;
        config.clock = &clock;
        config.importers = &importers;
        return config;
    }

    String Absolute(StringView relative) noexcept {
        String out(allocator);
        CHECK(out.TryAppend(layout.Root()) && out.TryAppend("/") && out.TryAppend(relative));
        return out;
    }

    Result<AssetId> Import(StringView path, StringView source, uint32 seed) noexcept {
        const Array<uint8> png = Png(allocator, seed);
        files.Remove(source);
        if (!files.AddFile(source, png.View())) {
            return Result<AssetId>::Failure(ErrorCode::OutOfMemory);
        }

        const String absolute = Absolute(source);
        const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, absolute.View()}};
        reflection_text::TextDiagnostics diagnostics(allocator);
        AssetImportResult result(allocator);
        if (auto imported = service->Import(lock, path, inputs, {}, {}, diagnostics, result);
            !imported) {
            return Result<AssetId>::Failure(imported.Error());
        }

        return Result<AssetId>::Success(result.id);
    }

    // 면 PNG 6장(seed + 면 번호)으로 Cube를 임포트한다(texture_cube — 면 역할 px…nz).
    Result<AssetId> ImportCube(StringView path, uint32 seed) noexcept {
        String sources[TextureCubeFaces] = {String(allocator), String(allocator),
                                            String(allocator), String(allocator),
                                            String(allocator), String(allocator)};
        AssetImportSourceInput inputs[TextureCubeFaces];
        for (uint32 face = 0; face < TextureCubeFaces; ++face) {
            StringBuilder<64> name(allocator);
            if (!name.TryAppend("SourceArt/Sky_") || !name.TryAppend(TextureCubeFaceRoles[face]) ||
                !name.TryAppend(".png")) {
                return Result<AssetId>::Failure(ErrorCode::OutOfMemory);
            }

            const Array<uint8> png = Png(allocator, seed + face);
            files.Remove(name.View());
            if (!files.AddFile(name.View(), png.View())) {
                return Result<AssetId>::Failure(ErrorCode::OutOfMemory);
            }

            sources[face] = Absolute(name.View());
            inputs[face] = {TextureCubeFaceRoles[face], sources[face].View()};
        }

        reflection_text::TextDiagnostics diagnostics(allocator);
        AssetImportResult result(allocator);
        if (auto imported =
                service->Import(lock, path, inputs, "texture_cube", {}, diagnostics, result);
            !imported) {
            return Result<AssetId>::Failure(imported.Error());
        }

        return Result<AssetId>::Success(result.id);
    }

    // 에디터 패키지의 텍스처를 연다(null이면 실패 — 패키지는 열린 채로 둔다).
    const Texture* Editor(AssetId asset) noexcept {
        auto opened = service->Packages().Open(asset);
        if (!opened) {
            return nullptr;
        }

        auto child = service->Packages().Registry().FindChild(service->Packages().Access(),
                                                              opened.Value(), "");
        if (!child) {
            return nullptr;
        }

        auto borrowed = service->Packages().Registry().Resolve<Texture>(
            service->Packages().Access(), child.Value());
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    // 에디터 패키지 원본 bulk byte다.
    Span<const uint8> EditorBulk(AssetId asset, const BulkDataRef& ref) noexcept {
        const auto* package = service->Packages().Find(asset);
        if (package == nullptr) {
            return {};
        }

        auto bytes = package->store->Read(ref);
        return bytes ? bytes.Value() : Span<const uint8>{};
    }

    // 쿠킹 처리기와 같은 규칙으로 빌드 설정을 만든다(12.18.4 시나리오 기대값 — 그룹 값·프로필
    // 이름·대상 플랫폼·norm16·샘플러 Point·합성 원본 기술). 합성 원본은 composite에 둔다.
    bool ExpectedSettings(const Texture& texture, TextureDimension dimension,
                          const Texture* referenced, TextureBuildSettings& out) noexcept {
        const TextureLodGroup group = FindTextureLodGroup(profile, texture.lodGroup);
        TextureLodGroupValues values;
        values.minLodSize = group.minLodSize;
        values.maxLodSize = group.maxLodSize;
        values.lodBias = group.lodBias;
        values.mipGenSettings = group.mipGenSettings;
        values.downscale = group.downscale;
        values.downscaleOptions = group.downscaleOptions;
        auto found = names.TryFind(profile.id.View());
        values.profile = found ? found.Value() : Name{};
        TextureBuildResult resolved(allocator);
        if (!ResolveTextureBuildSettings(texture, dimension, values, out, resolved)) {
            return false;
        }

        out.norm16Supported = profile.textureNorm16Supported;
        out.samplerPointFilter =
            TextureCookSamplerFilter(texture.filter, group) == TextureSamplerFilter::Point;
        auto platform = graphics::ParseGraphicsPlatformName(profile.id.View());
        if (!platform) {
            return false;
        }

        out.cookPlatform = static_cast<uint8>(platform.Value());
        out.cookBackends = 0;
        for (const String& name : profile.graphicsBackends) {
            auto backend = graphics::ParseBackendName(name.View());
            if (!backend) {
                return false;
            }

            out.cookBackends |= TextureFormatBackendBit(backend.Value());
        }

        if (out.compositeMode != TextureCompositeMode::Disabled) {
            const TextureSource* normal = referenced != nullptr ? &referenced->source : nullptr;
            if (normal == nullptr || normal->format == TextureSourceFormat::Invalid ||
                normal->bulk.IsEmpty() || normal->bulk.rawBytes == 0) {
                out.compositeMode = TextureCompositeMode::Disabled;
                out.compositePower = TextureBuildSettings{}.compositePower;
            } else {
                out.compositeFormat = normal->format;
                out.compositeSizeX = normal->sizeX;
                out.compositeSizeY = normal->sizeY;
                out.compositeSlices =
                    dimension == TextureDimension::Texture2D ? 1 : normal->numSlices;
                const bool gammaFormat = normal->format == TextureSourceFormat::G8 ||
                                         normal->format == TextureSourceFormat::GA8 ||
                                         normal->format == TextureSourceFormat::RGBA8;
                out.compositeSrgb = gammaFormat && referenced->srgb != 0;
                out.compositeLegacyGamma = out.compositeSrgb && referenced->useLegacyGamma != 0;
            }
        }

        return true;
    }

    CookProjectRequest Request() noexcept {
        CookProjectRequest request;
        request.files = &files;
        request.layout = &layout;
        request.lock = &lock;
        request.cookLock = &cookLock;
        request.index = &service->Index();
        request.packages = &service->Packages();
        request.types = &types;
        request.processors = &processors;
        request.profile = &profile;
        request.profileSettings =
            ContentHasher::Hash(Span<const uint8>(reinterpret_cast<const uint8*>("W"), 1));
        request.settings = &settings;
        request.cookSettings =
            ContentHasher::Hash(Span<const uint8>(reinterpret_cast<const uint8*>("S"), 1));
        request.engineContent = &engineContent;
        request.cookedBy = asset_test::TestEngineVersion;
        return request;
    }

    // 쿠킹 패키지 하나를 쿠킹 Registry에 로드하고 대표 텍스처를 준다(null이면 실패).
    const Texture* Load(AssetId asset, const ContentHash& hash) noexcept {
        StringBuilder<256> path(allocator);
        if (!path.TryAppend(CookedRoot) || !path.TryAppend("/") ||
            !AppendCookedPackagePath(path, asset, hash)) {
            return nullptr;
        }

        Array<uint8> bytes(allocator);
        if (!bytes.TryAppend(files.Bytes(path.View()))) {
            return nullptr;
        }

        PackageLoadOptions options;
        options.read.expectedKind = PackageKind::Cooked;
        auto made = UniquePtr<PackageLoadState>::TryMake(allocator, allocator, *cooked, types,
                                                         cooked->OwnerAccess(), options);
        if (!made) {
            return nullptr;
        }

        UniquePtr<PackageLoadState> state = Move(made.Value());
        if (!state->Prepare(Move(bytes), nullptr)) {
            return nullptr;
        }

        ConstructionContext transaction(*cooked, cooked->OwnerAccess());
        PackageLoadState* pointers[1] = {state.Get()};
        ObjectHandle handles[1] = {};
        RootRef<Object> roots[1];
        if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) ||
            !transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots))) {
            return nullptr;
        }

        if (!loaded.TryPushBack(Move(roots[0]))) {
            return nullptr;
        }

        auto child = cooked->FindChild(cooked->OwnerAccess(), handles[0], "");
        if (!child) {
            return nullptr;
        }

        lastPackage = handles[0];
        auto borrowed = cooked->Resolve<Texture>(cooked->OwnerAccess(), child.Value());
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    // 마지막으로 로드한 패키지의 bulk byte다.
    Span<const uint8> Bulk(const BulkDataRef& ref) noexcept {
        auto borrowed = cooked->Resolve<Package>(cooked->OwnerAccess(), lastPackage);
        if (!borrowed) {
            return {};
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return {};
        }

        auto bytes = value.Value()->BulkBytes(ref);
        return bytes ? bytes.Value() : Span<const uint8>{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    TempProject root;
    ProjectLayout layout;
    MemoryFileSystem files;
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> hookTokens;
    AssetImporterTable importers;
    Array<AssetImporterRegistration> importerTokens;
    TextureImporterSet textureImporters;
    ManualAssetClock clock;
    AssetDatabaseLock lock;
    CookRootLock cookLock;
    DefaultCookProcessor fallback;
    TextureCookProcessor textureCook;
    CookProcessorTable processors;
    TargetProfile profile;
    CookSettings settings;
    EngineContentSettings engineContent;
    UniquePtr<ObjectRegistry> cooked;
    UniquePtr<AssetService> service;
    Array<RootRef<Object>> loaded{allocator};
    ObjectHandle lastPackage{};
    bool ready = false;
};

const CookedManifestEntry* EntryOf(const CookedManifest& manifest, AssetId asset) noexcept {
    for (const CookedManifestEntry& entry : manifest.entries) {
        if (entry.asset == asset) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace

TEST(TextureScenario_ImportEditCookLoad) {
    ScenarioScene scene;
    REQUIRE(scene.ready);
    reflection_text::TextDiagnostics diagnostics(scene.allocator);

    // 1. 임포트와 다시 열기(같은 id·원본 픽셀).
    auto wall = scene.Import("/Game/T/Wall", "SourceArt/Wall.png", 1);
    auto wall2 = scene.Import("/Game/T/Wall2", "SourceArt/Wall2.png", 2);
    // 임포트는 연 패키지를 닫는다 — 다시 연다.
    REQUIRE(wall && wall2);
    CHECK(scene.service->Packages().Find(wall.Value()) == nullptr);
    auto reopened = scene.service->Packages().Open(wall.Value());
    REQUIRE(reopened);
    {
        auto child = scene.service->Packages().Registry().FindChild(
            scene.service->Packages().Access(), reopened.Value(), "");
        REQUIRE(child);
        auto borrowed = scene.service->Packages().Registry().Resolve<Texture>(
            scene.service->Packages().Access(), child.Value());
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        const Texture& texture = *value.Value();
        CHECK(texture.source.format == TextureSourceFormat::RGBA8 && texture.source.sizeX == Side &&
              texture.source.sizeY == Side && texture.srgb == 1);
        auto bytes = scene.service->Packages().Find(wall.Value())->store->Read(texture.source.bulk);
        REQUIRE(bytes && bytes.Value().Size() == usize{Side} * Side * 4);
        bool same = true;
        for (uint32 y = 0; y < Side; ++y) {
            for (uint32 x = 0; x < Side; ++x) {
                for (uint32 c = 0; c < 4; ++c) {
                    same =
                        same && bytes.Value()[(usize{y} * Side + x) * 4 + c] == Texel(x, y, c, 1);
                }
            }
        }

        CHECK(same);
    }

    REQUIRE(scene.service->Packages().Close(wall.Value()));

    // 2. 묶음 배열(원소 둘 — 처음 만들기 설정).
    Assignments bundle(scene.allocator);
    bundle.Add("sourceTextures=/Game/T/Wall,/Game/T/Wall2");
    auto array = scene.service->New(scene.lock, "Texture2DArray", "/Game/T/Arr", bundle.list.View(),
                                    diagnostics);
    REQUIRE(array);

    // 3. 설정 편집(Masks — 정규화가 SRGB를 끈다, LODBias 1, 압축 끔 — mip byte를 BGRA8로 그대로
    // 본다).
    Assignments edits(scene.allocator);
    edits.Add("compressionSettings=Masks").Add("compressionNone=true").Add("lodBias=1");
    REQUIRE(scene.service->Set(scene.lock, "/Game/T/Wall", edits.list.View(), false, diagnostics,
                               nullptr, nullptr));

    // 4. 원본 삭제 — 에디터 패키지만으로 쿠킹한다.
    scene.files.Remove("SourceArt/Wall.png");

    // 5. 쿠킹.
    CookProjectResult result(scene.allocator);
    REQUIRE(CookProject(scene.allocator, scene.Request(), result));
    CHECK(result.published && !result.HasErrors() && result.cooked == 3);
    auto manifest = ReadCookedManifest(scene.allocator, scene.files.Bytes(ManifestPath));
    REQUIRE(manifest && manifest.Value().entries.Size() == 3);
    Array<uint8> firstManifest(scene.allocator);
    REQUIRE(firstManifest.TryAppend(scene.files.Bytes(ManifestPath)));

    // 6. 로드 대조.
    {
        const CookedManifestEntry* entry = EntryOf(manifest.Value(), wall.Value());
        REQUIRE(entry != nullptr);
        const Texture* texture = scene.Load(entry->asset, entry->packageHash);
        REQUIRE(texture != nullptr);
        const TexturePlatformData& data = texture->platformData;
        CHECK(data.pixelFormat == static_cast<uint8>(graphics::PixelFormat::BGRA8Unorm) &&
              !data.srgb && data.numMips == 4 && data.sizeX == Side / 2 &&
              data.residentTailMips == 4);
        CHECK(texture->source.bulk.IsEmpty() && texture->source.sizeX == 0);
        const Span<const uint8> tail = scene.Bulk(data.tailBulk);
        REQUIRE(tail.Size() == 8 * 8 * 4 + 4 * 4 * 4 + 2 * 2 * 4 + 4);
        // mip 0 = 원본 mip 1(2×2 상자 평균 — 8비트 선형 디코딩 식은 빌드 때 UE와 대조하므로 1
        // 차이를 허용한다).
        bool close = true;
        for (uint32 j = 0; j < Side / 2; ++j) {
            for (uint32 i = 0; i < Side / 2; ++i) {
                for (uint32 c = 0; c < 4; ++c) {
                    const uint8 expected = BoxAverage(
                        Texel(2 * i, 2 * j, c, 1), Texel(2 * i + 1, 2 * j, c, 1),
                        Texel(2 * i, 2 * j + 1, c, 1), Texel(2 * i + 1, 2 * j + 1, c, 1));
                    // BGRA8 byte 순서(B, G, R, A)다.
                    constexpr uint32 Bgra[4] = {2, 1, 0, 3};
                    const int32 actual = tail[(usize{j} * (Side / 2) + i) * 4 + Bgra[c]];
                    const int32 difference = actual - static_cast<int32>(expected);
                    close = close && difference >= -1 && difference <= 1;
                }
            }
        }

        CHECK(close);
    }

    {
        const CookedManifestEntry* entry = EntryOf(manifest.Value(), wall2.Value());
        REQUIRE(entry != nullptr);
        const Texture* texture = scene.Load(entry->asset, entry->packageHash);
        REQUIRE(texture != nullptr);
        // Default·sRGB·알파 200 → AutoDXT BC3 sRGB(12.17.5 2).
        CHECK(texture->platformData.pixelFormat ==
                  static_cast<uint8>(graphics::PixelFormat::BC3UnormSrgb) &&
              texture->platformData.srgb && texture->platformData.numMips == 5 &&
              texture->platformData.residentTailMips == 5);
    }

    {
        const CookedManifestEntry* entry = EntryOf(manifest.Value(), array.Value());
        REQUIRE(entry != nullptr);
        const Texture* texture = scene.Load(entry->asset, entry->packageHash);
        REQUIRE(texture != nullptr);
        const TexturePlatformData& data = texture->platformData;
        CHECK(data.dimension == TextureDimension::Texture2DArray &&
              data.pixelFormat == static_cast<uint8>(graphics::PixelFormat::BC3UnormSrgb) &&
              data.numSlices == 2 && data.numMips == 1 && data.residentTailMips == 1 &&
              data.tailBulk.rawBytes == usize{Side / 4} * (Side / 4) * 16 * 2);
        CHECK(static_cast<const Texture2DArray*>(texture)->sourceTextures.Size() == 0 &&
              texture->source.bulk.IsEmpty());
    }

    // 7. 다시 쿠킹 — 전부 재사용, 같은 매니페스트 byte.
    CookProjectResult again(scene.allocator);
    REQUIRE(CookProject(scene.allocator, scene.Request(), again));
    CHECK(again.published && again.cooked == 0 && again.reused == 3);
    CHECK(asset_test::SameBytes(scene.files.Bytes(ManifestPath), firstManifest.View()));
}

// 처리 단계 쿠킹 시나리오(12.18.4): Sharpen5 + alpha coverage, 색 보정, Downscale, 다른 패키지
// 합성, Angular Cube, YCoCg를 편집 → 쿠킹 → 로드한 mip byte가 해석 + BuildTexture 기대값과 같고, 각
// 설정이 출력에 닿으며(기본 설정 빌드와 다름), 다시 쿠킹은 전부 재사용이다.
TEST(TextureScenario_ProcessingStagesCook) {
    ScenarioScene scene;
    REQUIRE(scene.ready);
    reflection_text::TextDiagnostics diagnostics(scene.allocator);
    auto normal = scene.Import("/Game/P/Normal", "SourceArt/Normal.png", 3);
    auto rough = scene.Import("/Game/P/Rough", "SourceArt/Rough.png", 4);
    auto sharp = scene.Import("/Game/P/Sharp", "SourceArt/Sharp.png", AlphaRampSeed + 5);
    auto rough2 = scene.Import("/Game/P/Rough2", "SourceArt/Rough2.png", 9);
    auto tint = scene.Import("/Game/P/Tint", "SourceArt/Tint.png", 6);
    auto small = scene.Import("/Game/P/Small", "SourceArt/Small.png", 7);
    auto vt = scene.Import("/Game/P/Vt", "SourceArt/Vt.png", 8);
    auto sky = scene.ImportCube("/Game/P/Sky", 10);
    REQUIRE(normal && rough && rough2 && sharp && tint && small && vt && sky);

    struct Edit {
        const char* path;
        const char* lines[4];
    };
    const Edit edits[] = {
        {"/Game/P/Sharp",
         {"mipGenSettings=Sharpen5", "doScaleMipsForAlphaCoverage=true",
          "alphaCoverageThresholds.w=0.5", nullptr}},
        {"/Game/P/Tint", {"adjustBrightness=1.5", "adjustHue=30", nullptr, nullptr}},
        {"/Game/P/Small",
         {"mipGenSettings=NoMipmaps", "downscale.defaultValue=2", nullptr, nullptr}},
        {"/Game/P/Rough",
         {"compositeTexture=/Game/P/Normal", "compositeTextureMode=NormalRoughnessToAlpha", nullptr,
          nullptr}},
        {"/Game/P/Sky", {"mipGenSettings=Angular", nullptr, nullptr, nullptr}},
        // 2D가 Cube(6 slice)를 참조하면 쿠킹이 합성 원본의 첫 slice만 넘긴다.
        {"/Game/P/Rough2",
         {"compositeTexture=/Game/P/Sky", "compositeTextureMode=NormalRoughnessToRed", nullptr,
          nullptr}},
        {"/Game/P/Vt", {"compressionYCoCg=true", nullptr, nullptr, nullptr}},
    };
    for (const Edit& edit : edits) {
        Assignments list(scene.allocator);
        list.Add("compressionNone=true");
        for (const char* line : edit.lines) {
            if (line != nullptr) {
                list.Add(line);
            }
        }

        const bool set = static_cast<bool>(scene.service->Set(
            scene.lock, edit.path, list.list.View(), false, diagnostics, nullptr, nullptr));
        if (!set) {
            fprintf(stderr, "set failed: %s\n", edit.path);
        }

        REQUIRE(set);
    }

    CookProjectResult result(scene.allocator);
    REQUIRE(CookProject(scene.allocator, scene.Request(), result));
    CHECK(result.published && !result.HasErrors() && result.cooked == 8);
    auto manifest = ReadCookedManifest(scene.allocator, scene.files.Bytes(ManifestPath));
    REQUIRE(manifest && manifest.Value().entries.Size() == 8);
    Array<uint8> firstManifest(scene.allocator);
    REQUIRE(firstManifest.TryAppend(scene.files.Bytes(ManifestPath)));

    const Texture* normalTexture = scene.Editor(normal.Value());
    REQUIRE(normalTexture != nullptr);
    const Span<const uint8> normalBytes =
        scene.EditorBulk(normal.Value(), normalTexture->source.bulk);
    REQUIRE(!normalBytes.IsEmpty());
    const Texture* skyTexture = scene.Editor(sky.Value());
    REQUIRE(skyTexture != nullptr && skyTexture->source.numSlices == TextureCubeFaces);
    const Span<const uint8> skyBytes = scene.EditorBulk(sky.Value(), skyTexture->source.bulk);
    REQUIRE(skyBytes.Size() == usize{Side} * Side * 4 * TextureCubeFaces);

    struct Case {
        AssetId asset;
        TextureDimension dimension;
        const Texture* referenced;
        Span<const uint8> compositeBytes;
    };
    const Case cases[] = {
        {sharp.Value(), TextureDimension::Texture2D, nullptr, {}},
        {tint.Value(), TextureDimension::Texture2D, nullptr, {}},
        {small.Value(), TextureDimension::Texture2D, nullptr, {}},
        {rough.Value(), TextureDimension::Texture2D, normalTexture, normalBytes},
        {sky.Value(), TextureDimension::TextureCube, nullptr, {}},
        {vt.Value(), TextureDimension::Texture2D, nullptr, {}},
        // 첫 slice만(UE FTextureSourceData::Init).
        {rough2.Value(), TextureDimension::Texture2D, skyTexture,
         skyBytes.Slice(0, usize{Side} * Side * 4)},
    };
    for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        const Case& one = cases[index];
        const Texture* editor = scene.Editor(one.asset);
        REQUIRE(editor != nullptr);
        const Span<const uint8> pixels = scene.EditorBulk(one.asset, editor->source.bulk);
        REQUIRE(!pixels.IsEmpty());
        TextureBuildSettings settings;
        REQUIRE(scene.ExpectedSettings(*editor, one.dimension, one.referenced, settings));

        // 편집 값이 해석에 들어 있고, 그 효과를 끈 설정은 기본값이다.
        TextureBuildSettings plain = settings;
        bool edited = false;
        switch (index) {
        case 0:
            edited = settings.mipGenSettings == TextureMipGenSettings::Sharpen5 &&
                     settings.alphaCoverage && settings.alphaCoverageThresholds.w == 0.5f;
            plain.mipGenSettings = TextureMipGenSettings::SimpleAverage;
            plain.alphaCoverage = false;
            plain.alphaCoverageThresholds = TextureBuildSettings{}.alphaCoverageThresholds;
            break;
        case 1:
            edited = settings.adjustBrightness == 1.5f && settings.adjustHue == 30.0f;
            plain.adjustBrightness = 1.0f;
            plain.adjustHue = 0.0f;
            break;
        case 2:
            edited = settings.mipGenSettings == TextureMipGenSettings::NoMipmaps &&
                     settings.downscale == 2.0f;
            plain.downscale = 1.0f;
            break;
        case 3:
            edited = settings.compositeMode == TextureCompositeMode::NormalRoughnessToAlpha &&
                     settings.compositeFormat == TextureSourceFormat::RGBA8;
            plain.compositeMode = TextureCompositeMode::Disabled;
            break;
        case 4:
            edited = settings.mipGenSettings == TextureMipGenSettings::Angular;
            plain.mipGenSettings = TextureMipGenSettings::SimpleAverage;
            break;
        case 6:
            edited = settings.compositeMode == TextureCompositeMode::NormalRoughnessToRed &&
                     settings.compositeSlices == 1 && settings.compositeSizeX == Side;
            plain.compositeMode = TextureCompositeMode::Disabled;
            break;
        default:
            edited = settings.applyYCoCgBlockScale;
            plain.applyYCoCgBlockScale = false;
            break;
        }

        CHECK(edited);
        const TextureCompositeSource composite{one.compositeBytes};
        const TextureCompositeSource* compositeSource =
            settings.compositeMode != TextureCompositeMode::Disabled ? &composite : nullptr;
        TextureBuildResult expected(scene.allocator);
        REQUIRE(BuildTexture(scene.allocator, settings, pixels, expected, {}, compositeSource));
        TextureBuildResult baseline(scene.allocator);
        REQUIRE(BuildTexture(scene.allocator, plain, pixels, baseline));
        bool differs = baseline.mips.Size() != expected.mips.Size();
        for (usize mip = 0; !differs && mip < expected.mips.Size(); ++mip) {
            differs = baseline.mips[mip].bytes.Size() != expected.mips[mip].bytes.Size() ||
                      memcmp(baseline.mips[mip].bytes.Data(), expected.mips[mip].bytes.Data(),
                             expected.mips[mip].bytes.Size()) != 0;
        }

        CHECK(differs);

        // Sharp는 alpha coverage 하나만 꺼도 출력이 달라진다(알파가 임계를 걸친다).
        if (index == 0) {
            TextureBuildSettings uncovered = settings;
            uncovered.alphaCoverage = false;
            uncovered.alphaCoverageThresholds = TextureBuildSettings{}.alphaCoverageThresholds;
            TextureBuildResult without(scene.allocator);
            REQUIRE(BuildTexture(scene.allocator, uncovered, pixels, without));
            bool coverageDiffers = false;
            for (usize mip = 1; mip < expected.mips.Size() && mip < without.mips.Size(); ++mip) {
                coverageDiffers = coverageDiffers || memcmp(without.mips[mip].bytes.Data(),
                                                            expected.mips[mip].bytes.Data(),
                                                            expected.mips[mip].bytes.Size()) != 0;
            }

            CHECK(coverageDiffers);
        }

        const CookedManifestEntry* entry = EntryOf(manifest.Value(), one.asset);
        REQUIRE(entry != nullptr);
        const Texture* cooked = scene.Load(entry->asset, entry->packageHash);
        REQUIRE(cooked != nullptr);
        const TexturePlatformData& data = cooked->platformData;
        REQUIRE(data.numMips == expected.mips.Size() && data.residentTailMips == data.numMips &&
                data.mips.Size() == data.numMips);
        CHECK(data.pixelFormat == static_cast<uint8>(expected.pixelFormat) &&
              data.dimension == one.dimension && data.sizeX == expected.mips[0].sizeX);
        const Span<const uint8> tail = scene.Bulk(data.tailBulk);
        bool same = true;
        for (usize mip = 0; mip < expected.mips.Size(); ++mip) {
            const TextureMipData& stored = data.mips[mip];
            const Array<uint8>& bytes = expected.mips[mip].bytes;
            same = same && stored.byteSize == bytes.Size() &&
                   stored.tailOffset + bytes.Size() <= tail.Size() &&
                   memcmp(tail.Data() + stored.tailOffset, bytes.Data(), bytes.Size()) == 0;
        }

        if (!same) {
            fprintf(stderr, "processing scenario case %llu: cooked mips differ\n",
                    static_cast<unsigned long long>(index));
        }

        CHECK(same);
    }

    // 다시 쿠킹 — 전부 재사용(키 구성은 TextureCook_CompositeNuggetKeys가 본다).
    CookProjectResult again(scene.allocator);
    REQUIRE(CookProject(scene.allocator, scene.Request(), again));
    CHECK(again.published && again.cooked == 0 && again.reused == 8);
    CHECK(asset_test::SameBytes(scene.files.Bytes(ManifestPath), firstManifest.View()));
}

} // namespace texture_scenario_tests_file
