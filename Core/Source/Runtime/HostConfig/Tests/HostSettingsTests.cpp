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
// 품질 조합 검증 규칙(HostSettingsOptions::qualityRules)과 ApplyDeviceTraits, 프로젝트 폴더·사용자
// 데이터 폴더 찾기.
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

TEST(HostSettings_ProjectDirectoryAndUserData) {
    EngineTree tree;
    REQUIRE(tree.ready);
    char nested[256];
    FixedStringBuilder nestedText{Span<char>(nested)};
    REQUIRE(
        nestedText.TryAppendFormat("{}/Game/out/Debug/bin", StringView(tree.root, tree.rootBytes)));
    REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), nested,
                                        nestedText.ByteCount()));
    char path[256];
    REQUIRE(tree.Write("Game/Zeta.rocksproject", "{}", path));
    REQUIRE(tree.Write("Game/Alpha.rocksproject", "{}", path));
    SystemAllocator allocator;
    String directory(allocator);
    String name(allocator);
    REQUIRE(FindProjectFrom(nestedText.View(), directory, name));
    CHECK(directory.View().EndsWith("/Game", StringComparison::CaseSensitive));
    CHECK(name.View() == StringView("Alpha"));

    // 프로젝트 인자(Docs/Design/RocksStrata 22.4절 1): 기술자 파일이면 그 폴더와 이름, 폴더면 그 안
    // 첫 기술자다. 위로 올라가지 않는다(기술자 없는 하위 폴더는 NotFound).
    char gameText[256];
    FixedStringBuilder game{Span<char>(gameText)};
    REQUIRE(game.TryAppendFormat("{}/Game", StringView(tree.root, tree.rootBytes)));
    char alphaText[256];
    FixedStringBuilder alpha{Span<char>(alphaText)};
    REQUIRE(alpha.TryAppendFormat("{}/Alpha.rocksproject", game.View()));
    String resolved(allocator);
    String resolvedName(allocator);
    REQUIRE(ResolveProjectArgument(alpha.View(), resolved, resolvedName));
    CHECK(resolved.View().EndsWith("/Game", StringComparison::CaseSensitive));
    CHECK(resolvedName.View() == StringView("Alpha"));
    char slashText[256];
    FixedStringBuilder slash{Span<char>(slashText)};
    REQUIRE(slash.TryAppendFormat("{}/", game.View()));
    REQUIRE(ResolveProjectArgument(slash.View(), resolved, resolvedName));
    CHECK(resolved.View() == game.View());
    CHECK(resolvedName.View() == StringView("Alpha"));
    CHECK(ResolveProjectArgument(nestedText.View(), resolved, resolvedName).Error() ==
          ErrorCode::NotFound);
    char missingText[256];
    FixedStringBuilder missing{Span<char>(missingText)};
    REQUIRE(missing.TryAppendFormat("{}/Beta.rocksproject", game.View()));
    CHECK(ResolveProjectArgument(missing.View(), resolved, resolvedName).Error() ==
          ErrorCode::NotFound);
    REQUIRE(tree.Write("Game/Notes.txt", "{}", path));
    char notesText[256];
    FixedStringBuilder notes{Span<char>(notesText)};
    REQUIRE(notes.TryAppendFormat("{}/Notes.txt", game.View()));
    CHECK(ResolveProjectArgument(notes.View(), resolved, resolvedName).Error() ==
          ErrorCode::NotFound);
    CHECK(ResolveProjectArgument(StringView(), resolved, resolvedName).Error() ==
          ErrorCode::InvalidArgument);
    // 구분자 없는 상대 기술자 파일은 지금 폴더(".")다.
    char relativeText[256];
    FixedStringBuilder relative{Span<char>(relativeText)};
    REQUIRE(relative.TryAppendFormat("{}.rocksproject", StringView(tree.root, tree.rootBytes)));
    REQUIRE(relative.TryAppend(StringView("\0", 1)));
    {
        platform::File file;
        REQUIRE(file.Open(relative.View().Data(), platform::FileOpenMode::CreateAlways) &&
                file.Close());
    }

    const StringView relativeFile =
        relative.View().TryLeftBytes(relative.View().ByteCount() - 1).Value();
    const bool resolvedRelative =
        ResolveProjectArgument(relativeFile, resolved, resolvedName).IsOk();
    (void)platform::PhysicalFileSystem().Delete(relativeFile.Data(), relativeFile.ByteCount());
    CHECK(resolvedRelative);
    CHECK(resolved.View() == StringView("."));
    CHECK(resolvedName.View() == StringView(tree.root, tree.rootBytes));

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

// 엔진 디렉터리 재정의(Docs/Design/AssetSystem 4.7절 1 — `--engine-dir`): 걸면
// FindEngineDirectory가 그 경로를 NUL로 끝내 준다(검사하지 않는다). out이 작으면 CapacityExceeded,
// 상한을 넘는 경로는 CapacityExceeded이고 재정의는 그대로다. 빈 경로는 지운다(다시 실행 파일 기준).
TEST(HostSettings_EngineDirectoryOverride) {
    char original[MaxEngineDirectoryOverrideBytes + 1] = {};
    auto found = FindEngineDirectory(Span<char>(original, sizeof(original)));
    REQUIRE(found);
    const StringView before(original, found.Value());
    // 중간 REQUIRE가 실패해도 전역 재정의를 지운다(같은 프로세스의 뒤 시험).
    struct ClearOverride {
        ~ClearOverride() noexcept {
            (void)SetEngineDirectoryOverride(StringView());
        }
    } clear;

    constexpr StringView Elsewhere = "D:/Elsewhere/Engine";
    REQUIRE(SetEngineDirectoryOverride(Elsewhere));
    char out[MaxEngineDirectoryOverrideBytes + 1] = {};
    auto overridden = FindEngineDirectory(Span<char>(out, sizeof(out)));
    REQUIRE(overridden);
    CHECK(StringView(out, overridden.Value()) == Elsewhere && out[overridden.Value()] == '\0');
    char small[8] = {};
    auto tooSmall = FindEngineDirectory(Span<char>(small, sizeof(small)));
    CHECK(!tooSmall && tooSmall.Error() == ErrorCode::CapacityExceeded);

    // 상한 그대로는 받고, 넘으면 거부하며 앞의 재정의를 둔다.
    static char longest[MaxEngineDirectoryOverrideBytes + 1];
    for (usize index = 0; index <= MaxEngineDirectoryOverrideBytes; ++index) {
        longest[index] = 'e';
    }

    auto rejected =
        SetEngineDirectoryOverride(StringView(longest, MaxEngineDirectoryOverrideBytes + 1));
    CHECK(!rejected && rejected.Error() == ErrorCode::CapacityExceeded);
    overridden = FindEngineDirectory(Span<char>(out, sizeof(out)));
    CHECK(overridden && StringView(out, overridden.Value()) == Elsewhere);
    REQUIRE(SetEngineDirectoryOverride(StringView(longest, MaxEngineDirectoryOverrideBytes)));
    overridden = FindEngineDirectory(Span<char>(out, sizeof(out)));
    CHECK(overridden && overridden.Value() == MaxEngineDirectoryOverrideBytes);

    // 빈 경로는 지운다.
    REQUIRE(SetEngineDirectoryOverride(StringView()));
    auto restored = FindEngineDirectory(Span<char>(out, sizeof(out)));
    CHECK(restored && StringView(out, restored.Value()) == before);
}

} // namespace host_settings_tests_file
