#pragma once

#include "../Private/Shell/ShellTryoutSettings.h"

#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <EditorShellApi/EditorShell.h>
#include <HostConfig/HostSettings.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// Tryout 설정 문맥 시험 재료다(Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md 39.3절 4
// ES4b, Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.95절 S2): 셸 설정 문맥 하나와,
// 호스트(Strata)처럼 둘째 HostSettings를 세우는 boot 함수. ShellTryoutSettings·ShellTryoutSparks
// 시험이 같이 쓴다.
namespace rocks::shell_tryout_settings_test {

using editor::ShellSettingAssignment;

// 셸 설정 문맥의 Registry 문맥 ID다(시험 전용 고정 값).
inline constexpr ContextId TryoutSettingsShellContext{0x5354525953455454ull, 1};

// 초기화한 셸 설정 문맥 하나다. 소멸 순서: 문맥 → Registry → pool → 형식.
struct TryoutSettingsShellScene {
    TryoutSettingsShellScene() noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, TryoutSettingsShellContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
    }

    ~TryoutSettingsShellScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

// boot 함수의 상태다(부른 수, 거짓을 돌려줄지).
struct TryoutSettingsBootProbe {
    uint32 calls = 0;
    // 마지막 부트가 받은 대입 수다.
    uint32 assignments = 0;
    bool fail = false;
};

// 시험 boot 함수다: 둘째 호스트 문맥(processDefault 거짓)으로 Initialize·CompleteStartup한다.
inline bool BootTryoutSettingsProbe(HostSettings& settings,
                                    Span<const ShellSettingAssignment> assignments,
                                    void* state) noexcept {
    auto* probe = static_cast<TryoutSettingsBootProbe*>(state);
    ++probe->calls;
    probe->assignments = static_cast<uint32>(assignments.Size());
    if (probe->fail) {
        return false;
    }

    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    options.processDefault = false;
    if (!settings.Initialize(options)) {
        return false;
    }

    // 호스트(StrataSettings)와 같은 공용 함수로 봉인 전에 Session 층으로 넣는다(ConfigSystem 5.4절
    // 개정 20).
    for (const ShellSettingAssignment& assignment : assignments) {
        if (!settings.AddSessionAssignment("probe", assignment.target, assignment.value)) {
            return false;
        }
    }

    return settings.CompleteStartup().IsOk();
}

} // namespace rocks::shell_tryout_settings_test
