#include "CommandletHost.h"
#include <AssetCommandlets/AssetAliasCommandlet.h>
#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetCommandlets/AssetCookCommandlet.h>
#include <AssetCommandlets/AssetEditCommandlet.h>
#include <AssetCommandlets/AssetIndexCommandlet.h>
#include <AssetCommandlets/ClassDefaultsCommandlet.h>
#include <AssetCommandlets/LevelDataCommandlet.h>
#include <AssetDatabase/AssetImporterSetRegistry.h>
#include <AssetNugget/SharedShaderNuggets.h>
#include "ContentSignCommandlet.h"
#include "ScriptModuleCommandlet.h"
#include "LogCommandlet.h"
#include "CommandletCookProcessors.h"
#include "CommandletCookScripts.h"
#include <ProductAssetHooks/ProductAssetHooks.h>
#include <ProductAssetImporters/ProductImporterSet.h>
#include <Config/ConfigDump.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <DialogueTools/DialogueScriptCommandlets.h>
#include <HostConfig/HostSettings.h>
#include <IgnisCommandlets/BakeLightingCommandlet.h>
#include <Launch/Application.h>
#include <LevelMeshBatchingCommandlets/LevelMeshBatchCommandlet.h>
#include <LocalizationTools/TextAcceptCommandlet.h>
#include <LocalizationTools/TextCheckCommandlet.h>
#include <LocalizationTools/TextCookCommandlet.h>
#include <LocalizationTools/TextExportCommandlet.h>
#include <LocalizationTools/TextImportCommandlet.h>
#include <LocalizationTools/TextStatusCommandlet.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <ModuleLoader/ModuleLoader.h>
#include <NetCommandlets/NetQueryCommandlet.h>
#include <NetCommandlets/NetReportCommandlet.h>
#include <NodeGraphTools/GraphCommandlets.h>
#include <Platform/File.h>
#include <PlumeCommandlets/PlumeRefreshStaticValuesCommandlet.h>
#include <PoseRetargetCommandlets/ClipRetargetCommandlet.h>
#include <ShaderCompiler/ModuleShaderCookRegistrySource.h>
#include <ShaderCompiler/ShaderCompileCommandlet.h>
#include <TraceAnalysis/TraceModel.h>
#include <TextLayoutBackend/BakeFontGlyphs.h>
#include <TextLayoutBackend/InspectFontFile.h>
#include <TextureTools/TextureCook.h>
#include <TextureTools/TextureImport.h>
#include <TraceAnalysis/TraceReport.h>
#include <UiAssetTools/UiValidateCommandlet.h>
#include <UiConversationSampleTools/ConversationSampleContentCommandlet.h>
#include <UiInventorySampleTools/InventorySampleContentCommandlet.h>
#include <UiSampleContent/EngineFontContentCommandlet.h>
#include <UiSampleContent/GalleryContentCommandlet.h>
#include <UiSampleContent/UiSampleContentCommandlet.h>
#include <UnrealExchange/ExchangeCommand.h>
#include <UnrealExchange/ExchangeServiceKind.h>
#include <UnrealExchange/UnrealExchangeImporterSet.h>

#include <stdio.h>

namespace rocks::commandlet_host {
namespace {

constexpr LogCategory LogCommandletHost{"Commandlet.Host"};

// Unreal 교환 플러그인 모듈 이름이다(호스트가 시작해 옵션 타입을 등록한다).
constexpr StringView UnrealExchangeModuleName = "UnrealExchange";

// 프로젝트를 열지 않는 명령(엔진 콘텐츠로 가져오기)도 쓰는 임포터 플러그인 모듈이다. Startup에서
// 자기 임포터 묶음을 AssetImporterSetRegistry에 올린다.
constexpr StringView ImporterPluginModules[] = {"GltfImporter", "UsdImporter"};

// 명령 호스트의 임포터 칸은 하나라서(AssetCommandContext::importers) 임포터를 한 묶음으로 등록한다:
// 제품 임포터 묶음(ProductAssetImporters — 에디터 셸과 같은 묶음, Docs/Design/RocksStrata 23장
// STD50) → 시작한 플러그인이 올린 묶음(Docs/Design/BuildTargets 3.13절 BD53) → Unreal 교환 A2f
// 임포터(텍스처 다섯·정적 메시 — Docs/Design/UnrealExchange 10.6절 9번, 5.5절 10번 — 일반
// asset-reimport도 교환 에셋을 다시 임포트한다). 교환 임포터는 플러그인이고 옵션 타입이
// UnrealExchange 모듈에 있어 그 모듈이 시작했을 때만 건다.
struct HostImporters {
    ModuleLoader* modules = nullptr;
    ProductImporterSet product;
    UnrealExchangeImporterSet unrealImporters;
    bool unrealExchange = false;

    // 임포터 플러그인 모듈을 시작한다. 시작하지 못한 모듈의 임포터만 빠진다(까닭은 Warning).
    void StartPlugins(ModuleLoader& loader) noexcept {
        modules = &loader;
        for (const StringView name : ImporterPluginModules) {
            if (const ModuleLoadReport loaded = loader.Load(name); !loaded.IsOk()) {
                Log::Warning(LogCommandletHost,
                             "The importer module {Module} could not start: {Message}", name,
                             StringView(loaded.message));
            }
        }

        unrealExchange = loader.Load(UnrealExchangeModuleName).IsOk();
    }
};

Result<void> RegisterHostImporters(void* state, AssetImporterTable& table,
                                   Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto& importers = *static_cast<HostImporters*>(state);
    importers.product.font.SetInspector(&text::InspectFontFile);
    importers.product.prebakedFont.SetBaker(&text::BakeFontGlyphs);
    if (auto product = RegisterProductImporters(&importers.product, table, tokens); !product) {
        return product;
    }

    const auto* plugins = importers.modules != nullptr
                              ? importers.modules->Services().Find<AssetImporterSetRegistry>()
                              : nullptr;
    if (plugins != nullptr) {
        if (auto registered = plugins->RegisterAll(table, tokens); !registered) {
            return registered;
        }
    }

    return importers.unrealExchange
               ? RegisterUnrealExchangeImporters(&importers.unrealImporters, table, tokens)
               : Result<void>::Success();
}

Result<int32> CoreCheck(void*, Span<const StringView> args, CommandletOutput& output) noexcept {
    if (args.Size() != 0) {
        auto written = output.write(output.context, CommandletStream::Error,
                                    "core-check accepts no arguments.\n");
        return written ? Result<int32>::Success(2) : Result<int32>::Failure(written.Error());
    }
    SystemAllocator allocator;
    auto allocation = allocator.Allocate(64, 16, 0x434d444cu);
    if (!allocation) {
        return Result<int32>::Failure(allocation.Error());
    }
    auto released = allocator.Deallocate(allocation.Value());
    if (!released || allocator.Stats().liveAllocations != 0) {
        return Result<int32>::Failure(released ? ErrorCode::DependencyFailed : released.Error());
    }
    auto written = output.write(output.context, CommandletStream::Output,
                                "Core allocation and release: PASS\n");
    return written ? Result<int32>::Success(0) : Result<int32>::Failure(written.Error());
}

Result<int32> WriteText(CommandletOutput& output, CommandletStream stream,
                        StringView text) noexcept {
    auto written = output.write(output.context, stream, text);
    return written ? Result<int32>::Success(stream == CommandletStream::Error ? 1 : 0)
                   : Result<int32>::Failure(written.Error());
}

// 파일 오류를 원본 코드(FileCode·OS 오류)와 함께 알리고 1을 돌려준다.
Result<int32> FileFailure(CommandletOutput& output, const char* action, StringView path,
                          platform::FileStatus status) noexcept {
    char text[256];
    const int length = snprintf(text, sizeof(text),
                                "trace-report: cannot %s '%.*s' (file code %d, native error %u)\n",
                                action, static_cast<int>(path.ByteCount()), path.Data(),
                                static_cast<int>(status.code), status.nativeError);
    return WriteText(output, CommandletStream::Error,
                     StringView(text, length > 0 ? static_cast<usize>(length) : 0));
}

// trace-report <input.rtrace> [<output.json>]: trace 파일의 결정적 JSON report(TraceAnalysis)를
// 쓴다. 출력 경로가 없으면 표준 출력으로 낸다. 사용법 오류 2, 파일·분석 오류 1, 성공 0이다. 문맥은
// 실행 진입점이 넘긴 범용 할당자다(파일 전체와 분석 모델이 거기서 나온다).
Result<int32> TraceReport(void* context, Span<const StringView> args,
                          CommandletOutput& output) noexcept {
    if (args.Size() != 1 && args.Size() != 2) {
        auto written = output.write(output.context, CommandletStream::Error,
                                    "usage: trace-report <input.rtrace> [<output.json>]\n");
        return written ? Result<int32>::Success(2) : Result<int32>::Failure(written.Error());
    }

    // 경로는 NUL로 끝나야 하므로 복사한다(인수 view는 NUL 종료를 보장하지 않는다).
    char input[CommandletRegistry::MaxArgumentBytes + 1] = {};
    platform::MemoryCopy(input, args[0].Data(), args[0].ByteCount());
    Allocator& allocator = *static_cast<Allocator*>(context);
    Array<uint8> bytes(allocator);
    {
        platform::File file;
        if (const platform::FileStatus opened =
                file.Open(input, platform::FileOpenMode::ReadExisting);
            !opened) {
            return FileFailure(output, "open", args[0], opened);
        }

        uint64 size = 0;
        if (const platform::FileStatus sized = file.Size(size); !sized) {
            return FileFailure(output, "size", args[0], sized);
        }

        if (!bytes.TryResize(static_cast<usize>(size))) {
            return Result<int32>::Failure(ErrorCode::OutOfMemory);
        }

        const platform::FileTransfer read = file.ReadExact(bytes.Data(), bytes.Size());
        if (!read.status) {
            return FileFailure(output, "read", args[0], read.status);
        }

        if (const platform::FileStatus closed = file.Close(); !closed) {
            return FileFailure(output, "close", args[0], closed);
        }
    }

    Array<uint8> json(allocator);
    {
        TraceModel model(allocator);
        if (const auto built = model.Build(bytes.View()); !built) {
            char text[160];
            const int length =
                snprintf(text, sizeof(text), "trace-report: '%.*s' is not a trace file (%s)\n",
                         static_cast<int>(args[0].ByteCount()), args[0].Data(),
                         ErrorCodeName(built.Error()));
            return WriteText(output, CommandletStream::Error,
                             StringView(text, length > 0 ? static_cast<usize>(length) : 0));
        }

        if (const auto written = WriteTraceReportJson(model, json); !written) {
            return Result<int32>::Failure(written.Error());
        }
    }

    const StringView text(reinterpret_cast<const char*>(json.Data()), json.Size());
    if (args.Size() == 1) {
        return WriteText(output, CommandletStream::Output, text);
    }

    char path[CommandletRegistry::MaxArgumentBytes + 1] = {};
    platform::MemoryCopy(path, args[1].Data(), args[1].ByteCount());
    platform::File file;
    if (const platform::FileStatus opened = file.Open(path, platform::FileOpenMode::CreateAlways);
        !opened) {
        return FileFailure(output, "create", args[1], opened);
    }

    if (const platform::FileTransfer written = file.WriteAll(json.Data(), json.Size());
        !written.status) {
        return FileFailure(output, "write", args[1], written.status);
    }

    if (const platform::FileStatus closed = file.Close(); !closed) {
        return FileFailure(output, "close", args[1], closed);
    }

    return Result<int32>::Success(0);
}

// config-dump가 보는 설정 문맥이다. 엔진 호스트와 같은 부트(HostSettings — log.*·trace.*·
// TracePresets 등록 → 엔진 층 파일 → CompleteStartup)를 거친다. 실행 파일 위에 Engine/Config가
// 없으면 엔진 층 파일 없이 코드 기본값이다. 실패는 HostSettings가 기록했다(config-dump만 빠진다).
// 모듈 설정 등록은 프로세스 로더(modules — Launch 소유)의 표를 쓴다.
bool BootSettings(HostSettings& settings, ModuleLoader& modules) noexcept {
    char engineDir[4096] = {};
    HostSettingsOptions options;
    options.modules = &modules;
    if (auto found = FindEngineDirectory(Span<char>(engineDir)); found) {
        options.engineDir = StringView(engineDir, found.Value());
    }

    return settings.Initialize(options).IsOk() && settings.LoadFiles().IsOk() &&
           settings.CompleteStartup().IsOk();
}

// 셰이더 라이브러리 단계를 등록하는 모듈이다(Docs/Design/BuildTargets 3.10절 4항).
constexpr char ShaderCookStageModule[] = "ShaderCompiler";
// 머티리얼 셰이더 묶음 원천을 등록하는 모듈이다(MaterialSystem 12.8절 MS3d4).
constexpr char MaterialCookModule[] = "MaterialCook";

// asset-cook 앞에 ShaderCompiler 모듈을 시작해 모듈 수명 객체가 셰이더 라이브러리 비에셋 산출물
// 단계를 등록하게 한다(ShaderSystem 16.1절 SSD44). 모듈을 시작하지 못하면 명령은 그대로 돌고
// 셰이더 있는 프로필은 쿠커가 UnsupportedCapability로 게시하지 않는다(AssetSystem 10.3절 3항).
struct CookCommandContext {
    AssetCommandContext* asset = nullptr;
    ModuleLoader* modules = nullptr;
    HostImporters* importers = nullptr;
};

// 셰이더 타입 등록부를 스스로 먼저 올리는 명령이다.
constexpr StringView AssetCookCommandName = "asset-cook";

Result<int32> RunCookWithShaderStage(void* context, Span<const StringView> args,
                                     CommandletOutput& output) noexcept {
    auto* cook = static_cast<CookCommandContext*>(context);
    // 셰이더 타입 등록부를 어느 모듈보다 먼저 올린다. 셰이더 타입 모듈(RenderBase·UiRender 등)은
    // Startup에서만 등록부에 들어가는데, 쿠킹의 에셋 타입 세션이 에셋 타입 모듈(UiWorld 등)의 의존
    // 폐포로 그 모듈을 먼저 시작하면 등록부가 없어 빠진다 — 그 쿠킹 라이브러리는 실행 파일과 타입
    // 집합이 달라 TypeSetMismatch로 열리지 않는다(Docs/Design/UiToolkit/51-Ut5Completion/
    // 51.07-Ug3Design.ko.md UG3c4c, BuildTargets 3.10절 4항). 쿠킹 단계의 등록부 원천은 이미 올린
    // 고정 등록부를 그대로 쓴다.
    shader::ModuleShaderCookRegistrySource shaderTypes(*cook->asset->allocator, *cook->modules);
    if (auto acquired = shaderTypes.Acquire(); !acquired) {
        StringBuilder<LineBytes> line(*cook->asset->allocator);
        (void)line.TryAppendFormat("asset-cook: error: the shader type registry could not start "
                                   "({}): {}\n",
                                   ErrorCodeName(acquired.Error()), shaderTypes.Problem());
        (void)output.write(output.context, CommandletStream::Error, line.View());
        return Result<int32>::Success(1);
    }

    // 교환 임포터 모듈은 메시 도구를 거쳐 RenderBase에 의존하므로 등록부 뒤에 시작한다(Run 참고).
    cook->importers->StartPlugins(*cook->modules);
    if (const ModuleLoadReport loaded = cook->modules->Load(ShaderCookStageModule);
        !loaded.IsOk()) {
        (void)output.write(output.context, CommandletStream::Error,
                           "asset-cook: warning: the shader library cook stage module did not "
                           "start\n");
    }

    // 머티리얼 셰이더 묶음 원천이 없으면 머티리얼 셰이더가 라이브러리에 들어가지 않으므로 명령을
    // 멈춘다(조용히 빠진 라이브러리를 게시하지 않게).
    if (const ModuleLoadReport loaded = cook->modules->Load(MaterialCookModule); !loaded.IsOk()) {
        (void)output.write(output.context, CommandletStream::Error,
                           "asset-cook: error: the material cook module did not start\n");
        return Result<int32>::Success(1);
    }

    return RunAssetCookCommand(cook->asset, args, output);
}

} // namespace

// 명령을 등록하고 실행한다. 명령의 Log 호출은 Launch가 설치한 도구 로그로 간다(명령이 로그를
// 남기지 않으면 출력은 그대로다). 설정 문맥과 명령의 작업 메모리는 allocator(실행 진입점의 범용
// 할당자)에서 나온다 — core-check만 자기 SystemAllocator를 만든다(그 명령이 점검하는 대상이다).
int Run(Span<const StringView> rawArgs, CommandletOutput output, Allocator& allocator,
        ModuleLoader& modules) noexcept {
    // 공통 옵션 `--engine-dir=<경로>`는 어느 자리에 있어도 명령보다 먼저 프로세스 전역 엔진
    // 디렉터리 재정의로 건다(Docs/Design/AssetSystem 4.7절 1 — 설정 부팅·셰이더·콘텐츠가 모두 같은
    // 엔진을 본다). 명령에는 넘기지 않는다.
    constexpr StringView EngineDirectoryOption = "--engine-dir=";
    Array<StringView> filtered(allocator);
    if (!filtered.TryReserve(rawArgs.Size())) {
        if (output.write) {
            (void)output.write(output.context, CommandletStream::Error,
                               "out of memory while reading the command line\n");
        }

        return 1;
    }

    for (const StringView arg : rawArgs) {
        if (!arg.StartsWith(EngineDirectoryOption)) {
            (void)filtered.TryPushBack(arg);
            continue;
        }

        const StringView directory = arg.SliceBytes(
            EngineDirectoryOption.ByteCount(), arg.ByteCount() - EngineDirectoryOption.ByteCount());
        if (directory.IsEmpty() || !SetEngineDirectoryOverride(directory)) {
            if (output.write) {
                char message[96] = {};
                const int written =
                    snprintf(message, sizeof(message),
                             "--engine-dir needs a directory path of at most %zu bytes\n",
                             static_cast<size_t>(MaxEngineDirectoryOverrideBytes));
                (void)output.write(
                    output.context, CommandletStream::Error,
                    StringView(message, written > 0 ? static_cast<usize>(written) : 0));
            }

            return 2;
        }
    }

    // 여러 worktree가 함께 쓰는 셰이더 폴더다(Docs/Design/AssetSystem 9.2.2절). 캐시를 여는
    // 명령보다 먼저 정한다.
    String sharedShaderProblem(allocator);
    if (!ApplySharedShaderNuggetVariable(sharedShaderProblem)) {
        StringBuilder<512> line(allocator);
        (void)line.TryAppendFormat("InvalidSetting: {}\n", sharedShaderProblem.View());
        if (output.write) {
            (void)output.write(output.context, CommandletStream::Error, line.View());
        }

        return 2;
    }

    const Span<const StringView> args = filtered.View();
    HostSettings settings(allocator);
    AssetCommandContext assetContext{&allocator, &modules};
    // 제품 임포터(텍스처·사운드)·예약 인자 번역기다(Docs/Design/AssetSystem 12.12절, AudioSystem
    // 3.36.3절 — 임포터 묶음은 명령보다 오래 산다. 번역기는 예약 인자 없는 사운드 원본을 그대로
    // 통과시킨다).
    HostImporters productImporters;
    // 교환 임포터의 옵션 타입(UnrealExchangeImportOptions)은 UnrealExchange 모듈 타입이다 — 세션
    // 타입 등록기가 붙을 때 시작한 모듈의 타입을 등록하므로 먼저 시작한다(실패하면 교환 임포터만
    // 빠진다). asset-cook은 셰이더 타입 등록부보다 먼저 셰이더 타입 모듈이 시작되면 그 타입이 쿠킹
    // 라이브러리에서 빠지므로 여기서 시작하지 않고 RunCookWithShaderStage가 등록부 뒤에 시작한다.
    if (args.IsEmpty() || args[0] != AssetCookCommandName) {
        productImporters.StartPlugins(modules);
    }

    assetContext.importers = {&RegisterHostImporters, &productImporters};
    // 타입 hook은 텍스처(설정 정규화·원본 재구성), 애니메이션(Build 의존 — MeshAnimationAssets
    // 7.6.1절 2), 색 커브 atlas(굽기·Build 의존·정규화 — CurveAssets 4.3절)다(사운드는 hook이
    // 없다).
    assetContext.typeHooks = {&RegisterProductTypeHooks, nullptr};
    assetContext.importTranslator = {&TranslateTextureImportArguments, nullptr};
    // 쿠킹 처리기다(텍스처 12.14절, 정적·스킨 메시·애니메이션 클립 — MeshAnimationAssets 13.1절 1).
    CommandletCookProcessors cookProcessors(allocator);
    assetContext.cookProcessors = {&RegisterCommandletCookProcessors, &cookProcessors,
                                   &PrepareCommandletCookProcessors, &ReleaseCommandletCookTypes};
    // Sparks 레벨 쿠킹 준비다(`--sparks-program` — ScriptRuntime 38-EI6f3b.ko.md 32.129절
    // b2-D10: 레벨 binder·클래스 키 공급).
    CommandletCookScripts cookScripts(allocator, cookProcessors);
    assetContext.cookScripts = {&BeginCommandletCookScripts, &EndCommandletCookScripts,
                                &cookScripts};
    // 종류별 임포터다(Docs/Design/UnrealExchange 10.5절 7번 — 텍스처 10.6절·4.6절).
    ExchangeServiceKind exchangeServices;
    UnrealExchangeCommandContext unrealContext{&assetContext, {}};
    if (productImporters.unrealExchange) {
        unrealContext.kinds = {&RegisterExchangeServiceKinds, &exchangeServices};
    }
    const bool settingsReady = BootSettings(settings, modules);
    // asset-cook이 쿠킹 프로젝트 층을 넣고 처리기가 그 값을 읽는다(PhysicsModule 7.1.30절 PH6e3c).
    if (settingsReady) {
        assetContext.settings = &settings.Context();
        cookProcessors.processors.settings = &settings.Context();
    }
    // 노드 그래프 명령 문맥은 registry보다 먼저 만들어 오래 산다(헤더 계약).
    nodegraph::GraphCommandletContext graphContext;
    graphContext.allocator = &allocator;
    // 셰이더 명령 문맥(엔진 폴더·워커는 실행 파일 기준으로 찾는다)이다.
    shader::ShaderCompileCommandContext shaderContext;
    shaderContext.allocator = &allocator;
    CommandletRegistry registry;
    auto registered = registry.Register(
        {"core-check", "Check the Core allocator lifecycle.", &CoreCheck, nullptr});
    if (!registered) {
        return 1;
    }
    registered =
        registry.Register({"trace-report", "Write a deterministic JSON report of a .rtrace file.",
                           &TraceReport, &allocator});
    if (!registered) {
        return 1;
    }
    registered = registry.Register(
        {"net-report", "Summarize a network packet capture (.rnetcap): traffic, loss, RTT, frames.",
         &net::RunNetReportCommand, nullptr});
    if (!registered) {
        return 1;
    }
    registered = registry.Register(
        {"net-query", "Ask a game server for its status, or find servers on the LAN (--lan).",
         &net::RunNetQueryCommand, nullptr});
    if (!registered) {
        return 1;
    }
    registered = registry.Register(
        {"log", "Log file tools: keygen, decode, seal. Never commit or cook the private key.",
         &RunLogCommand, &allocator});
    if (!registered) {
        return 1;
    }
    registered = registry.Register(
        {"content-sign",
         "Content and Sparks module signing: keygen, sign, verify, sign-module, verify-module. "
         "Never commit or cook the key file.",
         &RunContentSignCommand, &allocator});
    if (!registered) {
        return 1;
    }
    registered = registry.Register(
        {"script-module", "Pack a Sparks package as an external module, or list one: pack, info.",
         &RunScriptModuleCommand, &allocator});
    if (!registered) {
        return 1;
    }
    registered = registry.Register({"asset-list", "List the editor packages of the project.",
                                    &RunAssetListCommand, &assetContext});
    if (!registered) {
        return 1;
    }
    registered = registry.Register(
        {"asset-new", "Create an editor package and save it.", &RunAssetNewCommand, &assetContext});
    if (!registered) {
        return 1;
    }
    registered =
        registry.Register({"asset-set", "Assign properties of an editor package and save it.",
                           &RunAssetSetCommand, &assetContext});
    if (!registered) {
        return 1;
    }
    registered = registry.Register({"asset-info", "Print the properties of an editor package.",
                                    &RunAssetInfoCommand, &assetContext});
    if (!registered) {
        return 1;
    }
    registered =
        registry.Register({"asset-move", "Move or rename an editor package or a directory of them.",
                           &RunAssetMoveCommand, &assetContext});
    if (!registered) {
        return 1;
    }
    registered =
        registry.Register({"asset-delete", "Delete an editor package that nothing references.",
                           &RunAssetDeleteCommand, &assetContext});
    if (!registered) {
        return 1;
    }
    registered = registry.Register(
        {"asset-duplicate", "Save a copy of an editor package under a new path and AssetId.",
         &RunAssetDuplicateCommand, &assetContext});
    if (!registered) {
        return 1;
    }
    registered = registry.Register({"level-data-drop",
                                    "Drop component data rows of a level package and save it.",
                                    &RunLevelDataDropCommand, &assetContext});
    if (!registered) {
        return 1;
    }
    registered =
        registry.Register({"ui-sample-content", "Write the Sandbox HUD widget asset and save it.",
                           &RunUiSampleContentCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({UiGalleryContentCommandName,
                                    "Write the font sample assets of the UiDemo gallery.",
                                    &RunUiGalleryContentCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({EngineFontContentCommandName,
                                    "Write the default font assets of the engine.",
                                    &RunEngineFontContentCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({inventory_sample::InventoryContentCommandName,
                                    "Write the inventory sample screen assets and save them.",
                                    &inventory_sample::RunInventoryContentCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered =
        registry.Register({conversation_sample::ConversationContentCommandName,
                           "Write the dialogue and chat sample assets and save them.",
                           &conversation_sample::RunConversationContentCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered =
        registry.Register({"validate", "Check widget assets with the compile rules (--ui).",
                           &RunUiValidateCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({DialogueScriptExportName,
                                    "Write the dialogue recording script of a culture as CSV.",
                                    &RunDialogueScriptExportCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({DialogueScriptImportName,
                                    "Import recorded dialogue files as sound clips of the lines.",
                                    &RunDialogueScriptImportCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({"asset-orphans-delete", "Delete an orphaned import output.",
                                    &RunAssetOrphansDeleteCommand, &assetContext});
    if (!registered) {
        return 1;
    }
    registered = registry.Register({"asset-reimport",
                                    "Import the recorded sources of an asset again in place.",
                                    &RunAssetReimportCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({"asset-import", "Import a source file into a new asset.",
                                    &RunAssetImportCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    CookCommandContext cookContext{&assetContext, &modules, &productImporters};
    registered = registry.Register({"asset-cook", "Cook the project for a target profile.",
                                    &RunCookWithShaderStage, &cookContext});
    if (!registered) {
        return 1;
    }

    BakeLightingCommandContext bakeContext;
    bakeContext.assets = &assetContext;
    // Main이 이 명령에만 Ctrl-C 처리를 켠다.
    bakeContext.progress.terminationRequested = [](void*) noexcept {
        return launch::IsTerminationRequested();
    };
    registered = registry.Register({BakeLightingName, "Bake the static lighting of levels.",
                                    &RunBakeLightingCommand, &bakeContext});
    if (!registered) {
        return 1;
    }

    registered =
        registry.Register({LevelMeshBatchName, "Batch the static meshes of a level into a prefab.",
                           &RunLevelMeshBatchCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({ClipRetargetName, "Make animation clips for another mesh.",
                                    &RunClipRetargetCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register(
        {PlumeRefreshStaticValuesName,
         "Refresh the saved static renderer values of particle systems from their compile.",
         &RunPlumeRefreshStaticValuesCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({"asset-load-cooked",
                                    "Load one cooked asset from the cooked manifest to check it.",
                                    &RunAssetLoadCookedCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({"nugget-gc", "Collect unused asset nuggets of the project.",
                                    &RunNuggetGcCommand, &assetContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({"shader-compile", "Compile shaders through the shader workers.",
                                    &shader::RunShaderCompileCommand, &shaderContext});
    if (!registered) {
        return 1;
    }

    registered =
        registry.Register({AssetImportUnrealName, "Import an Unreal exchange bundle as assets.",
                           &RunAssetImportUnrealCommand, &unrealContext});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({"asset-fix-duplicate-id",
                                    "Give a package a new AssetId when another file has its id.",
                                    &RunAssetFixDuplicateIdCommand, &assetContext});
    if (!registered) {
        return 1;
    }
    registered = registry.Register(
        {"asset-index-rebuild",
         "Rescan the project without the index cache, clean temporary files and rewrite the cache.",
         &RunAssetIndexRebuildCommand, &allocator});
    if (!registered) {
        return 1;
    }
    registered = registry.Register({"asset-index-verify",
                                    "Check the editor packages of the project and report problems.",
                                    &RunAssetIndexVerifyCommand, &allocator});
    if (!registered) {
        return 1;
    }
    registered = registry.Register({"asset-orphans-list", "List the orphaned import outputs.",
                                    &RunAssetOrphansListCommand, &allocator});
    if (!registered) {
        return 1;
    }
    registered = registry.Register({"asset-alias-list", "List the path aliases of the project.",
                                    &RunAssetAliasListCommand, &allocator});
    if (!registered) {
        return 1;
    }
    registered = registry.Register({"asset-alias-remove", "Remove a path alias of the project.",
                                    &RunAssetAliasRemoveCommand, &allocator});
    if (!registered) {
        return 1;
    }
    registered = registry.Register(
        {"class-defaults-dump", "Print the class default fingerprints of the registered classes.",
         &RunClassDefaultsDumpCommand, &assetContext});
    if (!registered) {
        return 1;
    }
    registered = registry.Register(
        {"asset-alias-prune", "Remove the expired path aliases that no config file still names.",
         &RunAssetAliasPruneCommand, &allocator});
    if (!registered) {
        return 1;
    }
    registered = registry.Register({"text-sync",
                                    "Synchronize the translation files with the Loc calls in code.",
                                    &RunTextSyncCommand, nullptr});
    if (!registered) {
        return 1;
    }

    registered =
        registry.Register({"text-check", "Check the translation files and the code texts (for CI).",
                           &RunTextCheckCommand, nullptr});
    if (!registered) {
        return 1;
    }

    registered =
        registry.Register({"text-accept", "Accept hand-edited translations after checking them.",
                           &RunTextAcceptCommand, nullptr});
    if (!registered) {
        return 1;
    }

    registered =
        registry.Register({"text-status", "Report translation progress per culture and area.",
                           &RunTextStatusCommand, nullptr});
    if (!registered) {
        return 1;
    }

    registered = registry.Register({"text-cook", "Cook the translation files into binary catalogs.",
                                    &RunTextCookCommand, nullptr});
    if (!registered) {
        return 1;
    }

    registered =
        registry.Register({"text-export", "Export one culture for translators (PO or CSV).",
                           &RunTextExportCommand, nullptr});
    if (!registered) {
        return 1;
    }

    registered =
        registry.Register({"text-import", "Import translations from a translator file (PO or CSV).",
                           &RunTextImportCommand, nullptr});
    if (!registered) {
        return 1;
    }

    // 노드 그래프 명령이다. 등록된 도메인은 아직 없다(도메인 모듈이 생기면 setup hook을 준다).
    registered = nodegraph::RegisterGraphCommandlets(registry, graphContext);
    if (!registered) {
        return 1;
    }

    if (settingsReady) {
        registered = config::RegisterConfigDumpCommandlet(registry, settings.Context());
        if (!registered) {
            return 1;
        }
    }
    auto result = registry.Run(args, output);
    if (!result) {
        if (output.write) {
            // 진단 출력도 실패할 수 있다. 복구할 수 없으면 실패 코드를 그대로 반환한다.
            (void)output.write(output.context, CommandletStream::Error,
                               "Commandlet execution or output failed.\n");
        }
        return 1;
    }
    return static_cast<int>(result.Value());
}

} // namespace rocks::commandlet_host
