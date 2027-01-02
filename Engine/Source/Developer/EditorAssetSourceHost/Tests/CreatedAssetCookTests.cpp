// 기본값으로 만든 에셋의 쿠킹 시험이다(Docs/Design/RocksStrata 33.12절 16): 만들기 메뉴가 묻지 않고
// 만드는 종류는 만든 그대로 제품 처리기의 쿠킹을 통과해야 한다. 아무것도 고치지 않고 쿠킹할 수 없는
// 종류는 만들자마자 프로젝트의 쿠킹을 막으므로 메뉴에 켜지 않는다.
#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"

#include <AssetCommandlets/AssetCookCommandlet.h>
#include <AssetCommandlets/AssetEditCommandlet.h>
#include <AssetCooker/CookArtifacts.h>
#include <AssetRuntime/CookedManifest.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <HostConfig/HostSettings.h>
#include <ProductAssetHooks/ProductAssetHooks.h>
#include <ProductCookProcessors/ProductCookProcessors.h>
#include <TargetProfiles/TargetProfile.h>
#include <TestSupport/Environment.h>
#include <TestSupport/Test.h>
#include <stdio.h>

namespace rocks::test::created_asset_cook_tests_file {

namespace {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

// 셸과 편집기 모듈이 기본값으로 만드는 종류다(ShellAssetKinds_CreatableRows가 셸의 목록을 지킨다).
// HLOD Layer는 에디터 도구만 읽어 쿠킹 대상에서 빠지므로 만들기만 확인한다.
// Pose Retarget은 만든 뒤 rig 둘을 고르므로 뺀다. 고르기 전의 쿠킹은 오류다.
constexpr StringView CreatedTypes[] = {
    "MaterialAggregate",    "ParameterCollection",   "SubsurfaceProfile",  "SpecularProfile",
    "ToonProfile",          "RuntimeVirtualTexture", "TouchControlsAsset", "PhysicalMaterial",
    "PhysicalMaterialMask", "TerrainGrassType",      "WorldLayerAsset",    "HlodLayerAsset",
    "InputIconSet",         "RichTextStyleSheet",    "AbilityInputMap",    "AbilityKit",
    "ColorCurveAtlas",      "BlackboardData",        "TerrainLayerInfo"};
constexpr Guid NoShaderStageGuid{0x4352454154454431ull, 0x434f4f4b53544731ull};
constexpr usize PathBytes = 1024;
constexpr uint64 ProfileBytes = 1024 * 1024;

// 셰이더를 컴파일하지 않는 단계다. 형식마다 형식 이름만 든 파일을 낸다.
class NoShaderStage final : public CookArtifactStage {
public:
    CookArtifactKind Kind() const noexcept override {
        return CookArtifactKind::ShaderLibrary;
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{NoShaderStageGuid, Guid{1, 1}};
    }

    Result<void> Run(const CookArtifactRequest& request, CookArtifactSink& sink) noexcept override {
        for (const String& backend : request.profile->graphicsBackends) {
            const ShaderFormatList* const list = request.profile->shaderFormats.Find(backend);
            if (list == nullptr) {
                continue;
            }

            for (const String& format : list->formats) {
                if (auto written = Write(request, sink, format.View()); !written) {
                    return written;
                }
            }
        }

        return Result<void>::Success();
    }

private:
    static Result<void> Write(const CookArtifactRequest& request, CookArtifactSink& sink,
                              StringView format) noexcept {
        StringBuilder<64> path(*request.allocator);
        if (auto issued = sink.NewStagingPath(path); !issued) {
            return issued;
        }

        platform::File file;
        if (!file.Open(*request.files, path.View().Data(), path.View().ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        const Span<const uint8> bytes(reinterpret_cast<const uint8*>(format.Data()),
                                      format.ByteCount());
        const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.Size());
        if (!file.Close() || !written.status) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        return sink.Produce(CookArtifactOutput{CookedArtifactEngineName, format,
                                               ContentHasher::Hash(bytes), path.View()});
    }
};

// 시험이 끝나면 빼는 단계 등록이다.
class StageScope {
public:
    explicit StageScope(CookArtifactStage& stage) noexcept
        : stage_(stage), registered_(CookArtifactStages().Register(stage).IsOk()) {
    }

    ~StageScope() {
        if (registered_) {
            (void)CookArtifactStages().Unregister(stage_);
        }
    }

    StageScope(const StageScope&) = delete;
    StageScope& operator=(const StageScope&) = delete;

    bool Registered() const noexcept {
        return registered_;
    }

private:
    CookArtifactStage& stage_;
    bool registered_ = false;
};

// 저장소의 Windows 프로파일과 빈 엔진 필수 목록이 든 엔진 디렉터리다. 엔진 기본 머티리얼을
// 쿠킹하지 않게 한다.
bool PrepareEngine(Allocator& allocator, CommandScene& engine) noexcept {
    char source[PathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(source));
    if (!found) {
        return false;
    }

    StringBuilder<PathBytes> path(allocator);
    Array<uint8> bytes(allocator);
    bool existed = false;
    return path.TryAppendFormat("{}/Config/TargetProfiles/Windows.json5",
                                StringView(source, found.Value())) &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), ProfileBytes, bytes,
                         existed) &&
           existed && engine.MakeDirectory("Config") &&
           engine.MakeDirectory("Config/TargetProfiles") &&
           engine.WriteFile(
               "Config/TargetProfiles/Windows.json5",
               StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())) &&
           engine.WriteFile("Config/EngineContent.json5", "{\"requiredAssets\": []}\n");
}

Result<void> PrepareProcessors(void* state, const EditSession& session) noexcept {
    static_cast<ProductCookProcessors*>(state)->layout = &session.layout;
    return Result<void>::Success();
}

void ReleaseProcessors(void* state) noexcept {
    ReleaseProductCookTypes(*static_cast<ProductCookProcessors*>(state));
}

// 제품 타입 모듈과 hook, 처리기로 에셋 명령을 부르는 프로젝트다.
struct CreatedScene {
    CreatedScene() noexcept
        : project("created-cook"), engine("created-cook-engine"), settings(allocator),
          processors(allocator, nullptr), captured(allocator), option(allocator), stage(shaders) {
        HostSettingsOptions options;
        options.modules = &test::ProcessModules();
        ready =
            project.ready && engine.ready && stage.Registered() &&
            PrepareEngine(allocator, engine) && project.MakeDirectory("Config") &&
            project.WriteFile("Config/CookSettings.json5", "{\"alwaysCook\": [\"/Game/\"]}\n") &&
            settings.Initialize(options) && settings.CompleteStartup() &&
            option.TryAppendFormat("--project={}", project.root.Root());
        processors.settings = &settings.Context();
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeHooks.registerHooks = &RegisterProductTypeHooks;
        context.cookProcessors = {&RegisterProductCookProcessors, &processors, &PrepareProcessors,
                                  &ReleaseProcessors};
        context.engineDirectory = engine.root.Root();
    }

    bool Call(Result<int32> (*command)(void*, Span<const StringView>, CommandletOutput&),
              Span<const StringView> args) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        auto ran = command(&context, args, output);
        const bool passed = ran && ran.Value() == 0;
        if (!passed) {
            printf("%.*s", static_cast<int>(captured.error.ByteCount()), captured.error.Data());
        }

        return passed;
    }

    bool New(StringView type) noexcept {
        StringBuilder<PathBytes> path(allocator);
        if (!path.TryAppendFormat("/Game/Created/{}", type)) {
            return false;
        }

        const StringView args[] = {type, path.View(), option.View()};
        return Call(&RunAssetNewCommand, args);
    }

    bool Cook() noexcept {
        const StringView args[] = {"--profile=Windows", option.View()};
        return Call(&RunAssetCookCommand, args);
    }

    SystemAllocator allocator;
    CommandScene project;
    CommandScene engine;
    HostSettings settings;
    ProductCookProcessors processors;
    AssetCommandContext context;
    Captured captured;
    StringBuilder<PathBytes> option;
    NoShaderStage shaders;
    StageScope stage;
    bool ready = false;
};

} // namespace

// 모두 한 프로젝트에 만들고 한 번 쿠킹한다. 실패하면 쿠킹 명령의 진단 줄이 어느 에셋인지 말한다.
TEST(CreatedAssets_DefaultsCookWithProductProcessors) {
    CreatedScene scene;
    REQUIRE(scene.ready);
    for (const StringView type : CreatedTypes) {
        const bool created = scene.New(type);
        if (!created) {
            printf("  could not create a %.*s\n", static_cast<int>(type.ByteCount()), type.Data());
        }

        CHECK(created);
    }

    CHECK(scene.Cook());
    CHECK(scene.project.Exists("Saved/Cooked/Windows/CookedManifest.rman"));
}

} // namespace rocks::test::created_asset_cook_tests_file
