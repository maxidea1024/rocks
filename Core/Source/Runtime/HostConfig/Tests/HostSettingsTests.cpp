#include <Config/CVar.h>
#include <Config/ConfigLoader.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Module/ModuleEntry.h>
#include <HostConfig/HostSettings.h>
#include <ModuleLoader/ModuleLoader.h>
#include <LogHost/LogHost.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>
#include <TraceControl/TraceController.h>
#include <TraceControl/TraceSettings.generated.h>

// 호스트 설정 부트 시험이다(Docs/Design/ConfigSystem.ko.md 5.3절): 등록 → 엔진 층 파일 → 추가 파일
// → --set → CompleteStartup 순서와, 시작 뒤 고정 값(log.mode)의 거부, 시작 완료의 기기 프로필 적용,
// 품질 조합 검증 규칙(HostSettingsOptions::qualityRules)과 ApplyDeviceTraits, 사용자
// 데이터 폴더 찾기(프로젝트 폴더 찾기 시험은 Projects 모듈에 있다).
using namespace rocks;

namespace host_settings_test {

constinit CVar<int32> HostShadowDistance =
    cvar::Var("render.host.shadow_distance", 1).Help("Shadow distance");

constinit CVarGroup HostShadow = cvar::Group("quality.host.shadow", 1)
                                     .Help("Shadow scalability")
                                     .Level(0, {{HostShadowDistance, 10}})
                                     .Level(1, {{HostShadowDistance, 20}});

Result<void> RegisterHostVars(config::ConfigContext& config) noexcept {
    return config.Register(HostShadowDistance, HostShadow);
}

} // namespace host_settings_test

namespace host_settings_tests_file {

namespace {

// 작업 디렉터리 아래 시험 전용 엔진 폴더(<root>/Engine/Config)다. 소멸 때 지운다.
struct EngineTree {
    EngineTree() noexcept {
        FixedStringBuilder text{Span<char>(root)};
        ready = text.TryAppendFormat("rocks-hostconfig-{}-{}", platform::CurrentProcessId(),
                                     platform::MonotonicTicks())
                    .IsOk();
        rootBytes = text.ByteCount();
        FixedStringBuilder engine{Span<char>(engineDir)};
        ready = ready && engine.TryAppendFormat("{}/Engine", StringView(root, rootBytes));
        engineBytes = engine.ByteCount();
        char config[256];
        FixedStringBuilder configText{Span<char>(config)};
        ready = ready &&
                configText.TryAppendFormat("{}/Config", StringView(engineDir, engineBytes)) &&
                platform::MakeDirectoryTree(platform::PhysicalFileSystem(), config,
                                            configText.ByteCount());
    }

    ~EngineTree() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
    }

    EngineTree(const EngineTree&) = delete;
    EngineTree& operator=(const EngineTree&) = delete;

    // <root>/<relative>에 text를 쓴다. path에 NUL로 끝난 경로를 남긴다.
    bool Write(StringView relative, StringView text, char (&path)[256]) const noexcept {
        FixedStringBuilder pathText{Span<char>(path)};
        if (!pathText.TryAppendFormat("{}/{}", StringView(root, rootBytes), relative)) {
            return false;
        }

        platform::File file;
        return file.Open(path, platform::FileOpenMode::CreateAlways) &&
               file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
    }

    StringView EngineDir() const noexcept {
        return StringView(engineDir, engineBytes);
    }

    char root[128]{};
    usize rootBytes = 0;
    char engineDir[160]{};
    usize engineBytes = 0;
    bool ready = false;
};

} // namespace

// 엔진 층 파일(TracePresets·log.level) → 추가 파일(Project 층) → --set(Session 층) 순으로 합치고,
// CompleteStartup 뒤에는 log.mode(시작 뒤 고정) 변경을 거부한다.
TEST(HostSettings_BootOrderMergesLayers) {
    EngineTree tree;
    REQUIRE(tree.ready);
    char enginePath[256];
    REQUIRE(tree.Write("Engine/Config/Engine.json5",
                       R"({ "TracePresets": { "default": ["cpu", "frame"] },
                            "Settings": { "log.level": "debug", "log.levels": "Engine=info" } })",
                       enginePath));
    char extraPath[256];
    REQUIRE(tree.Write("Extra.json",
                       R"({ "TracePresets": { "default": { "$append": ["stats"] } },
                            "Settings": { "log.level": "error" } })",
                       extraPath));

    SystemAllocator allocator;
    HostSettings settings(allocator);
    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    options.engineDir = tree.EngineDir();
    REQUIRE(settings.Initialize(options));
    REQUIRE(settings.LoadFiles());
    REQUIRE(settings.AddFile(config::ConfigLayer::Project, "Engine", extraPath));
    const StringView arguments[] = {"--frames=2", "--set=log.level=warning", "--trace=cpu"};
    REQUIRE(settings.ApplyCommandLine(Span<const StringView>(arguments, 3)));
    REQUIRE(settings.CompleteStartup());

    config::ConfigContext& context = settings.Context();
    // 게임 lane은 문맥의 최신 snapshot에 묶여 있다(핸들로 읽는다 — CVar 7.1절).
    CHECK(LogLevelVar.Get() == LogLevel::Warning);
    CHECK(LogLevelsVar.Get() == StringView("Engine=info"));
    const auto& presets = context.Get<trace_control::TracePresetSettings>();
    REQUIRE(presets.defaultChannels.Size() == 3);
    CHECK(presets.defaultChannels[2].View() == StringView("stats"));

    // log.mode는 시작 뒤 고정이다(BootCVar): 그 뒤의 콘솔 쓰기는 거부되고 값은 그대로다.
    CHECK(!context.AddAssignment(config::ConfigLayer::Console, "late", LogModeVar.Name(), "sync"));
    REQUIRE(context.Sync());
    CHECK(LogModeVar.Get() == LogHostMode::Default);
}

namespace {

// 묶음 없는 스레드에서 CVar를 쓴다(프로세스 기본 문맥으로 간다 — CVar 6.2절).
struct UnboundWrite {
    ErrorCode result = ErrorCode::None;
};

void WriteLevelUnbound(void* raw) noexcept {
    auto& write = *static_cast<UnboundWrite*>(raw);
    auto set = LogLevelVar.Set(LogLevel::Debug);
    write.result = set ? ErrorCode::None : set.Error();
}

ErrorCode WriteFromAnotherThread() noexcept {
    UnboundWrite write;
    write.result = ErrorCode::Cancelled;
    platform::Thread thread;
    const bool started =
        thread.Start(&WriteLevelUnbound, &write) == platform::ThreadStatus::Success;
    CHECK(started && thread.Join() == platform::ThreadStatus::Success);
    return write.result;
}

} // namespace

// HostSettings는 문맥을 프로세스 기본 문맥으로 정한다: 묶음 없는 스레드의 Set이 그 문맥의 쓰기 큐에
// 들고 다음 Sync에 적용된다. 호스트가 둘이면 두 번째 Initialize는 AlreadyExists이고, 호스트가
// 없어지면 묶음 없는 Set은 NotFound다(Join이 순서를 정한다).
TEST(HostSettings_ProcessDefaultContext) {
    EngineTree tree;
    REQUIRE(tree.ready);
    SystemAllocator allocator;
    {
        HostSettings settings(allocator);
        HostSettingsOptions options;
        options.modules = &test::ProcessModules();
        options.engineDir = tree.EngineDir();
        REQUIRE(settings.Initialize(options));
        REQUIRE(settings.CompleteStartup());
        CHECK(WriteFromAnotherThread() == ErrorCode::None);
        CHECK(LogLevelVar.Get() == LogLevel::Info);
        REQUIRE(settings.Context().Sync());
        CHECK(LogLevelVar.Get() == LogLevel::Debug);

        HostSettings second(allocator);
        CHECK(second.Initialize(options).Error() == ErrorCode::AlreadyExists);
    }

    CHECK(WriteFromAnotherThread() == ErrorCode::NotFound);
}

// 둘째 호스트 문맥(processDefault = false — ConfigSystem 5.4절 개정 18, Strata STD218)은
// Initialize·CompleteStartup 되고 프로세스 기본은 첫 문맥 그대로다: 묶음 없는 스레드의 Set은 첫
// 문맥에 들고 둘째 문맥 값은 그대로다. processDefault가 참인 셋째는 AlreadyExists다.
TEST(HostSettings_SecondContext) {
    EngineTree tree;
    REQUIRE(tree.ready);
    SystemAllocator allocator;
    HostSettings first(allocator);
    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    options.engineDir = tree.EngineDir();
    REQUIRE(first.Initialize(options));
    REQUIRE(first.CompleteStartup());

    HostSettings second(allocator);
    HostSettingsOptions secondOptions = options;
    secondOptions.processDefault = false;
    REQUIRE(second.Initialize(secondOptions));
    REQUIRE(second.CompleteStartup());
    CHECK(&second.Context() != &first.Context());

    CHECK(WriteFromAnotherThread() == ErrorCode::None);
    // 둘째 문맥을 Sync하면 이 스레드가 그 문맥에 묶인다 — 묶음 없는 쓰기가 오지 않아 그대로다.
    REQUIRE(second.Context().Sync());
    CHECK(LogLevelVar.Get() == LogLevel::Info);
    REQUIRE(first.Context().Sync());
    CHECK(LogLevelVar.Get() == LogLevel::Debug);

    HostSettings third(allocator);
    CHECK(third.Initialize(options).Error() == ErrorCode::AlreadyExists);
}

// 출시 구성에서 콘솔 입력은 호스트가 켠 때만 받는다(HostSettingsOptions::allowConsoleInRelease가
// 문맥까지 간다). 개발 구성은 늘 받는다.
TEST(HostSettings_ReleaseConsoleIsOptIn) {
    EngineTree tree;
    REQUIRE(tree.ready);
    SystemAllocator allocator;
    HostSettings closed(allocator);
    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    options.engineDir = tree.EngineDir();
    REQUIRE(closed.Initialize(options));
    CHECK(closed.Context().AcceptsConsoleInput() == !IsReleaseBuild);

    HostSettings open(allocator);
    options.processDefault = false;
    options.allowConsoleInRelease = true;
    REQUIRE(open.Initialize(options));
    CHECK(open.Context().AcceptsConsoleInput());
    CHECK(open.Context().UsesReleaseRules() == IsReleaseBuild);
}

// SN1a(Docs/Design/RocksStrata 40.12절): 바깥 pool을 준 둘째 설정의 문맥은 그 pool을 쓰고(첫
// 설정과 같은 pool — 설정 Name을 그대로 견준다), 소멸해도 그 pool을 닫지 않는다.
TEST(HostSettings_SharedNamePool) {
    EngineTree tree;
    REQUIRE(tree.ready);
    SystemAllocator allocator;
    HostSettings first(allocator);
    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    options.engineDir = tree.EngineDir();
    REQUIRE(first.Initialize(options));
    REQUIRE(first.CompleteStartup());
    NamePool* shared = first.Context().Names();
    REQUIRE(shared != nullptr);
    {
        HostSettings second(allocator, shared);
        HostSettingsOptions secondOptions = options;
        secondOptions.processDefault = false;
        REQUIRE(second.Initialize(secondOptions));
        REQUIRE(second.CompleteStartup());
        CHECK(second.Context().Names() == shared);
    }

    // 바깥 pool에 한도를 함께 주면 거부한다(한도는 소유자가 정했다).
    {
        HostSettings limited(allocator, shared);
        HostSettingsOptions limitedOptions = options;
        limitedOptions.processDefault = false;
        limitedOptions.names.maxEntries = 16;
        CHECK(limited.Initialize(limitedOptions).Error() == ErrorCode::InvalidArgument);
    }

    // 둘째가 닫지 않았다 — 새 이름을 받는다.
    CHECK(shared->Stats().accepting);
    CHECK(shared->TryIntern("SharedAfterSecondSettings").IsOk());
}

// 등록되지 않은 섹션이 있는 엔진 층 파일은 거부되고(진단을 기록한다), 다른 단계는 영향이 없다.
TEST(HostSettings_RejectedEngineFileReportsFailure) {
    EngineTree tree;
    REQUIRE(tree.ready);
    char enginePath[256];
    REQUIRE(
        tree.Write("Engine/Config/Engine.json5", R"({ "NoSuchSection": { "x": 1 } })", enginePath));
    SystemAllocator allocator;
    HostSettings settings(allocator);
    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    options.engineDir = tree.EngineDir();
    REQUIRE(settings.Initialize(options));
    CHECK(settings.LoadFiles().Error() == ErrorCode::InvalidArgument);
    REQUIRE(settings.CompleteStartup());
}

// 시작 완료(5단계)가 기기 프로필을 고르고(플랫폼 기본 → 명령줄 --device-profile) 그 값을 적용한다.
// 플랫폼 특성(플랫폼 이름·시스템 메모리)은 Initialize가 채운다.
TEST(HostSettings_DeviceProfileAppliedAtStartup) {
    EngineTree tree;
    REQUIRE(tree.ready);
    char profilesPath[256];
    REQUIRE(tree.Write("Engine/Config/DeviceProfiles.json5",
                       R"({ "DeviceProfiles": {
                              "platformDefaults": { "TestPlatform": "Bench" },
                              "profiles": {
                                "Bench": { "values": { "log.level": "error" } },
                                "Quiet": { "parent": "Bench", "values": { "log.levels": "Engine=warning" } } } } })",
                       profilesPath));
    for (int run = 0; run < 2; ++run) {
        SystemAllocator allocator;
        HostSettings settings(allocator);
        HostSettingsOptions options;
        options.modules = &test::ProcessModules();
        options.engineDir = tree.EngineDir();
        options.platform = "TestPlatform";
        REQUIRE(settings.Initialize(options));
        config::DeviceTrait platform;
        REQUIRE(settings.DeviceTraits().Find(config::DeviceTraitNames::Platform, platform));
        CHECK(platform.text == StringView("TestPlatform"));
        config::DeviceTrait memory;
        REQUIRE(settings.DeviceTraits().Find(config::DeviceTraitNames::SystemMemoryMiB, memory));
        CHECK(memory.numeric && memory.number > 0);
        REQUIRE(settings.LoadFiles());
        const StringView arguments[] = {"--device-profile=Quiet"};
        REQUIRE(settings.ApplyCommandLine(Span<const StringView>(arguments, run == 0 ? 0 : 1)));
        REQUIRE(settings.CompleteStartup());
        CHECK(LogLevelVar.Get() == LogLevel::Error);
        if (run == 0) {
            CHECK(settings.DeviceProfile().profile.View() == StringView("Bench"));
            CHECK(settings.DeviceProfile().source == config::DeviceProfileSource::PlatformDefault);
        } else {
            CHECK(settings.DeviceProfile().profile.View() == StringView("Quiet"));
            CHECK(settings.DeviceProfile().source == config::DeviceProfileSource::CommandLine);
            CHECK(LogLevelsVar.Get() == StringView("Engine=warning"));
        }
    }
}

// 프로젝트 폴더는 시작 폴더부터 위로 올라가며 `*.rocksproject`를 가진 첫 폴더다(여럿이면 이름
// 순서로 첫 기술자). 사용자 층 뿌리는 OS 사용자 데이터 폴더다.
// 호스트가 넘긴 품질 규칙은 기기 특성으로 펼칠 등급을 낮추고(묶음 변수는 그대로), 특성을 바꿔
// ApplyDeviceTraits를 부르면 다음 Sync에 원래 선택이 펼쳐진다(프로필 정의가 없어도).
TEST(HostSettings_QualityRulesFollowDeviceTraits) {
    using namespace host_settings_test;
    EngineTree tree;
    REQUIRE(tree.ready);
    SystemAllocator allocator;
    config::DeviceCondition bigMemory(allocator);
    REQUIRE(bigMemory.trait.TryAssign(config::DeviceTraitNames::GpuMemoryMiB));
    bigMemory.atLeast = 8192.0;
    const config::QualityLevelRule shadowRules[] = {
        {1, Span<const config::DeviceCondition>(&bigMemory, 1), {}}};
    const config::QualityGroupRule rules[] = {{"quality.host.shadow", 0, shadowRules}};
    HostSettings settings(allocator);
    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    options.engineDir = tree.EngineDir();
    options.registerSettings = &RegisterHostVars;
    options.qualityRules = rules;
    REQUIRE(settings.Initialize(options));
    REQUIRE(settings.DeviceTraits().SetNumber(config::DeviceTraitNames::GpuMemoryMiB, 4096));
    REQUIRE(settings.LoadFiles());
    REQUIRE(settings.CompleteStartup());
    CHECK(HostShadow.Get() == 1 && HostShadowDistance.Get() == 10);

    REQUIRE(settings.DeviceTraits().SetNumber(config::DeviceTraitNames::GpuMemoryMiB, 16384));
    REQUIRE(settings.ApplyDeviceTraits());
    REQUIRE(settings.Context().Sync());
    CHECK(HostShadow.Get() == 1 && HostShadowDistance.Get() == 20);
}

TEST(HostSettings_UserDataDirectoryAndPlatformName) {
    SystemAllocator allocator;
    String user(allocator);
    REQUIRE(UserDataDirectory(user));
    CHECK(!user.IsEmpty() && !user.View().Contains("\\", StringComparison::CaseSensitive));
    CHECK(!HostPlatformName().IsEmpty());
}

} // namespace host_settings_tests_file

namespace host_settings_test {

// Config 모듈의 진입 기술이다(모듈 표 시험이 실제 기기 프로필 설정 등록을 함께 싣는다). 프로세스
// 로더가 가진 것을 쓴다 — Modular에서 Config의 진입 함수(RocksModuleEntry_Config)는 Config 공유
// 라이브러리 밖으로 export되지 않는다(Docs/Design/BuildTargets 3.8절 BS8d5).
const ModuleEntry& ConfigEntry() noexcept {
    ModuleLoader& modules = test::ProcessModules();
    const ModuleTable table = modules.Table();
    for (usize index = 0; index < table.Size(); ++index) {
        if (StringView(table[index].name) == StringView("Config")) {
            return modules.EntryAt(index);
        }
    }

    platform::Fatal("HostSettingsTests: the process module loader has no Config module");
}

constinit CVar<int32> LateModuleValue =
    cvar::Var("render.late_module.value", 1).Help("Value owned by a module that starts late");

// 아직 시작하지 않은(늦은 단계) 모듈이다. 설정 등록은 수명 객체 없이 static RegisterSettings로
// 한다.
class LateSettingsModule final : public DefaultModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.Register(LateModuleValue);
    }
};

const ModuleEntry& LateSettingsEntry() noexcept {
    static constexpr ModuleEntry entry =
        detail::MakeModuleEntry<LateSettingsModule>("LateSettings");
    return entry;
}

constexpr const char* ConfigOnly[] = {"Config"};

constexpr ModuleTableRow LateRows[] = {
    {"Config", &ConfigEntry, nullptr, 0, LoadingPhase::Default},
    {"LateSettings", &LateSettingsEntry, ConfigOnly, 1, LoadingPhase::PostDefault},
};

} // namespace host_settings_test

namespace host_settings_tests_file {

// 설정 등록 시점(Docs/Design/ModuleLoader 3.5·3.10절 MD22): HostSettings는 설정 파일을 읽기
// 전에 로더의 모듈 표에 있는 모든 모듈의 RegisterSettings를 부른다. 그래서 아직 시작하지 않은 늦은
// 단계 모듈의 CVar도 파일 값을 받고 ReportUnresolved가 그 이름을 오타로 알리지 않는다(정말 없는
// 이름만 센다). 문맥은 설정을 등록한 모듈의 lease를 맡아 문맥이 사는 동안 그 모듈 코드를 붙잡는다.
TEST(HostSettings_LateModuleSettingsResolveBeforeStartup) {
    using namespace host_settings_test;
    EngineTree tree;
    REQUIRE(tree.ready);
    char enginePath[256];
    REQUIRE(tree.Write("Engine/Config/Engine.json5",
                       R"({ "Settings": { "render.late_module.value": 7,
                                          "render.late_module.typo": 3 } })",
                       enginePath));
    SystemAllocator allocator;
    auto created = ModuleLoader::TryCreate(allocator, ModuleTable(LateRows));
    REQUIRE(created);
    UniquePtr<ModuleLoader> modules = Move(created.Value());
    {
        HostSettings settings(allocator);
        HostSettingsOptions options;
        options.engineDir = tree.EngineDir();
        options.modules = modules.Get();
        REQUIRE(settings.Initialize(options));
        CHECK(!modules->IsStarted("LateSettings"));
        CHECK(settings.Context().RetainedModuleCount() == 2);
        CHECK(modules->LeaseCount("LateSettings") == 1);
        REQUIRE(settings.LoadFiles());
        // HostSettings::CompleteStartup과 같은 순서를 문맥에 직접 밟아 처음 보고의 수를 본다(보고는
        // 이름마다 한 번이라 두 번째 호출은 0이다).
        config::ConfigContext& context = settings.Context();
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(LateModuleValue.Get() == 7);
        auto unresolved = context.ReportUnresolved();
        REQUIRE(unresolved);
        CHECK(unresolved.Value() == 1);
    }

    // 문맥이 없어지면 맡은 lease를 놓는다.
    CHECK(modules->LeaseCount("LateSettings") == 0);
    CHECK(modules->LeaseCount("Config") == 0);
}

} // namespace host_settings_tests_file
