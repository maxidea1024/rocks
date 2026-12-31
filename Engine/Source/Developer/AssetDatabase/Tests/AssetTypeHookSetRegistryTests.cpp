#include "AssetDatabaseTestSupport.h"
#include "AssetImportTestSupport.h"

#include <AssetDatabase/AssetTypeHookSetRegistry.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <TestSupport/NFailAllocator.h>

// 플러그인 에셋 타입 hook 묶음 목록 시험이다(Docs/Design/BuildTargets 3.13절): 순서대로 등록,
// 실패한 묶음은 하나도 남기지 않고 거기서 멈춤, 호스트 서비스로 찾기, 할당 실패.
using namespace rocks;
namespace asset_type_hook_set_registry_tests_file {

using namespace rocks::asset_test;

namespace {

constexpr Guid TestKind{0xe7e7e7e700000000ull, 0x31};

// 확장 hook 둘을 등록하는 묶음이다. broken이면 둘째를 등록하지 않고 실패한다.
struct HookSet {
    TypeId first{};
    TypeId second{};
    bool broken = false;

    static Result<void> Register(void* state, AssetTypeHookTable& table,
                                 Array<AssetTypeHookRegistration>& tokens) noexcept {
        auto& set = *static_cast<HookSet*>(state);
        for (const TypeId type : {set.first, set.second}) {
            if (set.broken && type == set.second) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            AssetTypeHooks hooks;
            hooks.extension = &set;
            hooks.extensionKind = TestKind;
            auto token = table.Register(type, hooks);
            if (!token) {
                return Result<void>::Failure(token.Error());
            }

            if (auto kept = tokens.TryPushBack(rocks::Move(token.Value())); !kept) {
                return kept;
            }
        }

        return Result<void>::Success();
    }
};

HookSet MakeSet(uint64 group, bool broken) noexcept {
    return {.first = TypeId{group, 1}, .second = TypeId{group, 2}, .broken = broken};
}

} // namespace

TEST(AssetTypeHookSetRegistry_RegistersInOrderAndStopsAtTheFirstFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetTypeHookSetRegistry registry(env.allocator);
    HookSet a = MakeSet(0x201, false);
    HookSet b = MakeSet(0x202, true);
    HookSet c = MakeSet(0x203, false);
    REQUIRE(registry.Add("A", &HookSet::Register, &a));
    REQUIRE(registry.Add("B", &HookSet::Register, &b));
    REQUIRE(registry.Add("C", &HookSet::Register, &c));
    CHECK(registry.Add("B", &HookSet::Register, &c).Error() == ErrorCode::AlreadyExists &&
          registry.Add("", &HookSet::Register, &c).Error() == ErrorCode::InvalidArgument &&
          registry.Add("D", nullptr, &c).Error() == ErrorCode::InvalidArgument &&
          registry.Count() == 3);

    {
        AssetTypeHookTable table(env.allocator, env.types);
        Array<AssetTypeHookRegistration> tokens(env.allocator);
        CHECK(registry.RegisterAll(table, tokens).Error() == ErrorCode::Unsupported);
        CHECK(tokens.Size() == 2 && table.FindExtension(a.first, TestKind) == &a &&
              table.FindExtension(a.second, TestKind) == &a);
        CHECK(table.FindExtension(b.first, TestKind) == nullptr &&
              table.FindExtension(c.first, TestKind) == nullptr);
    }

    CHECK(registry.Remove("A") && !registry.Remove("A") && registry.Count() == 2);
    b.broken = false;
    AssetTypeHookTable table(env.allocator, env.types);
    Array<AssetTypeHookRegistration> tokens(env.allocator);
    REQUIRE(registry.RegisterAll(table, tokens));
    CHECK(tokens.Size() == 4 && table.FindExtension(b.second, TestKind) == &b &&
          table.FindExtension(c.second, TestKind) == &c &&
          table.FindExtension(a.first, TestKind) == nullptr);
}

// 호스트가 부르는 도우미는 서비스로 올린 목록을 쓴다. 서비스가 없는 호스트에서는 할 일이 없다.
TEST(AssetTypeHookSetRegistry_IsFoundAsAHostService) {
    AssetEnv env;
    REQUIRE(env.Ready());
    static constexpr ModuleTableRow Rows[] = {
        {"Probe",
         +[]() noexcept -> const ModuleEntry& {
             static constexpr ModuleEntry entry =
                 rocks::detail::MakeModuleEntry<DefaultModuleImplementation>("Probe");
             return entry;
         },
         nullptr, 0, LoadingPhase::None, false}};
    auto loader = ModuleLoader::TryCreate(env.allocator, ModuleTable(Rows));
    REQUIRE(loader);
    ModuleLoader& modules = *loader.Value();
    AssetTypeHookTable table(env.allocator, env.types);
    Array<AssetTypeHookRegistration> tokens(env.allocator);
    REQUIRE(RegisterPluginTypeHooks(modules, table, tokens));
    CHECK(tokens.IsEmpty());

    AssetTypeHookSetRegistry registry(env.allocator);
    HookSet a = MakeSet(0x201, false);
    REQUIRE(registry.Add("A", &HookSet::Register, &a));
    REQUIRE(modules.Services().Register(registry));
    REQUIRE(RegisterPluginTypeHooks(modules, table, tokens));
    CHECK(tokens.Size() == 2 && table.FindExtension(a.first, TestKind) == &a);
    CHECK(modules.Services().Unregister(registry));
}

TEST(AssetTypeHookSetRegistry_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetTypeHookSetRegistry registry(env.allocator);
    HookSet a = MakeSet(0x201, false);
    REQUIRE(registry.Add("A", &HookSet::Register, &a));
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetTypeHookTable table(failing, env.types);
        Array<AssetTypeHookRegistration> tokens(failing);
        failing.FailOnAttempt(attempt);
        auto registered = registry.RegisterAll(table, tokens);
        const bool triggered = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!triggered) {
            REQUIRE(registered);
            CHECK(tokens.Size() == 2);
            break;
        }

        CHECK(!registered && registered.Error() == ErrorCode::OutOfMemory && tokens.IsEmpty() &&
              table.FindExtension(a.first, TestKind) == nullptr);
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace asset_type_hook_set_registry_tests_file
