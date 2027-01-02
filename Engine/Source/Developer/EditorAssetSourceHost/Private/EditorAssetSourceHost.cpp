#include "EditorAssetSourceHostInternal.h"
#include "EditorSourceScripts.h"

#include <AssetCooker/CookConfig.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetTypeHookSetRegistry.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetNugget/NuggetFileSystemBackend.h>
#include <AssetRuntime/AssetPrepareService.h>
#include <Core/Text/String.h>
#include <EditorAssetSource/EditorAssetSource.h>
#include <EditorAssetSource/EditorAssetSourceService.h>
#include <EditorAssetSourceHost/EditorAssetSourceHost.h>
#include <MaterialCook/EditorSourceMaterialBundles.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <Platform/Thread.h>
#include <ProductAssetHooks/ProductAssetHooks.h>
#include <ProductCookProcessors/ProductCookProcessors.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ScriptGame/ScriptBridgeCatalog.h>
#include <Task/WorkerScheduler.h>
#include <TargetProfiles/TargetProfile.h>

// 에디터 에셋 원천 호스트 구현이다(Docs/Design/RocksStrata 39.3절 2).
namespace rocks {

namespace {

// Start 단계 이름이다(Error 로그 — 39.3절 2 "Start 순서").
constexpr StringView HostStageArguments = "arguments";
constexpr StringView HostStageCookerModule = "cooker module";
constexpr StringView HostStageConfiguration = "configuration";
constexpr StringView HostStageTypes = "types";
constexpr StringView HostStageNuggetCache = "nugget cache";
constexpr StringView HostStageTypeHooks = "type hooks";
constexpr StringView HostStageCookProcessors = "cook processors";
constexpr StringView HostStageScripts = "scripts";
constexpr StringView HostStageSource = "source";
constexpr StringView HostStageMaterialBundles = "material bundles";
constexpr StringView HostStageService = "service";

// 쿠커 타입(TargetProfile·CookSettings·EngineContentSettings)을 가진 모듈이다.
constexpr StringView HostCookerModule = "AssetCooker";
// 엔진 디렉터리 아래 설정 디렉터리다.
constexpr StringView HostEngineConfigSuffix = "/Config";
// worker 수에서 뺄 논리 프로세서 수다(UI·렌더 lane 몫).
constexpr uint32 HostReservedProcessors = 2;
// 너겟 캐시 종료의 Put drain 기한이다(asset-cook과 같다).
constexpr uint32 HostNuggetDrainMilliseconds = 10000;
// 원천 Initialize 동안 DB 잠금 대기다(기다리지 않는다 — 쥔 쪽이 있으면 Busy).
constexpr uint32 HostLockWaitMilliseconds = 0;

Result<void> HostFailAt(StringView stage, ErrorCode error) noexcept {
    Log::Error(detail::LogEditorAssetSourceHost,
               "The editor asset source could not start at {Stage} ({Error})", stage,
               ErrorCodeName(error));
    return Result<void>::Failure(error);
}

StringView HostConfigFileName(CookConfigFile file) noexcept {
    switch (file) {
    case CookConfigFile::None:
        return "none";
    case CookConfigFile::EngineProfile:
        return "engine target profile";
    case CookConfigFile::ProjectProfile:
        return "project target profile";
    case CookConfigFile::CookSettings:
        return "cook settings";
    case CookConfigFile::EngineContent:
        return "engine content settings";
    }

    return "unknown";
}

StringView HostConfigFieldName(CookConfigField field) noexcept {
    switch (field) {
    case CookConfigField::None:
        return "none";
    case CookConfigField::File:
        return "file";
    case CookConfigField::Json:
        return "json";
    case CookConfigField::Text:
        return "text";
    case CookConfigField::Id:
        return "id";
    case CookConfigField::BulkAlignment:
        return "bulkAlignment";
    case CookConfigField::AlwaysCook:
        return "alwaysCook";
    case CookConfigField::NeverCook:
        return "neverCook";
    case CookConfigField::PrimaryAssetType:
        return "primaryAssetType";
    case CookConfigField::PrimaryAssetDirectory:
        return "primaryAssetDirectory";
    case CookConfigField::TextureLodGroup:
        return "textureLodGroups";
    case CookConfigField::GraphicsBackends:
        return "graphicsBackends";
    case CookConfigField::ShaderFormats:
        return "shaderFormats";
    case CookConfigField::AudioCook:
        return "audioCook";
    case CookConfigField::RequiredAsset:
        return "requiredAssets";
    case CookConfigField::RenderPaths:
        return "renderPaths";
    case CookConfigField::PreviewGraphicsBackends:
        return "previewGraphicsBackends";
    case CookConfigField::Cultures:
        return "cultures";
    case CookConfigField::LayeredBudget:
        return "shaderSettings layered budget";
    case CookConfigField::MeshDistanceFields:
        return "meshDistanceFields";
    case CookConfigField::MeshLodGroup:
        return "meshLodGroups";
    }

    return "unknown";
}

StringView HostNuggetFieldName(NuggetSettingsField field) noexcept {
    switch (field) {
    case NuggetSettingsField::None:
        return "none";
    case NuggetSettingsField::File:
        return "file";
    case NuggetSettingsField::Json:
        return "json";
    case NuggetSettingsField::Root:
        return "root";
    case NuggetSettingsField::UnknownKey:
        return "unknown key";
    case NuggetSettingsField::Backend:
        return "backend";
    case NuggetSettingsField::Required:
        return "required";
    case NuggetSettingsField::LocalPath:
        return "localPath";
    case NuggetSettingsField::Generation:
        return "generation";
    }

    return "unknown";
}

// 설정 읽기 실패를 Error 로그로 남긴다(실패한 파일·칸·위치와 대입 진단 — asset-cook의
// WriteConfigFailure와 같은 정보).
void HostLogConfigFailure(const CookConfigFailure& failure,
                          const reflection_text::TextDiagnostics& diagnostics,
                          ErrorCode error) noexcept {
    Log::Error(detail::LogEditorAssetSourceHost,
               "The editor asset source configuration was rejected: {File}, field {Field} "
               "(index {Index}, item {Item}, line {Line}, column {Column}) ({Error})",
               HostConfigFileName(failure.file), HostConfigFieldName(failure.field), failure.index,
               failure.item, failure.line, failure.column, ErrorCodeName(error));
    for (usize index = 0; index < diagnostics.Count(); ++index) {
        const reflection_text::TextDiagnostic item = diagnostics.Get(index);
        Log::Error(detail::LogEditorAssetSourceHost,
                   "The editor asset source configuration has {Code} at '{Path}': {Message}",
                   reflection_text::TextDiagnosticCodeName(item.code), item.path, item.message);
    }
}

CookConfigFailure HostProfileFailure(const TargetProfileFailure& failure) noexcept {
    CookConfigFailure converted;
    converted.code = failure.code;
    converted.error = failure.error;
    converted.file = ToCookConfigFile(failure.file);
    converted.field = ToCookConfigField(failure.field);
    converted.index = failure.index;
    converted.line = failure.line;
    converted.column = failure.column;
    return converted;
}

// 원천 프로필 만들기(MakeEditorSourceProfile)와 같이 미리보기 backend도 받는다.
bool HostProfileHasBackend(const TargetProfile& profile, StringView backend) noexcept {
    const Array<String>* const lists[] = {&profile.graphicsBackends,
                                          &profile.previewGraphicsBackends};
    for (const Array<String>* list : lists) {
        for (const String& name : *list) {
            if (name.View() == backend) {
                return true;
            }
        }
    }

    return false;
}

// 원천 전용 TypeRegistry와 ModuleLoader 등록기다(ScriptRuntime 54.6절 11b-D1). 이것을 쓰는 표보다
// 먼저 선언해 나중에 부순다.
struct HostTypes {
    explicit HostTypes(Allocator& allocator) noexcept
        : types(allocator), registrations(types, allocator) {
    }

    ~HostTypes() {
        if (modules != nullptr) {
            modules->DetachTypeRegistrar(registrations);
        }

        // 남은 lease가 있으면 TypeRegistry 소멸이 Fatal이다.
        (void)types.Shutdown();
    }

    HostTypes(const HostTypes&) = delete;
    HostTypes& operator=(const HostTypes&) = delete;

    // 이미 시작한 모듈의 타입을 등록하고, 뒤에 시작하는 모듈도 따라가게 한다.
    Result<void> Attach(ModuleLoader& loader) noexcept {
        const auto attached = loader.AttachTypeRegistrar(registrations);
        if (!attached.IsOk()) {
            return Result<void>::Failure(
                attached.error != ErrorCode::None ? attached.error : ErrorCode::Unsupported);
        }

        modules = &loader;
        return Result<void>::Success();
    }

    TypeRegistry types;
    ModuleTypeRegistrations registrations;
    // 붙인 loader다(붙이기 전이면 null).
    ModuleLoader* modules = nullptr;
};

} // namespace

struct EditorAssetSourceHost::Impl {
    Impl(Allocator& owner, const EditorAssetSourceHostDesc& hostDesc,
         platform::FileSystem& fileSystem) noexcept
        : allocator(owner), desc(hostDesc), files(fileSystem), engineConfig(owner),
          deviceBackend(owner), deviceFormat(owner), profile(owner), cookSettings(owner),
          engineContent(owner), diagnostics(owner), nuggets(owner, fileSystem, clock), types(owner),
          hooks(owner, types.types), hookTokens(owner), processors(owner, types.types, fallback),
          scripts(owner), scheduler(owner) {
    }

    Allocator& allocator;
    // 빌린 칸의 복사본이다(가리키는 것은 호스트보다 오래 산다 — desc 계약).
    EditorAssetSourceHostDesc desc;
    platform::FileSystem& files;
    // 엔진 설정 디렉터리·장치 backend·형식의 복사본이다(원천 설정이 view로 빌린다).
    String engineConfig;
    String deviceBackend;
    String deviceFormat;
    StringView deviceFormats[1]{};
    TargetProfile profile;
    CookSettings cookSettings;
    EngineContentSettings engineContent;
    reflection_text::TextDiagnostics diagnostics;
    NuggetSystemClock clock;
    NuggetCache nuggets;
    bool nuggetsOpened = false;
    // 원천이 쿠킹에 쓰는 타입이다(표·원천·Sparks 프로그램보다 오래 산다 — 선언 순서).
    HostTypes types;
    // 원천 전용 hook 표와 등록 토큰이다(토큰이 표보다 먼저 사라진다 — 선언 순서).
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> hookTokens;
    // 기본 등록일 때 호스트가 소유하는 제품 처리기 묶음이다(처리기 표보다 오래 산다).
    UniquePtr<ProductCookProcessors> product;
    DefaultCookProcessor fallback;
    CookProcessorTable processors;
    // Sparks 프로그램이다(scriptProgram이 비었으면 쓰지 않는다). 처리기보다 먼저, 원천보다 나중에
    // 부서진다.
    EditorSourceScripts scripts;
    EditorSourceMaterialParts materialParts{};
    WorkerScheduler scheduler;
    bool schedulerStarted = false;
    UniquePtr<EditorAssetSource> source;
    UniquePtr<EditorSourceMaterialBundles> bundles;
    EditorAssetSourceListenerToken listenerToken{};
    bool listening = false;
    UniquePtr<EditorAssetSourceService> service;
    bool serviceRegistered = false;
};

namespace {

// Start가 잡은 것을 39.3절 2 "Stop" 순서로 놓는다(Impl 파괴가 처리기 표·처리기·hook을 놓는다).
void HostRelease(EditorAssetSourceHost::Impl& impl) noexcept {
    if (impl.serviceRegistered) {
        if (!impl.desc.modules->Services().Unregister<AssetPrepareService>(*impl.service)) {
            Log::Error(detail::LogEditorAssetSourceHost,
                       "The editor asset source service was no longer registered at stop");
        }

        impl.serviceRegistered = false;
    }

    impl.service.Reset();
    if (impl.listening) {
        impl.source->RemoveListener(impl.listenerToken);
        impl.listening = false;
    }

    impl.bundles.Reset();
    impl.source.Reset();
    // 원천이 준비 스레드를 멈춘 뒤 닫는다(실패 원인은 Error로 남고 Impl 소멸이 Fatal이다).
    (void)impl.scripts.Close();
    if (impl.nuggetsOpened) {
        impl.nuggets.Shutdown(HostNuggetDrainMilliseconds);
        impl.nuggetsOpened = false;
    }

    if (impl.schedulerStarted) {
        if (auto stopped = impl.scheduler.Shutdown(); !stopped) {
            Log::Error(detail::LogEditorAssetSourceHost,
                       "The editor asset source workers did not stop ({Error})",
                       ErrorCodeName(stopped.Error()));
        }

        impl.schedulerStarted = false;
    }
}

Result<void> HostCheckArguments(const EditorAssetSourceHostDesc& desc) noexcept {
    if (desc.modules == nullptr || desc.types == nullptr || desc.names == nullptr ||
        desc.layout == nullptr || desc.index == nullptr || desc.configRegistry == nullptr ||
        desc.settings == nullptr || desc.deviceBackend.IsEmpty() ||
        desc.deviceShaderFormat.IsEmpty()) {
        Log::Error(detail::LogEditorAssetSourceHost,
                   "The editor asset source needs the module loader, the asset session, the "
                   "settings context and the device backend and format");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 엔진 전용 배치에는 원천을 만들지 않는다(STD216 — 호출자가 먼저 거른다).
    if (!desc.layout->HasMount(AssetMount::Game)) {
        Log::Error(detail::LogEditorAssetSourceHost,
                   "The editor asset source needs a project; '{Root}' has no game content",
                   desc.layout->Root());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (desc.engineConfigDirectory.IsEmpty() && desc.layout->EngineDirectory().IsEmpty()) {
        Log::Error(detail::LogEditorAssetSourceHost,
                   "The editor asset source has no engine configuration directory for '{Root}'",
                   desc.layout->Root());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (desc.shaderTypes != nullptr && desc.cookProcessors.registerProcessors != nullptr &&
        desc.cookProcessors.materialParts == nullptr) {
        Log::Error(detail::LogEditorAssetSourceHost,
                   "The editor asset source has a shader type registry but the cook processor "
                   "setup gives no material parts");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!desc.scriptProgram.IsEmpty() && desc.plugins == nullptr) {
        Log::Error(detail::LogEditorAssetSourceHost,
                   "The editor asset source has a Sparks program but no plugin list");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!desc.scriptProgram.IsEmpty() && desc.cookProcessors.registerProcessors != nullptr &&
        desc.cookProcessors.scriptClasses == nullptr) {
        Log::Error(
            detail::LogEditorAssetSourceHost,
            "The editor asset source has a Sparks program but the cook processor setup takes "
            "no script classes");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> HostCopyStrings(EditorAssetSourceHost::Impl& impl) noexcept {
    const EditorAssetSourceHostDesc& desc = impl.desc;
    if (!desc.engineConfigDirectory.IsEmpty()) {
        if (auto assigned = impl.engineConfig.TryAssign(desc.engineConfigDirectory); !assigned) {
            return assigned;
        }
    } else if (auto assigned = impl.engineConfig.TryAssign(desc.layout->EngineDirectory());
               !assigned) {
        return assigned;
    } else if (auto appended = impl.engineConfig.TryAppend(HostEngineConfigSuffix); !appended) {
        return appended;
    }

    if (auto assigned = impl.deviceBackend.TryAssign(desc.deviceBackend); !assigned) {
        return assigned;
    }

    if (auto assigned = impl.deviceFormat.TryAssign(desc.deviceShaderFormat); !assigned) {
        return assigned;
    }

    impl.deviceFormats[0] = impl.deviceFormat.View();
    return Result<void>::Success();
}

// 호스트 프로필·쿠킹 설정·엔진 콘텐츠 설정을 읽는다(asset-cook과 같은 문맥).
Result<void> HostReadConfiguration(EditorAssetSourceHost::Impl& impl) noexcept {
    const EditorAssetSourceHostDesc& desc = impl.desc;
    const CookConfigContext config{&impl.allocator,
                                   &impl.files,
                                   desc.configRegistry,
                                   desc.configAccess,
                                   desc.types,
                                   impl.engineConfig.View(),
                                   desc.layout->ConfigDirectory(),
                                   desc.layout};
    const TargetProfileContext profileContext{&impl.allocator,
                                              &impl.files,
                                              desc.configRegistry,
                                              desc.configAccess,
                                              desc.types,
                                              impl.engineConfig.View(),
                                              desc.layout->ConfigDirectory()};
    TargetProfileFailure profileFailure;
    if (auto read = ReadHostTargetProfile(profileContext, desc.platform, impl.profile,
                                          impl.diagnostics, &profileFailure);
        !read) {
        HostLogConfigFailure(HostProfileFailure(profileFailure), impl.diagnostics, read.Error());
        return read;
    }

    CookConfigFailure failure;
    if (auto read = ReadCookSettings(config, impl.cookSettings, impl.diagnostics, &failure);
        !read) {
        HostLogConfigFailure(failure, impl.diagnostics, read.Error());
        return read;
    }

    if (auto read =
            ReadEngineContentSettings(config, impl.engineContent, impl.diagnostics, &failure);
        !read) {
        HostLogConfigFailure(failure, impl.diagnostics, read.Error());
        return read;
    }

    return Result<void>::Success();
}

Result<void> HostOpenNuggets(EditorAssetSourceHost::Impl& impl) noexcept {
    const StringView root = impl.desc.layout->Root();
    NuggetSettingsFailure failure;
    auto settings = ReadNuggetCacheSettings(impl.allocator, impl.files, root, &failure);
    if (!settings) {
        Log::Error(detail::LogEditorAssetSourceHost,
                   "The nugget settings of '{Root}' were rejected: {File}, field {Field} (line "
                   "{Line}, column {Column}) ({Error})",
                   root, NuggetSettingsFile, HostNuggetFieldName(failure.field), failure.line,
                   failure.column, ErrorCodeName(settings.Error()));
        return Result<void>::Failure(settings.Error());
    }

    if (auto opened = impl.nuggets.Open(settings.Value(), root); !opened) {
        // 해석한 로컬 경로를 남긴다(asset-cook과 같은 정보 — 경로를 풀지 못하면 그 오류만).
        String resolved(impl.allocator);
        const bool pathMade =
            static_cast<bool>(ResolveNuggetLocalPath(settings.Value(), root, resolved));
        Log::Error(detail::LogEditorAssetSourceHost,
                   "The nugget cache at '{Path}' could not open for the editor asset source "
                   "({Error})",
                   pathMade ? resolved.View() : root, ErrorCodeName(opened.Error()));
        return opened;
    }

    impl.nuggetsOpened = true;
    // 열기 실패로 꺼진 캐시는 경고 뒤 계속한다(asset-cook과 같다 — 쿠킹은 캐시 없이 된다).
    if (impl.nuggets.OpenError() != ErrorCode::None) {
        Log::Warning(detail::LogEditorAssetSourceHost,
                     "The nugget cache is disabled for the editor asset source ({Error})",
                     ErrorCodeName(impl.nuggets.OpenError()));
    }

    return Result<void>::Success();
}

Result<void> HostRegisterProcessors(EditorAssetSourceHost::Impl& impl) noexcept {
    const EditorAssetSourceProcessorSetup& setup = impl.desc.cookProcessors;
    // 원천은 다층 저장을 프로젝트가 쿠킹할 때만 함께 쿠킹한다(MakeEditorSourceProfile).
    impl.processors.SetSettings(&impl.cookSettings);
    if (setup.registerProcessors != nullptr) {
        if (auto registered = setup.registerProcessors(setup.state, impl.processors); !registered) {
            return registered;
        }

        if (setup.materialParts != nullptr) {
            impl.materialParts = setup.materialParts(setup.state);
        }

        return Result<void>::Success();
    }

    auto made =
        UniquePtr<ProductCookProcessors>::TryMake(impl.allocator, impl.allocator, impl.desc.layout);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    impl.product = Move(made.Value());
    impl.product->settings = impl.desc.settings;
    // 에디터에서 실행할 때는 태그가 겹친 연출도 읽힌다. 게임이 겹친 것을 알린다
    // (Docs/Design/Abilities 8.5절).
    impl.product->abilityCue.SetAllowsSharedTags(true);
    if (auto registered = RegisterProductCookProcessors(impl.product.Get(), impl.processors);
        !registered) {
        return registered;
    }

    // 플러그인의 처리기다(Docs/Design/BuildTargets 3.13절).
    if (auto registered =
            RegisterPluginCookProcessors(*impl.desc.modules, *impl.product, impl.processors);
        !registered) {
        return registered;
    }

    impl.materialParts.table = &impl.product->bundles;
    impl.materialParts.rebuilder = &impl.product->rebuilder;
    impl.materialParts.formats = impl.product->formats.View();
    return Result<void>::Success();
}

void HostSetProductScriptClasses(void* state, const ScriptClassCookSource* source) noexcept {
    SetProductScriptClassCookSource(*static_cast<ProductCookProcessors*>(state), source);
}

// Sparks 프로그램 재료를 건다(프로그램은 첫 쿠킹 일을 넘길 때 연다).
Result<void> HostPrepareScripts(EditorAssetSourceHost::Impl& impl) noexcept {
    const EditorAssetSourceHostDesc& desc = impl.desc;
    if (desc.scriptProgram.IsEmpty()) {
        return Result<void>::Success();
    }

    const bool product = desc.cookProcessors.registerProcessors == nullptr;
    EditorSourceScriptsDesc scripts;
    scripts.types = &impl.types.types;
    scripts.programFile = desc.scriptProgram;
    scripts.layout = desc.layout;
    scripts.plugins = desc.plugins;
    scripts.settings = desc.settings;
    scripts.catalog = desc.modules->Services().Find<ScriptBridgeCatalog>();
    scripts.setClassSource =
        product ? &HostSetProductScriptClasses : desc.cookProcessors.scriptClasses;
    scripts.state = product ? impl.product.Get() : desc.cookProcessors.state;
    return impl.scripts.Initialize(scripts);
}

// worker를 띄운다(실패는 경고 뒤 직렬 — 결과는 같다).
void HostStartWorkers(EditorAssetSourceHost::Impl& impl) noexcept {
    const uint32 processors = platform::LogicalProcessorCount();
    uint32 workers = processors > HostReservedProcessors ? processors - HostReservedProcessors : 0;
    if (workers > EditorAssetSourceWorkersMax) {
        workers = EditorAssetSourceWorkersMax;
    }

    if (workers == 0) {
        return;
    }

    WorkerSchedulerConfig config;
    config.workerCount = workers;
    if (auto started = impl.scheduler.Start(config); !started) {
        Log::Warning(detail::LogEditorAssetSourceHost,
                     "The editor asset source cooks without workers ({Error})",
                     ErrorCodeName(started.Error()));
        return;
    }

    impl.schedulerStarted = true;
}

// 원천을 만든다. DB 잠금은 Initialize 동안만 쥔다(39.3절 2의 8 — 셸은 쓰기 범위 밖에서 쥐지
// 않는다).
Result<void> HostInitializeSource(EditorAssetSourceHost::Impl& impl) noexcept {
    const EditorAssetSourceHostDesc& desc = impl.desc;
    AssetDatabaseLock lock;
    if (auto held = lock.Acquire(*desc.layout, HostLockWaitMilliseconds); !held) {
        if (held.Error() == ErrorCode::Busy) {
            Log::Error(detail::LogEditorAssetSourceHost,
                       "Another process uses the asset database of {Root}", desc.layout->Root());
        }

        return held;
    }

    auto made = UniquePtr<EditorAssetSource>::TryMake(impl.allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    impl.source = Move(made.Value());
    EditorAssetSourceConfig config;
    config.types = &impl.types.types;
    config.typeUpdater = desc.scriptProgram.IsEmpty() ? nullptr : &impl.scripts;
    config.names = desc.names;
    config.files = &impl.files;
    config.layout = desc.layout;
    config.index = desc.index;
    config.lock = &lock;
    config.hooks = &impl.hooks;
    config.processors = &impl.processors;
    config.nuggets = &impl.nuggets;
    if (impl.schedulerStarted) {
        config.scheduler = &impl.scheduler;
        config.scratch = &detail::EditorAssetSourceHostAllocator();
    }

    config.hostProfile = &impl.profile;
    config.settings = &impl.cookSettings;
    config.engineContent = &impl.engineContent;
    config.deviceBackend = impl.deviceBackend.View();
    config.deviceShaderFormats = Span<const StringView>(impl.deviceFormats);
    config.registryContext = EditorAssetSourceContext;
    config.engineConfigDirectory = impl.engineConfig.View();
    config.projectConfigDirectory = desc.layout->ConfigDirectory();
    config.allocator = desc.sourceAllocator;
    config.prepareMode = desc.prepareMode;
    const Result<void> initialized = impl.source->Initialize(config);
    lock.Release();
    if (!initialized) {
        if (initialized.Error() == ErrorCode::InvalidArgument &&
            !HostProfileHasBackend(impl.profile, impl.deviceBackend.View())) {
            Log::Error(detail::LogEditorAssetSourceHost,
                       "The device backend '{Backend}' is not in the host profile '{Profile}'",
                       impl.deviceBackend.View(), impl.profile.id.View());
        }

        impl.source.Reset();
        return Result<void>::Failure(initialized.Error());
    }

    return Result<void>::Success();
}

// 머티리얼 셰이더 묶음 구독자를 붙인다(STD214 — shaderTypes가 있을 때만, 첫 client 전).
Result<void> HostAttachMaterialBundles(EditorAssetSourceHost::Impl& impl) noexcept {
    if (impl.desc.shaderTypes == nullptr) {
        Log::Info(detail::LogEditorAssetSourceHost,
                  "Material shader bundles are not supplied by the editor asset source: no "
                  "shader type registry");
        return Result<void>::Success();
    }

    EditorSourceMaterialBundlesDesc bundles;
    bundles.table = impl.materialParts.table;
    bundles.rebuilder = impl.materialParts.rebuilder;
    bundles.formats = impl.materialParts.formats;
    bundles.shaderTypes = impl.desc.shaderTypes;
    auto made = EditorSourceMaterialBundles::TryCreate(bundles);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    impl.bundles = Move(made.Value());
    auto token = impl.source->AddListener(*impl.bundles);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    impl.listenerToken = token.Value();
    impl.listening = true;
    return Result<void>::Success();
}

Result<void> HostRegisterService(EditorAssetSourceHost::Impl& impl) noexcept {
    auto made = UniquePtr<EditorAssetSourceService>::TryMake(impl.allocator, *impl.source);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    impl.service = Move(made.Value());
    if (auto registered =
            impl.desc.modules->Services().Register<AssetPrepareService>(*impl.service);
        !registered) {
        return registered;
    }

    impl.serviceRegistered = true;
    return Result<void>::Success();
}

// stage 단계의 결과다. 실패면 잡은 것을 놓고 Error 로그를 남긴다.
Result<void> HostStep(UniquePtr<EditorAssetSourceHost::Impl>& impl, StringView stage,
                      const Result<void>& result) noexcept {
    if (result) {
        return Result<void>::Success();
    }

    HostRelease(*impl);
    impl.Reset();
    return HostFailAt(stage, result.Error());
}

} // namespace

EditorAssetSourceHost::EditorAssetSourceHost() noexcept = default;

EditorAssetSourceHost::~EditorAssetSourceHost() {
    Stop();
}

Result<void> EditorAssetSourceHost::Start(const EditorAssetSourceHostDesc& desc) noexcept {
    if (impl_ != nullptr) {
        Log::Error(detail::LogEditorAssetSourceHost, "The editor asset source is already running");
        return HostFailAt(HostStageArguments, ErrorCode::InvalidArgument);
    }

    if (auto checked = HostCheckArguments(desc); !checked) {
        return HostFailAt(HostStageArguments, checked.Error());
    }

    Allocator& allocator = detail::EditorAssetSourceHostAllocator();
    platform::FileSystem& files =
        desc.files != nullptr ? *desc.files : platform::PhysicalFileSystem();
    auto made = UniquePtr<Impl>::TryMake(allocator, allocator, desc, files);
    if (!made) {
        return HostFailAt(HostStageArguments, made.Error());
    }

    impl_ = Move(made.Value());
    lastTickError_ = ErrorCode::None;
    if (auto step = HostStep(impl_, HostStageArguments, HostCopyStrings(*impl_)); !step) {
        return step;
    }

    // 호스트 타입 세션의 등록기가 붙어 있으므로 쿠커 설정 struct 타입이 types에 들어간다.
    const ModuleLoadReport loaded = desc.modules->Load(HostCookerModule);
    const Result<void> cooker =
        loaded.IsOk()
            ? Result<void>::Success()
            : Result<void>::Failure(loaded.error != ErrorCode::None ? loaded.error
                                                                    : ErrorCode::Unsupported);
    if (auto step = HostStep(impl_, HostStageCookerModule, cooker); !step) {
        return step;
    }

    if (auto step = HostStep(impl_, HostStageConfiguration, HostReadConfiguration(*impl_)); !step) {
        return step;
    }

    if (auto step = HostStep(impl_, HostStageTypes, impl_->types.Attach(*desc.modules)); !step) {
        return step;
    }

    if (auto step = HostStep(impl_, HostStageNuggetCache, HostOpenNuggets(*impl_)); !step) {
        return step;
    }

    const EditorAssetSourceHookSetup& hookSetup = desc.typeHooks;
    const Result<void> hooks =
        hookSetup.registerHooks != nullptr
            ? hookSetup.registerHooks(hookSetup.state, impl_->hooks, impl_->hookTokens)
            : RegisterProductTypeHooks(nullptr, impl_->hooks, impl_->hookTokens);
    if (auto step = HostStep(impl_, HostStageTypeHooks, hooks); !step) {
        return step;
    }

    // 플러그인의 hook이다(Docs/Design/BuildTargets 3.13절).
    if (auto step =
            HostStep(impl_, HostStageTypeHooks,
                     RegisterPluginTypeHooks(*desc.modules, impl_->hooks, impl_->hookTokens));
        !step) {
        return step;
    }

    if (auto step = HostStep(impl_, HostStageCookProcessors, HostRegisterProcessors(*impl_));
        !step) {
        return step;
    }

    if (auto step = HostStep(impl_, HostStageScripts, HostPrepareScripts(*impl_)); !step) {
        return step;
    }

    HostStartWorkers(*impl_);
    if (auto step = HostStep(impl_, HostStageSource, HostInitializeSource(*impl_)); !step) {
        return step;
    }

    if (auto step = HostStep(impl_, HostStageMaterialBundles, HostAttachMaterialBundles(*impl_));
        !step) {
        return step;
    }

    if (auto step = HostStep(impl_, HostStageService, HostRegisterService(*impl_)); !step) {
        return step;
    }

    Log::Info(detail::LogEditorAssetSourceHost,
              "The editor asset source is ready at '{Root}' (profile '{Profile}', device "
              "'{Backend}')",
              impl_->source->CookedRoot(), impl_->profile.id.View(), impl_->deviceBackend.View());
    return Result<void>::Success();
}

void EditorAssetSourceHost::Tick() noexcept {
    if (impl_ == nullptr) {
        return;
    }

    // 구독자는 Tick 안에서 등록부를 읽는다(STD214 — 첫 Tick 전 Freeze가 호출자 계약이다).
    if (impl_->bundles && !impl_->desc.shaderTypes->IsFrozen()) {
        platform::Fatal("EditorAssetSourceHost::Tick needs a frozen shader type registry");
    }

    const Result<void> ticked = impl_->source->Tick();
    if (ticked) {
        lastTickError_ = ErrorCode::None;
        return;
    }

    if (ticked.Error() != lastTickError_) {
        Log::Error(detail::LogEditorAssetSourceHost,
                   "The editor asset source could not prepare packages ({Error})",
                   ErrorCodeName(ticked.Error()));
        lastTickError_ = ticked.Error();
    }
}

bool EditorAssetSourceHost::HasPendingWork() const noexcept {
    if (impl_ == nullptr) {
        return false;
    }

    EditorAssetSourceStats stats;
    if (auto described = impl_->source->Describe(stats); !described) {
        // 실행 중인 원천의 Describe 실패는 다른 스레드 호출뿐이다(계약 위반).
        platform::Fatal("EditorAssetSourceHost::HasPendingWork called from another thread");
    }

    return stats.pendingRecords != 0;
}

void EditorAssetSourceHost::Stop() noexcept {
    if (impl_ == nullptr) {
        return;
    }

    HostRelease(*impl_);
    impl_.Reset();
    lastTickError_ = ErrorCode::None;
}

bool EditorAssetSourceHost::IsRunning() const noexcept {
    return impl_ != nullptr;
}

EditorAssetSource* EditorAssetSourceHost::Source() noexcept {
    return impl_ != nullptr ? impl_->source.Get() : nullptr;
}

bool EditorAssetSourceHost::HasMaterialBundles() const noexcept {
    return impl_ != nullptr && impl_->listening;
}

} // namespace rocks
