#include "SettingsEditorTestFixture.h"

#include "../Private/SettingsSessionHost.h"

#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>

// 설정 세션 수명 시험이다(Docs/Design/RocksStrata 31장 세부 11): 셸 재료가 없으면 NotFound,
// 패널마다 참조를 세고 마지막 Release에 세션·형식 등록부를 내림, 다시 쥐면 새 세션, Shutdown은 참조
// 수와 무관하게 내림. 로더는 형식 없는 모듈 하나의 표다(형식 등록부는 비고 카탈로그 절은 모두
// available이 아니다 — 세션은 시작한다).
namespace settings_session_host_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::settings_editor_test;

namespace {

// 형식 없는 모듈 하나다(로더 표는 비어 있을 수 없다).
const ModuleEntry& HostProbeEntry() noexcept {
    static constexpr ModuleEntry entry =
        ::rocks::detail::MakeModuleEntry<::rocks::DefaultModuleImplementation>("SettingsHostProbe");
    return entry;
}

constexpr ModuleTableRow HostProbeRows[] = {
    {"SettingsHostProbe", &HostProbeEntry, nullptr, 0, LoadingPhase::Default},
};

UniquePtr<ModuleLoader> MakeProbeLoader(Allocator& allocator) noexcept {
    auto created = ModuleLoader::TryCreate(allocator, ModuleTable(HostProbeRows));
    CHECK(created);
    return created ? Move(created.Value()) : UniquePtr<ModuleLoader>();
}

} // namespace

TEST(SettingsSessionHost_NeedsSettingsAndModules) {
    SettingsFixture fixture;
    SettingsSections sections(fixture.allocator);
    SettingsSessionHost host(fixture.allocator, sections, platform::PhysicalFileSystem());
    UniquePtr<ModuleLoader> loader = MakeProbeLoader(fixture.allocator);
    REQUIRE(loader != nullptr);
    CHECK(host.Acquire(nullptr, loader.Get()).Error() == ErrorCode::NotFound);
    CHECK(host.Acquire(fixture.config.Get(), nullptr).Error() == ErrorCode::NotFound);
    CHECK(host.Session() == nullptr);
    CHECK(host.Users() == 0);
    host.Release();
    CHECK(host.Users() == 0);
}

TEST(SettingsSessionHost_CountsUsersAndShutsDown) {
    SettingsFixture fixture;
    SettingsSections sections(fixture.allocator);
    UniquePtr<ModuleLoader> loader = MakeProbeLoader(fixture.allocator);
    REQUIRE(loader != nullptr);
    SettingsSessionHost host(fixture.allocator, sections, platform::PhysicalFileSystem());

    auto first = host.Acquire(fixture.config.Get(), loader.Get());
    REQUIRE(first);
    REQUIRE(first.Value() != nullptr);
    CHECK(first.Value()->IsStarted());
    auto second = host.Acquire(fixture.config.Get(), loader.Get());
    REQUIRE(second);
    CHECK(second.Value() == first.Value());
    CHECK(host.Users() == 2);
    CHECK(loader->TypeRegistrarCount() == 1);
    // 로더 모듈에 형식이 없어 설정 struct 형식이 없다 — 절은 있으나 열 수 없다(필드를 모르므로 노출
    // 필드 없는 SettingsProbeHidden도 절이 있다 — 31장 세부 1).
    CHECK(first.Value()->Catalog().Sections().Size() == 4);
    CHECK(first.Value()->Open(GeneratedType<world_fixture::SettingsProbeEditor>::Id()).Error() ==
          ErrorCode::NotFound);

    host.Release();
    CHECK(host.Users() == 1);
    CHECK(host.Session() == first.Value());
    host.Release();
    CHECK(host.Users() == 0);
    CHECK(host.Session() == nullptr);
    CHECK(loader->TypeRegistrarCount() == 0);

    // 다시 쥐면 새로 만든다. Shutdown은 참조 수와 무관하게 내린다.
    auto again = host.Acquire(fixture.config.Get(), loader.Get());
    REQUIRE(again);
    CHECK(host.Users() == 1);
    CHECK(loader->TypeRegistrarCount() == 1);
    host.Shutdown();
    CHECK(host.Session() == nullptr);
    CHECK(host.Users() == 0);
    CHECK(loader->TypeRegistrarCount() == 0);
}

} // namespace settings_session_host_tests_file
