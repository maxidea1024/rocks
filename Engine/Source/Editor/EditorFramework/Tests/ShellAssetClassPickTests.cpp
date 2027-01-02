#include "../../../Developer/ToolElements/Tests/DialogTestBench.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellAssetEditing.h"
#include "../Private/Shell/ShellAssetKinds.h"

#include <Abilities/AbilitiesModule.h>
#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityDefinition.h>
#include <AbilitiesTestFixtures/AbilitiesTestFixtures.module.generated.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 클래스를 먼저 고르는 셸 종류의 만들기 시험이다(Docs/Design/RocksStrata 33.12절 16): 메뉴에서
// 시작하면 고르는 창이 뜨고, 고르면 이름 짓기가 시작되며, 만든 에셋의 필드에 고른 클래스가 든다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_asset_class_pick_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::AssetKindRegistry;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;
using editor::ShellAssetBrowsing;
using editor::ShellAssetEditing;
using editor::ShellAssetKinds;
using editor::ShellExtensions;

namespace {

// 이름 짓기 요청을 받아 두는 Asset Browser다.
class NamingProvider final : public editor::AssetBrowsingProvider {
public:
    explicit NamingProvider(Allocator& allocator) noexcept : folder(allocator), name(allocator) {
    }

    Result<void> SelectedAssets(Array<AssetId>&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ShowAssets(Span<const AssetId>) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeginCreate(editor::AssetInlineCreateArgs&& args) noexcept override {
        ++requests;
        type = args.type;
        create = Move(args.create);
        auto kept = folder.TryAssign(args.folder);
        return kept ? name.TryAssign(args.name) : Move(kept);
    }

    String folder;
    String name;
    TypeId type{};
    editor::AssetCreator create;
    uint32 requests = 0;
};

struct ClassPickBench {
    ClassPickBench() noexcept
        : scene(env, "shell-class-pick", "shell-class-pick-engine"), extensions(env.allocator),
          browsing(env.allocator), provider(env.allocator), registry(env.allocator, &env.types),
          kinds(env.allocator) {
        if (!env.Ready() || !RegisterWorldIntegrationTypes(env.modules) ||
            !RegisterAbilitiesTypes(env.modules) ||
            !generated::AbilitiesTestFixtures::RegisterModuleTypes(env.modules) ||
            !scene.Prepare(env, nullptr) || !scene.Open(env) || !dialogs.Make()) {
            return;
        }

        browsing.SetPickerSource(&extensions, {.allocator = &env.allocator,
                                               .assets = &scene.session,
                                               .types = &env.types,
                                               .shaper = dialogs.owner.shaper});
        ready = browsing.AddProvider(provider, nullptr, StringView()).IsOk();
    }

    ~ClassPickBench() noexcept {
        provider.create = {};
        kinds.Reset();
        browsing.RemoveProvider(provider);
        browsing.SetPickerSource(nullptr, {});
    }

    // 능력 정의의 만들기를 시작한다. 없으면 거짓이다.
    bool Start() noexcept {
        for (const AssetKindRegistry::Creation& creation : registry.Creations()) {
            if (creation.desc.type == GeneratedType<AbilityDefinition>::Id()) {
                creation.desc.begin.Execute(
                    {.owner = *dialogs.opener, .browsing = browsing, .folder = "/Game/Skills"});
                return true;
            }
        }

        return false;
    }

    // 닫힌 정의를 열어 고른 능력을 읽고 다시 닫는다.
    TypeId SavedAbility(AssetId id) noexcept {
        EditorPackageSet& set = scene.session.Packages();
        auto package = set.Open(id);
        if (!package) {
            return TypeId{};
        }

        TypeId saved{};
        {
            ObjectRegistry& objects = set.Registry();
            auto object = objects.FindChild(objects.OwnerAccess(), package.Value(), StringView());
            if (object) {
                auto borrowed =
                    objects.Resolve<AbilityDefinition>(objects.OwnerAccess(), object.Value());
                if (borrowed) {
                    auto value = borrowed.Value().Get();
                    saved = value ? value.Value()->ability.Id() : TypeId{};
                }
            }
        }

        return set.Close(id) ? saved : TypeId{};
    }

    AssetEnv env;
    SessionScene scene;
    ui::DialogBench dialogs;
    ShellExtensions extensions;
    ShellAssetBrowsing browsing;
    NamingProvider provider;
    AssetKindRegistry registry;
    ShellAssetKinds kinds;
    bool ready = false;
};

} // namespace

TEST(ShellAssetKinds_ClassPickNamesAndWritesTheClass) {
    ClassPickBench bench;
    REQUIRE(bench.ready);
    EditorLevelSessionConfig levelConfig;
    levelConfig.assets = &bench.scene.session;
    levelConfig.types = &bench.env.types;
    EditorLevelSession levels(bench.env.allocator, levelConfig);
    ShellAssetEditing editing(bench.env.allocator, bench.scene.session, levels);
    REQUIRE(editing.Start());
    REQUIRE(bench.kinds.Register(bench.registry, bench.env.types, &editing));
    const TypeId definition = GeneratedType<AbilityDefinition>::Id();
    // 클래스 없이 만드는 길은 없다.
    CHECK(!bench.registry.CanCreate(definition));

    // 취소하면 이름 짓기가 시작되지 않는다.
    REQUIRE(bench.Start() && bench.dialogs.DialogFrame());
    REQUIRE(bench.dialogs.Key(input::Key::Escape));
    CHECK(bench.provider.requests == 0);

    REQUIRE(bench.dialogs.DialogFrame() && bench.Start() && bench.dialogs.DialogFrame());
    REQUIRE(bench.dialogs.Key(input::Key::Down) && bench.dialogs.DialogFrame());
    REQUIRE(bench.dialogs.Key(input::Key::Enter));
    REQUIRE(bench.provider.requests == 1 && bench.provider.create.IsBound());
    CHECK(bench.provider.folder.View() == "/Game/Skills" &&
          bench.provider.name.View() == "NewAbilityDefinition" &&
          bench.provider.type == definition);

    auto made = bench.provider.create.Execute({.path = "/Game/Skills/Slash", .type = definition});
    REQUIRE(made);
    const TypeId saved = bench.SavedAbility(made.Value());
    CHECK(!(saved == TypeId{}));
    const auto isAbility = bench.env.types.IsA(saved, GeneratedType<Ability>::Id());
    CHECK(isAbility && isAbility.Value());

    // 등록이 놓이면 고르던 것도 끝난다.
    REQUIRE(bench.dialogs.DialogFrame() && bench.Start() && bench.dialogs.DialogFrame());
    bench.kinds.Reset();
    REQUIRE(bench.dialogs.Key(input::Key::Down) && bench.dialogs.Key(input::Key::Enter));
    CHECK(bench.provider.requests == 1);
}

} // namespace shell_asset_class_pick_tests_file

#endif
