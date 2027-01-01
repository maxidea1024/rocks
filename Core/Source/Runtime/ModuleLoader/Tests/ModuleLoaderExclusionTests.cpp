#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/ModuleLoader.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/OsThread.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 테이블에서 모듈 빼기(Docs/Design/BuildTargets 3.13절 — ModuleLoader::TryExcludeModules)와 단계
// 모듈 목록(AppendPhaseModules)을 검사한다. 붙인 프로젝트 행의 거부와 뺀 뒤의 붙이기 거부는 실제
// 게임 모듈이 있는 manifest가 필요해 편집기 실행 확인이 본다.
namespace module_loader_exclusion_tests_file {

namespace {

constexpr usize RowCount = 5;
constexpr const char* RowNames[RowCount] = {"Core", "Shared", "Tools", "ToolsEditor", "Late"};

template <usize Index>
const ModuleEntry& Entry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>(RowNames[Index]);
    return entry;
}

constexpr const char* CoreOnly[] = {"Core"};
constexpr const char* CoreTools[] = {"Core", "Tools"};
constexpr const char* SharedOnly[] = {"Shared"};

// Core ← Shared ← Late, Core ← Tools ← ToolsEditor다.
constexpr ModuleTableRow Rows[RowCount] = {
    {"Core", &Entry<0>, nullptr, 0, LoadingPhase::EarliestPossible, false},
    {"Shared", &Entry<1>, CoreOnly, 1, LoadingPhase::Default, false},
    {"Tools", &Entry<2>, CoreOnly, 1, LoadingPhase::Default, false},
    {"ToolsEditor", &Entry<3>, CoreTools, 2, LoadingPhase::PostEngineInit, false},
    {"Late", &Entry<4>, SharedOnly, 1, LoadingPhase::PostEngineInit, false},
};

UniquePtr<ModuleLoader> MakeLoader(Allocator& allocator) noexcept {
    auto created = ModuleLoader::TryCreate(allocator, ModuleTable(Rows));
    if (!created) {
        return {};
    }

    return Move(created.Value());
}

bool PhaseIs(const ModuleLoader& loader, Allocator& allocator, LoadingPhase phase,
             Span<const StringView> expected) noexcept {
    Array<StringView> names(allocator);
    if (!loader.AppendPhaseModules(phase, names) || names.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (names[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// 뺀 모듈은 없던 것과 같고, 남은 모듈은 의존까지 그대로 시작한다. 여러 번 나누어 뺄 수 있다.
TEST(ModuleLoaderExclusion_RemovesRowsAndKeepsTheRest) {
    SystemAllocator allocator;
    {
        UniquePtr<ModuleLoader> loader = MakeLoader(allocator);
        REQUIRE(loader);
        const StringView ordered[] = {"ToolsEditor", "Late"};
        CHECK(PhaseIs(*loader, allocator, LoadingPhase::PostEngineInit,
                      Span<const StringView>(ordered)));
        CHECK(PhaseIs(*loader, allocator, LoadingPhase::None, Span<const StringView>()));

        // 모르는 이름은 건너뛴다.
        const StringView unknown[] = {"NotBuilt"};
        const auto none = loader->TryExcludeModules(unknown);
        REQUIRE(none);
        CHECK(none.Value() == 0 && loader->ModuleCount() == RowCount);

        const StringView editor[] = {"ToolsEditor", "NotBuilt"};
        const auto first = loader->TryExcludeModules(editor);
        REQUIRE(first);
        CHECK(first.Value() == 1 && loader->ModuleCount() == 4);
        const StringView tools[] = {"Tools"};
        const auto second = loader->TryExcludeModules(tools);
        REQUIRE(second);
        CHECK(second.Value() == 1 && loader->ModuleCount() == 3);
        CHECK(!loader->State("Tools").HasValue() && !loader->State("ToolsEditor").HasValue());
        CHECK(loader->Load("Tools").code == ModuleLoadCode::NotFound);
        const StringView remaining[] = {"Late"};
        CHECK(PhaseIs(*loader, allocator, LoadingPhase::PostEngineInit,
                      Span<const StringView>(remaining)));

        CHECK(loader->StartPhase(LoadingPhase::EarliestPossible).IsOk());
        CHECK(loader->Load("Late").IsOk());
        CHECK(loader->IsStarted("Core") && loader->IsStarted("Shared"));
        // 시작한 뒤에는 바꿀 수 없다.
        const StringView shared[] = {"Late"};
        CHECK(loader->TryExcludeModules(shared).Error() == ErrorCode::Busy);
        CHECK(loader->IsStarted("Late"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 거부하면 테이블은 그대로다: 남는 모듈이 기대는 모듈, 남는 행이 없는 빼기, 다른 스레드.
TEST(ModuleLoaderExclusion_RefusalsKeepTheTable) {
    SystemAllocator allocator;
    UniquePtr<ModuleLoader> loader = MakeLoader(allocator);
    REQUIRE(loader);
    const StringView needed[] = {"Tools"};
    CHECK(loader->TryExcludeModules(needed).Error() == ErrorCode::DependencyFailed);
    const StringView all[] = {"Core", "Shared", "Tools", "ToolsEditor", "Late"};
    CHECK(loader->TryExcludeModules(all).Error() == ErrorCode::InvalidArgument);

    struct OffThread {
        ModuleLoader* loader;
        ErrorCode error = ErrorCode::None;
    } off{.loader = loader.Get()};
    REQUIRE(rocks::test::RunOnOsThread(
        [](void* context) noexcept {
            auto& state = *static_cast<OffThread*>(context);
            const StringView late[] = {"Late"};
            state.error = state.loader->TryExcludeModules(late).Error();
        },
        &off));
    CHECK(off.error == ErrorCode::WrongThread);
    CHECK(loader->ModuleCount() == RowCount);
    CHECK(loader->Load("ToolsEditor").IsOk());
}

// 할당이 어디서 실패해도 테이블은 그대로이고 다시 부르면 된다.
TEST(ModuleLoaderExclusion_AllocationFailures) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        UniquePtr<ModuleLoader> loader = MakeLoader(failing);
        REQUIRE(loader);
        const StringView tools[] = {"Tools", "ToolsEditor"};
        failing.FailOnAttempt(attempt);
        const auto excluded = loader->TryExcludeModules(tools);
        const bool triggered = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!triggered) {
            REQUIRE(excluded);
            CHECK(excluded.Value() == 2);
            break;
        }

        CHECK(excluded.Error() == ErrorCode::OutOfMemory && loader->ModuleCount() == RowCount);
        CHECK(loader->TryExcludeModules(tools).IsOk() && loader->ModuleCount() == 3);
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace module_loader_exclusion_tests_file
