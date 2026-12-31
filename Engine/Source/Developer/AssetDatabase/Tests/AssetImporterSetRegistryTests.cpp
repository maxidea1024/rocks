#include "AssetDatabaseTestSupport.h"
#include "AssetImportTestSupport.h"

#include <AssetDatabase/AssetImporterSetRegistry.h>
#include <AssetDatabase/DisabledPluginImporters.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ToolPlugins.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Projects/ProjectPluginSet.h>
#include <TestSupport/NFailAllocator.h>

// 플러그인 임포터 묶음 목록 시험이다(Docs/Design/MeshEditor 10.12절 2): 더하기·빼기, 순서대로 등록,
// 실패한 묶음은 하나도 남기지 않고 나머지는 등록, 할당 실패. 켠 플러그인과 끈 플러그인의 묶음
// 가르기 (Docs/Design/BuildTargets 3.15절 BD68).
using namespace rocks;
namespace asset_importer_set_registry_tests_file {

using namespace rocks::asset_test;
using namespace rocks::import_test;

namespace {

// 임포터 둘을 등록하는 묶음이다. broken이면 둘째를 등록하지 않고 실패한다.
struct ImporterSet {
    ImporterSet(uint64 group, StringView first, StringView second, bool broken,
                Span<const StringView> extensions = {}) noexcept
        : one(Info(group, 1, first, extensions)), two(Info(group, 2, second)), broken(broken) {
    }

    static AssetImporterInfo Info(uint64 group, uint64 low, StringView name,
                                  Span<const StringView> extensions = {}) noexcept {
        AssetImporterInfo info = TestImporterInfo();
        info.id = Guid{group, low};
        info.name = name;
        info.extensions = extensions;
        return info;
    }

    static Result<void> Register(void* state, AssetImporterTable& table,
                                 Array<AssetImporterRegistration>& tokens) noexcept {
        auto& set = *static_cast<ImporterSet*>(state);
        AssetImporter* importers[] = {&set.one, &set.two};
        for (AssetImporter* importer : importers) {
            if (set.broken && importer == &set.two) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            auto token = table.Register(*importer);
            if (!token) {
                return Result<void>::Failure(token.Error());
            }

            if (auto kept = tokens.TryPushBack(rocks::Move(token.Value())); !kept) {
                return kept;
            }
        }

        return Result<void>::Success();
    }

    TestImporter one;
    TestImporter two;
    bool broken = false;
};

bool WriteFile(Allocator& allocator, StringView folder, StringView name, StringView text) noexcept {
    auto path = TryFormat(allocator, "{}/{}", folder, name);
    platform::File file;
    return path &&
           platform::MakeDirectoryTree(platform::PhysicalFileSystem(), folder.Data(),
                                       folder.ByteCount()) &&
           file.Open(platform::PhysicalFileSystem(), path.Value().View().Data(),
                     path.Value().View().ByteCount(), platform::FileOpenMode::CreateAlways) &&
           file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
}

// project의 플러그인 하나를 쓴다(모듈 이름은 `<name>Importer`).
bool WritePlugin(Allocator& allocator, StringView project, StringView name,
                 StringView title) noexcept {
    auto folder = TryFormat(allocator, "{}/Plugins/{}", project, name);
    auto file = TryFormat(allocator, "{}.rocksplugin", name);
    auto text = TryFormat(allocator,
                          "{{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", "
                          "\"friendlyName\": \"{}\", \"modules\": [ {{ \"name\": "
                          "\"{}Importer\", \"type\": \"Developer\" }} ] }}\n",
                          title, name);
    return folder && file && text &&
           WriteFile(allocator, folder.Value().View(), file.Value().View(), text.Value().View());
}

// On은 켜고 OffA·OffB는 끈 프로젝트를 해석한다.
bool ResolveProject(Allocator& allocator, StringView project, ProjectPluginSet& plugins) noexcept {
    ProjectLayout layout(allocator);
    return WriteFile(allocator, project, "Scene.rocksproject",
                     "{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": [ "
                     "{ \"name\": \"On\", \"enabled\": true } ] }\n") &&
           WritePlugin(allocator, project, "On", "On Files") &&
           WritePlugin(allocator, project, "OffA", "Off Files A") &&
           WritePlugin(allocator, project, "OffB", "Off Files B") &&
           layout.Initialize(project, StringView()) && ResolveToolPlugins(layout, plugins);
}

constexpr StringView SharedExtensions[] = {"shared"};

bool DisabledIs(const Optional<DisabledPluginImporter>& found, StringView importer,
                StringView plugin, StringView title) noexcept {
    return found.HasValue() && found->importer == importer && found->plugin == plugin &&
           found->pluginTitle == title;
}

} // namespace

TEST(AssetImporterSetRegistry_AddRemoveRegister) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetImporterSetRegistry registry(env.allocator);
    ImporterSet a(0x101, "A1", "A2", false);
    ImporterSet b(0x102, "B1", "B2", true);
    ImporterSet c(0x103, "C1", "C2", false);
    REQUIRE(registry.Add("A", &ImporterSet::Register, &a));
    REQUIRE(registry.Add("B", &ImporterSet::Register, &b));
    REQUIRE(registry.Add("C", &ImporterSet::Register, &c));
    CHECK(registry.Add("B", &ImporterSet::Register, &c).Error() == ErrorCode::AlreadyExists &&
          registry.Add("", &ImporterSet::Register, &c).Error() == ErrorCode::InvalidArgument &&
          registry.Add("D", nullptr, &c).Error() == ErrorCode::InvalidArgument &&
          registry.Count() == 3);

    // 가운데 묶음이 실패해도 나머지는 등록되고, 실패한 묶음의 첫 임포터도 남지 않는다.
    AssetImporterTable table(env.allocator, env.types);
    Array<AssetImporterRegistration> tokens(env.allocator);
    CHECK(registry.RegisterAll(table, tokens).Error() == ErrorCode::Unsupported);
    REQUIRE(table.Count() == 4 && tokens.Size() == 4);
    CHECK(&table.ImporterAt(0) == &a.one && &table.ImporterAt(1) == &a.two &&
          &table.ImporterAt(2) == &c.one && &table.ImporterAt(3) == &c.two &&
          table.FindByName("B1") == nullptr);

    // 빼도 이미 등록한 표는 그대로다. 남은 순서를 지킨다.
    CHECK(registry.Remove("A") && !registry.Remove("A") && registry.Count() == 2);
    CHECK(table.FindByName("A1") == &a.one);
    b.broken = false;
    AssetImporterTable second(env.allocator, env.types);
    Array<AssetImporterRegistration> secondTokens(env.allocator);
    REQUIRE(registry.RegisterAll(second, secondTokens));
    REQUIRE(second.Count() == 4);
    CHECK(&second.ImporterAt(0) == &b.one && &second.ImporterAt(2) == &c.one);
}

TEST(AssetImporterSetRegistry_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetImporterSetRegistry registry(env.allocator);
    ImporterSet a(0x101, "A1", "A2", false);
    REQUIRE(registry.Add("A", &ImporterSet::Register, &a));
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetImporterTable table(failing, env.types);
        Array<AssetImporterRegistration> tokens(failing);
        failing.FailOnAttempt(attempt);
        auto registered = registry.RegisterAll(table, tokens);
        const bool triggered = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!triggered) {
            REQUIRE(registered);
            CHECK(table.Count() == 2);
            break;
        }

        CHECK(!registered && registered.Error() == ErrorCode::OutOfMemory && table.Count() == 0 &&
              tokens.IsEmpty());
        ++failures;
    }

    CHECK(failures > 0);
}

// 켠 플러그인과 주인 없는 묶음은 표에, 끈 플러그인의 묶음은 따로 간다. 끈 플러그인 둘은 같은
// 확장자를 써도 된다. 실패한 끈 묶음은 빠지고 나머지는 그대로다.
TEST(AssetImporterSetRegistry_RegisterEnabledSplitsByPlugin) {
    AssetEnv env;
    REQUIRE(env.Ready());
    asset_database_test::TempProject root("importer-sets-by-plugin");
    REQUIRE(root.made);
    ProjectPluginSet plugins;
    REQUIRE(ResolveProject(env.allocator, root.Root(), plugins));

    AssetImporterSetRegistry registry(env.allocator);
    ImporterSet on(0x101, "On1", "On2", false);
    ImporterSet offA(0x102, "OffA1", "OffA2", false, SharedExtensions);
    ImporterSet offB(0x103, "OffB1", "OffB2", false, SharedExtensions);
    ImporterSet unowned(0x104, "Host1", "Host2", false);
    REQUIRE(registry.Add("OffAImporter", &ImporterSet::Register, &offA));
    REQUIRE(registry.Add("OnImporter", &ImporterSet::Register, &on));
    REQUIRE(registry.Add("OffBImporter", &ImporterSet::Register, &offB));
    REQUIRE(registry.Add("HostImporter", &ImporterSet::Register, &unowned));

    {
        AssetImporterTable table(env.allocator, env.types);
        Array<AssetImporterRegistration> tokens(env.allocator);
        DisabledPluginImporters disabled(env.allocator);
        REQUIRE(registry.RegisterEnabled(plugins, table, tokens, disabled));
        CHECK(table.Count() == 4 && table.FindByName("On1") == &on.one &&
              table.FindByName("Host2") == &unowned.two && table.FindByName("OffA1") == nullptr &&
              table.FindByExtension("shared") == nullptr);
        CHECK(disabled.Count() == 2);
        CHECK(DisabledIs(disabled.FindById(Guid{0x103, 2}), "OffB2", "OffB", "Off Files B"));
        CHECK(DisabledIs(disabled.FindByName("offa2"), "OffA2", "OffA", "Off Files A"));
        CHECK(DisabledIs(disabled.FindByExtension("SHARED"), "OffA1", "OffA", "Off Files A"));
        CHECK(!disabled.FindByName("On1").HasValue() &&
              !disabled.FindById(Guid{0x104, 1}).HasValue() &&
              !disabled.FindByExtension("other").HasValue());
    }

    // 끈 플러그인의 타입은 등록돼 있지 않아도 이름을 알린다. 켠 플러그인이면 오류다.
    {
        AssetImporterInfo info = ImporterSet::Info(0x105, 1, "Unknown1");
        info.outputType = TypeId{Guid{0xDEAD, 1}};
        info.optionsType = TypeId{Guid{0xDEAD, 2}};
        TestImporter unknown(info);
        const auto add = [](void* state, AssetImporterTable& table,
                            Array<AssetImporterRegistration>& tokens) noexcept -> Result<void> {
            auto token = table.Register(*static_cast<TestImporter*>(state));
            return token ? tokens.TryPushBack(rocks::Move(token.Value()))
                         : Result<void>::Failure(token.Error());
        };
        DisabledPluginImporters disabled(env.allocator);
        REQUIRE(disabled.Add("OffA", "Off Files A", add, &unknown));
        CHECK(DisabledIs(disabled.FindByName("Unknown1"), "Unknown1", "OffA", "Off Files A"));
        AssetImporterTable names(env.allocator);
        AssetImporterTable typed(env.allocator, env.types);
        auto named = names.Register(unknown);
        REQUIRE(named);
        CHECK(names.FindById(info.id) == &unknown && names.OutputType(unknown) == nullptr &&
              names.OptionsType(unknown) == nullptr);
        CHECK(typed.Register(unknown).Error() == ErrorCode::NotFound);
    }

    // 끈 묶음의 실패는 알림만 잃는다. 켠 묶음의 실패는 돌려준다.
    offA.broken = true;
    {
        AssetImporterTable table(env.allocator, env.types);
        Array<AssetImporterRegistration> tokens(env.allocator);
        DisabledPluginImporters disabled(env.allocator);
        CHECK(registry.RegisterEnabled(plugins, table, tokens, disabled));
        CHECK(disabled.Count() == 1 && !disabled.FindByName("OffA1").HasValue() &&
              table.Count() == 4);
    }

    on.broken = true;
    AssetImporterTable table(env.allocator, env.types);
    Array<AssetImporterRegistration> tokens(env.allocator);
    DisabledPluginImporters disabled(env.allocator);
    CHECK(registry.RegisterEnabled(plugins, table, tokens, disabled).Error() ==
          ErrorCode::Unsupported);
    CHECK(table.Count() == 2 && tokens.Size() == 2 && disabled.Count() == 1);
}

TEST(AssetImporterSetRegistry_RegisterEnabledAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    asset_database_test::TempProject root("importer-sets-allocation");
    REQUIRE(root.made);
    ProjectPluginSet plugins;
    REQUIRE(ResolveProject(env.allocator, root.Root(), plugins));
    AssetImporterSetRegistry registry(env.allocator);
    ImporterSet on(0x101, "On1", "On2", false);
    ImporterSet off(0x102, "OffA1", "OffA2", false, SharedExtensions);
    REQUIRE(registry.Add("OnImporter", &ImporterSet::Register, &on));
    REQUIRE(registry.Add("OffAImporter", &ImporterSet::Register, &off));

    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetImporterTable table(failing, env.types);
        Array<AssetImporterRegistration> tokens(failing);
        DisabledPluginImporters disabled(failing);
        failing.FailOnAttempt(attempt);
        auto registered = registry.RegisterEnabled(plugins, table, tokens, disabled);
        const bool triggered = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!triggered) {
            REQUIRE(registered);
            CHECK(table.Count() == 2 && disabled.Count() == 1);
            break;
        }

        CHECK(!registered && registered.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace asset_importer_set_registry_tests_file
