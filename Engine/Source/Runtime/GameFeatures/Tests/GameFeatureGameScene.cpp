#include "GameFeatureGameScene.h"

#include "../../ModularGameplay/Tests/ActorExtensionTestSupport.h"
#include "../Private/GameFeatureSettings.h"

#include <AssetTestFixtures/AssetTestFixtures.module.generated.h>
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <GameFeatures/GameFeatureActionAddComponents.generated.h>
#include <GameFeatures/GameFeatureActionAddComponents.h>
#include <GameFeatures/GameFeatureActionAddInputContexts.generated.h>
#include <GameFeatures/GameFeatureActionAddInputContexts.h>
#include <GameFeatures/GameFeatureActionAddScripts.generated.h>
#include <GameFeatures/GameFeatureActionAddScripts.h>
#include <GameFeatures/GameFeatureDeactivation.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <GameFeatures/GameFeaturesModule.h>
#include <GameFeaturesTestFixtures/GameFeaturesTestFixtures.module.generated.h>
#include <Gameplay/GameInstance.generated.h>
#include <InputActions/InputActionsModule.h>
#include <InputActions/InputContext.generated.h>
#include <ModularGameplay/ActorExtensionSubsystem.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/Thread.h>
#include <stdio.h>

namespace rocks::game_feature_test {
namespace {

// 기능 데이터 패키지의 첫 id다. 장면의 에셋(1·2·3)과 겹치지 않는다.
constexpr uint64 FirstFeatureId = 100;
// Reach가 돌리는 프레임 수의 상한이다.
constexpr uint32 ReachFrames = 64;

constexpr PluginResolveContext ContextOf(DescriptorTargetType target) noexcept {
    return PluginResolveContext{.targetType = target,
                                .platform = DescriptorPlatform::Windows,
                                .configuration = DescriptorConfiguration::Development};
}

StringView HookWord(FeatureLog::Hook hook) noexcept {
    switch (hook) {
    case FeatureLog::Hook::Create:
        return "+make";
    case FeatureLog::Hook::Registering:
        return "+reg";
    case FeatureLog::Hook::Unregistering:
        return "-reg";
    case FeatureLog::Hook::Loading:
        return "+load";
    case FeatureLog::Hook::Unloading:
        return "-load";
    case FeatureLog::Hook::Activating:
        return "+on";
    case FeatureLog::Hook::Deactivating:
        return "-on";
    case FeatureLog::Hook::InstanceAdded:
        return "+join:";
    case FeatureLog::Hook::InstanceRemoved:
        return "-join:";
    case FeatureLog::Hook::InstanceNetModeChanged:
        return "~net:";
    case FeatureLog::Hook::WorldAdded:
        return "+world:";
    case FeatureLog::Hook::WorldRemoved:
        return "-world:";
    case FeatureLog::Hook::PlayerJoined:
        return "+player";
    default:
        return "-make";
    }
}

Result<void> RegisterFeatureGameTypes(ModuleRegistration& modules) noexcept {
    if (auto assets = generated::AssetTestFixtures::RegisterModuleTypes(modules); !assets) {
        return assets;
    }

    return generated::GameFeaturesTestFixtures::RegisterModuleTypes(modules);
}

} // namespace

// --- 기록 ---

void FeatureLog::Add(StringView word) noexcept {
    REQUIRE(text_.IsEmpty() || text_.TryAppend(" "));
    REQUIRE(text_.TryAppend(word));
}

Result<void> FeatureLog::OnFeatureHook(Hook hook, StringView feature, StringView label,
                                       const Context& context) noexcept {
    if (context.world != nullptr) {
        CHECK(context.instance->CurrentWorld() == context.world);
        if (!worlds) {
            return Result<void>::Success();
        }

        lastWorld = context.world;
        lastPlayer = context.playerController;
    }

    StringView detail;
    if (hook == Hook::WorldAdded || hook == Hook::WorldRemoved) {
        detail = context.world->Name();
    } else if (context.instance != nullptr && context.world == nullptr) {
        detail = NetModeName(context.instance->GetNetMode());
    }

    StringBuilder<> who(allocator_);
    StringBuilder<> word(allocator_);
    CHECK(who.TryAppendFormat("{}.{}", feature, label));
    CHECK(word.TryAppendFormat("{}{}{}", who.View(), HookWord(hook), detail));
    Add(word.View());
    if (hook == Hook::Deactivating) {
        CHECK(context.deactivation->Feature() == feature);
        // 이유 없이는 붙잡지 못한다.
        CHECK(context.deactivation->Hold("").Error() == ErrorCode::InvalidArgument);
        if (who.View() == holdAt || holdAt == "*") {
            auto hold = context.deactivation->Hold(who.View());
            CHECK(hold && hold.Value().IsValid() && holds.TryPushBack(Move(hold.Value())));
        }
    }

    if (onHook) {
        onHook(hook, who.View());
    }

    return failure != ErrorCode::None && hook == failHook && who.View() == failAt
               ? Result<void>::Failure(failure)
               : Result<void>::Success();
}

bool FeatureLog::Took(StringView expected) noexcept {
    const bool same = text_.View() == expected;
    if (!same) {
        printf("expected: %.*s\n  actual: %.*s\n", static_cast<int>(expected.ByteCount()),
               expected.Data(), static_cast<int>(text_.View().ByteCount()), text_.View().Data());
    }

    text_.Clear();
    return same;
}

GameFeatureCallback FeatureLog::Answer(StringView tag) noexcept {
    auto made = GameFeatureCallback::TryCreate(allocator_, [this,
                                                            tag](Result<void> result) noexcept {
        StringBuilder<> word(allocator_);
        REQUIRE(word.TryAppendFormat("{}:{}", tag, result ? "ok" : ErrorCodeName(result.Error())));
        Add(word.View());
    });
    CHECK(made);
    return made ? Move(made.Value()) : GameFeatureCallback();
}

// --- 장면 ---

FeatureGame::FeatureGame(const char* tag) noexcept
    : disk(tag), log(disk.env.allocator), settings(test::config::DevelopmentRules()),
      definitions_(disk.env.allocator), files_(disk.env.allocator),
      inputContexts_(disk.env.allocator), warm_(disk.env.allocator),
      extensionTypes_(disk.env.allocator) {
    typesReady_ = disk.env.Ready() && input::RegisterInputActionsTypes(disk.env.modules) &&
                  RegisterGameFeaturesTypes(disk.env.modules) &&
                  generated::GameFeaturesTestFixtures::RegisterModuleTypes(disk.env.modules) &&
                  test::actor_extension::RegisterExtensionTypes(disk.env.types, extensionTypes_);
    static const GameInstanceSubsystemType subsystems[] = {ActorExtensionSubsystem::Type(),
                                                           GameFeatureInstance::Type()};
    game.subsystems = subsystems;
    game.timeStep = {1.0 / 60.0, 0.25, 8};
    game.defaultMap.name = "Harbor";
    game.defaultMap.populateContext = this;
    game.defaultMap.populate = [](World& world, PreparedLevel*, void* context) noexcept {
        FeatureGame& scene = *static_cast<FeatureGame*>(context);
        if (scene.onPopulate) {
            scene.onPopulate(world);
        }

        return Result<void>::Success();
    };
    game_feature_fixture::SetTestFeatureProbe(&log);
}

FeatureGame::~FeatureGame() {
    CHECK(Stop());
    game_feature_fixture::SetTestFeatureProbe(nullptr);
    for (usize index = extensionTypes_.Size(); index-- > 0;) {
        CHECK(disk.env.types.Unregister(extensionTypes_[index]));
    }
}

FeatureGame::Definition* FeatureGame::AddDefinition(StringView name, StringView needs) noexcept {
    auto added = definitions_.TryEmplaceBack(disk.env.allocator);
    if (!typesReady_ || !added || !added.Value()->name.TryAssign(name) ||
        !added.Value()->needs.TryAssign(needs)) {
        return nullptr;
    }

    added.Value()->id = FirstFeatureId + definitions_.Size();
    return added.Value();
}

bool FeatureGame::AddPlugin(StringView name, StringView needs) noexcept {
    return AddDefinition(name, needs) != nullptr;
}

GameFeatureData* FeatureGame::Add(StringView name, StringView needs, StringView labels,
                                  StringView initial) noexcept {
    using Action = game_feature_fixture::TestFeatureAction;
    Definition* made = AddDefinition(name, needs);
    if (made == nullptr || !made->initial.TryAssign(initial)) {
        return nullptr;
    }

    // 장면이 쿠킹할 때 source에 같은 id의 패키지를 만들므로 데이터는 target에 둔다.
    ObjectRegistry& registry = *disk.env.target;
    auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(made->id),
                              PackageKind::Cooked);
    if (!package) {
        return nullptr;
    }

    made->isFeature = true;
    made->hasData = true;
    made->package = Move(package.Value());
    made->data = asset_test::Make<GameFeatureData>(registry, TypeIdOf<GameFeatureData>(),
                                                   made->package.Handle(), "");
    for (usize index = 0; index < labels.ByteCount(); ++index) {
        const StringView label = labels.SliceBytes(index, 1);
        const ObjectHandle action =
            asset_test::Make<Action>(registry, TypeIdOf<Action>(), made->data, label);
        const bool named =
            !action.IsNull() &&
            asset_test::WithBorrow<Action>(registry, action, [&](Action& value) noexcept {
                return static_cast<bool>(value.label.TryAssign(label));
            });
        if (!named || !Link(*made, action)) {
            return nullptr;
        }
    }

    return asset_test::Pointer<GameFeatureData>(registry, made->data);
}

FeatureGame::Definition* FeatureGame::FindDefinition(StringView name) noexcept {
    for (Definition& definition : definitions_) {
        if (definition.name.View() == name) {
            return &definition;
        }
    }

    return nullptr;
}

bool FeatureGame::Link(Definition& definition, ObjectHandle action) noexcept {
    ObjectRegistry& registry = *disk.env.target;
    return asset_test::WithBorrow<GameFeatureData>(
        registry, definition.data, [&](GameFeatureData& value) noexcept {
            return static_cast<bool>(registry.InsertReferenceAt(registry.OwnerAccess(),
                                                                definition.data, value.actions,
                                                                value.actions.Size(), action));
        });
}

bool FeatureGame::AddComponents(StringView name,
                                Span<const GameFeatureComponentEntry> entries) noexcept {
    using Action = GameFeatureActionAddComponents;
    ObjectRegistry& registry = *disk.env.target;
    Definition* const definition = FindDefinition(name);
    if (definition == nullptr) {
        return false;
    }

    const ObjectHandle action =
        asset_test::Make<Action>(registry, TypeIdOf<Action>(), definition->data, "Components");
    return !action.IsNull() &&
           asset_test::WithBorrow<Action>(registry, action,
                                          [&](Action& value) noexcept {
                                              return static_cast<bool>(
                                                  value.components.TryAppend(entries));
                                          }) &&
           Link(*definition, action);
}

bool FeatureGame::AddInputContext(uint64 id, bool counted) noexcept {
    ObjectRegistry& registry = *disk.env.target;
    auto package =
        NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id), PackageKind::Cooked);
    auto added = inputContexts_.TryEmplaceBack(disk.env.allocator);
    if (id < FirstInputContextId || !package || !added) {
        return false;
    }

    added.Value()->id = id;
    added.Value()->package = Move(package.Value());
    const ObjectHandle asset = asset_test::Make<input::InputContext>(
        registry, TypeIdOf<input::InputContext>(), added.Value()->package.Handle(), "");
    return !asset.IsNull() &&
           asset_test::WithBorrow<input::InputContext>(
               registry, asset, [counted](input::InputContext& value) noexcept {
                   if (counted) {
                       value.data.registrationTracking =
                           input::ContextRegistrationTracking::CountRegistrations;
                   }

                   return true;
               });
}

bool FeatureGame::AddInputContexts(StringView name, Span<const InputEntry> entries) noexcept {
    using Action = GameFeatureActionAddInputContexts;
    ObjectRegistry& registry = *disk.env.target;
    Definition* const definition = FindDefinition(name);
    if (definition == nullptr) {
        return false;
    }

    const ObjectHandle action =
        asset_test::Make<Action>(registry, TypeIdOf<Action>(), definition->data, "Input");
    if (action.IsNull()) {
        return false;
    }

    Array<uint64> ids(disk.env.allocator);
    const bool filled =
        asset_test::WithBorrow<Action>(registry, action, [&](Action& value) noexcept {
            for (const InputEntry& entry : entries) {
                GameFeatureInputContextEntry made(disk.env.allocator);
                made.priority = entry.priority;
                made.registerWithSettings = entry.registerWithSettings;
                if (!made.context.TryAssign(asset_test::FixedId(entry.context), "") ||
                    !value.contexts.TryPushBack(Move(made)) || !ids.TryPushBack(entry.context)) {
                    return false;
                }
            }

            return true;
        });
    return filled && Bundle(name, "Client", ids.View()) && Link(*definition, action);
}

bool FeatureGame::AddScripts(StringView name, Span<const GameFeatureScriptEntry> entries) noexcept {
    using Action = GameFeatureActionAddScripts;
    ObjectRegistry& registry = *disk.env.target;
    Definition* const definition = FindDefinition(name);
    if (definition == nullptr) {
        return false;
    }

    const ObjectHandle action =
        asset_test::Make<Action>(registry, TypeIdOf<Action>(), definition->data, "Scripts");
    return !action.IsNull() &&
           asset_test::WithBorrow<Action>(registry, action,
                                          [&](Action& value) noexcept {
                                              return static_cast<bool>(
                                                  value.scripts.TryAppend(entries));
                                          }) &&
           Link(*definition, action);
}

bool FeatureGame::AddFile(StringView plugin, StringView path, StringView text) noexcept {
    auto added = files_.TryEmplaceBack(disk.env.allocator);
    for (const StringView part : {StringView("Shop/Plugins/"), plugin, StringView("/"), path}) {
        if (!added || !added.Value()->path.TryAppend(part)) {
            return false;
        }
    }

    return added.Value()->text.TryAssign(text).IsOk();
}

void FeatureGame::OmitData(StringView name) noexcept {
    for (Definition& definition : definitions_) {
        definition.hasData = definition.hasData && definition.name.View() != name;
    }
}

bool FeatureGame::Bundle(StringView name, StringView bundle, Span<const uint64> ids) noexcept {
    for (Definition& definition : definitions_) {
        if (definition.name.View() != name) {
            continue;
        }

        auto added = definition.bundles.TryEmplaceBack(disk.env.allocator);
        return added && added.Value()->name.TryAssign(bundle) && added.Value()->ids.TryAppend(ids);
    }

    return false;
}

game_feature_fixture::TestFeatureAction* FeatureGame::Action(GameFeatureData& data,
                                                             usize index) noexcept {
    return asset_test::Pointer<game_feature_fixture::TestFeatureAction>(*disk.env.target,
                                                                        data.actions[index]);
}

bool FeatureGame::WriteProject() noexcept {
    Allocator& allocator = disk.env.allocator;
    StringBuilder<> project(allocator);
    if (!tree_.ready || !tree_.MakeDirectory("Shop") ||
        !project.TryAppend(R"({ "fileVersion": 1, "engineVersion": "0.1", )"
                           R"("targetPlatforms": ["Windows"], "plugins": [)")) {
        return false;
    }

    for (usize index = 0; index < definitions_.Size(); ++index) {
        const Definition& definition = definitions_[index];
        StringBuilder<> folder(allocator);
        StringBuilder<> file(allocator);
        StringBuilder<> body(allocator);
        if (!project.TryAppendFormat("{}{{ \"name\": \"{}\", \"enabled\": true }}",
                                     index == 0 ? "" : ", ", definition.name.View()) ||
            !folder.TryAppendFormat("Shop/Plugins/{}", definition.name.View()) ||
            !file.TryAppendFormat("{}/{}.rocksplugin", folder.View(), definition.name.View()) ||
            !body.TryAppendFormat("{{\"fileVersion\": 1, \"version\": 1, \"versionName\": "
                                  "\"1\", \"friendlyName\": \"{}\", \"plugins\": [",
                                  definition.name.View())) {
            return false;
        }

        StringView rest = definition.needs.View();
        for (bool first = true; !rest.IsEmpty(); first = false) {
            StringView one = rest;
            StringView after;
            (void)rest.Split(",", one, after);
            rest = after;
            if (!body.TryAppendFormat("{}{{ \"name\": \"{}\", \"enabled\": true }}",
                                      first ? "" : ", ", one)) {
                return false;
            }
        }

        if (!body.TryAppend("]") ||
            (definition.isFeature &&
             !body.TryAppendFormat(", \"gameFeature\": {{ \"initialState\": \"{}\" }}",
                                   definition.initial.View())) ||
            !body.TryAppend("}") || !tree_.MakeDirectory(folder.View()) ||
            !tree_.Write(file.View(), body.View())) {
            return false;
        }
    }

    for (const PluginFile& file : files_) {
        StringView folder;
        StringView name;
        if (!file.path.View().Split("/", folder, name, StringComparison::CaseSensitive,
                                    StringSearchDirection::FromEnd) ||
            !tree_.MakeDirectory(folder) || !tree_.Write(file.path.View(), file.text.View())) {
            return false;
        }
    }

    return project.TryAppend("] }") && tree_.Write("Shop/Shop.rocksproject", project.View());
}

bool FeatureGame::DependOnBundles(const Definition& definition,
                                  CookedManifestEntry& entry) noexcept {
    for (const Definition::BundleOf& bundle : definition.bundles) {
        for (const uint64 id : bundle.ids) {
            const AssetId asset = asset_test::FixedId(id);
            // 의존은 AssetId 오름차순이다.
            usize at = 0;
            while (at < entry.dependencies.Size() &&
                   entry.dependencies[at].asset.value.low < asset.value.low) {
                ++at;
            }

            if (at < entry.dependencies.Size() && entry.dependencies[at].asset == asset) {
                continue;
            }

            if (!entry.dependencies.TryInsert(
                    CookedManifestDependency{asset, PackageDependencyKind::Soft}, at)) {
                return false;
            }
        }
    }

    return true;
}

bool FeatureGame::WriteAssets() noexcept {
    Allocator& allocator = disk.env.allocator;
    for (Definition& definition : definitions_) {
        if (!definition.hasData) {
            continue;
        }

        definition.cooked = asset_test::Write(
            allocator, *disk.env.target, definition.package.Handle(), asset_test::CookedOptions());
        if (definition.cooked.IsEmpty()) {
            return false;
        }

        disk.scene.Add(definition.id).cookedPackage = definition.cooked.View();
    }

    for (InputContextAsset& context : inputContexts_) {
        context.cooked = asset_test::Write(allocator, *disk.env.target, context.package.Handle(),
                                           asset_test::CookedOptions());
        if (context.cooked.IsEmpty()) {
            return false;
        }

        disk.scene.Add(context.id).cookedPackage = context.cooked.View();
    }

    if (!disk.Write(false)) {
        return false;
    }

    for (const InputContextAsset& context : inputContexts_) {
        disk.scene.EntryOf(context.id).type = TypeIdOf<input::InputContext>();
    }

    for (const Definition& definition : definitions_) {
        if (!definition.hasData) {
            continue;
        }

        CookedManifestEntry& entry = disk.scene.EntryOf(definition.id);
        entry.type = TypeIdOf<GameFeatureData>();
        entry.flags |= static_cast<uint32>(CookedManifestFlags::PrimaryAsset);
        entry.pathHint.Clear();
        for (const StringView part :
             {StringView("/"), definition.name.View(), StringView("/"), definition.name.View()}) {
            if (!entry.pathHint.TryAppend(part)) {
                return false;
            }
        }

        if (!DependOnBundles(definition, entry)) {
            return false;
        }

        for (const Definition::BundleOf& bundle : definition.bundles) {
            if (!asset_test::AddBundle(entry, bundle.name.View(), bundle.ids.View())) {
                return false;
            }
        }
    }

    Array<uint8> bytes(allocator);
    return WriteCookedManifest(allocator, disk.scene.manifest, bytes).IsOk() &&
           disk.WriteManifestBytes(bytes.View());
}

bool FeatureGame::PrepareSettings(const FeatureGameOptions& options) noexcept {
    config::ConfigContext& context = settings.Context();
    const auto assign = [&context](StringView name, StringView value) noexcept {
        return value.IsEmpty() ||
               context.AddAssignment(config::ConfigLayer::Session, "test", name, value).IsOk();
    };
    return RegisterEngineAssetsSettings(context).IsOk() &&
           detail::RegisterGameFeatureSettings(context).IsOk() &&
           assign("asset.cooked_root",
                  options.cookedRoot.IsEmpty() ? disk.Root() : options.cookedRoot) &&
           assign("asset.runtime_profile", "Windows") &&
           assign("game.features", options.overrides) &&
           assign("game.feature_hold_warning_ms", options.holdWarning) && context.Sync().IsOk() &&
           context.CompleteStartup().IsOk();
}

bool FeatureGame::Start(const FeatureGameOptions& options) noexcept {
    if (!typesReady_ || !WriteProject() || (options.cookedRoot.IsEmpty() && !WriteAssets()) ||
        !PrepareSettings(options)) {
        return false;
    }

    StringBuilder<> shop(disk.env.allocator);
    HostServices& services = test::ProcessModules().Services();
    if (!shop.TryAppendFormat("{}/Shop", tree_.Root()) ||
        !plugins_.Load(shop.View(), StringView()) || !plugins_.Resolve(ContextOf(options.target))) {
        printf("plugins: %.*s\n", static_cast<int>(plugins_.ErrorText().ByteCount()),
               plugins_.ErrorText().Data());
        return false;
    }

    if (options.offerPlugins) {
        offered_ = services.Register<ProjectPluginSet>(plugins_).IsOk();
        if (!offered_) {
            return false;
        }
    }

    if (options.policy != nullptr) {
        if (!services.Register<GameFeaturePolicy>(*options.policy)) {
            return false;
        }

        policy_ = options.policy;
    }

    Allocator& allocator = options.allocator != nullptr ? *options.allocator : disk.env.allocator;
    auto made = UniquePtr<Engine>::TryMake(disk.env.allocator, allocator);
    if (!made) {
        return false;
    }

    engine = Move(made.Value());
    Array<EngineSubsystemType> subsystems(disk.env.allocator);
    if (!subsystems.TryPushBack(EngineAssetsSubsystemType()) ||
        (!options.omitFeatures && !subsystems.TryPushBack(GameFeatureSubsystem::Type())) ||
        !subsystems.TryAppend(options.subsystems)) {
        return false;
    }

    if (options.play) {
        auto player = UniquePtr<GameInstanceClient>::TryMake(disk.env.allocator, allocator, game);
        if (!player) {
            return false;
        }

        client = Move(player.Value());
    }

    EngineConfig config =
        engine_assets_test::MakeEngineConfig(&settings.Context(), subsystems.View(), client.Get());
    config.registerModuleTypes = &RegisterFeatureGameTypes;
    config.registerTypes = &test::actor_extension::RegisterExtensionTypes;
    if (!engine->Initialize(config)) {
        return false;
    }

    if (options.omitFeatures) {
        return true;
    }

    features = engine->GetSubsystem<GameFeatureSubsystem>();
    const auto changed = features->stateChanged.TryAddLambda(
        [this](StringView feature, GameFeatureState, GameFeatureState state) noexcept {
            StringBuilder<> word(disk.env.allocator);
            REQUIRE(word.TryAppendFormat("{}={}", feature, GameFeatureStateName(state)));
            log.Add(word.View());
        });
    const auto failed = features->failed.TryAddLambda(
        [this](StringView feature, GameFeatureState state, ErrorCode error) noexcept {
            StringBuilder<> word(disk.env.allocator);
            REQUIRE(word.TryAppendFormat("{}!{}:{}", feature, GameFeatureStateName(state),
                                         ErrorCodeName(error)));
            log.Add(word.View());
        });
    if (!changed || !failed) {
        return false;
    }

    if (!options.warm) {
        return true;
    }

    AssetManager& assets = engine->GetSubsystem<EngineAssetsSubsystem>()->Manager();
    for (const CookedManifestEntry& entry : disk.scene.manifest.entries) {
        AssetRequest request;
        request.id = entry.asset;
        auto lease = assets.LoadBlocking(request, "GameFeatureTests.Warm");
        // 못 읽는 데이터의 시험도 있다. 그것은 기능이 알린다.
        if (lease && !warm_.TryPushBack(Move(lease.Value()))) {
            return false;
        }
    }

    return true;
}

bool FeatureGame::Stop() noexcept {
    warm_.Clear();
    features = nullptr;
    bool stopped = true;
    if (engine) {
        stopped = engine->Shutdown().IsOk();
        engine.Reset();
    }

    client.Reset();

    HostServices& services = test::ProcessModules().Services();
    if (offered_) {
        stopped = services.Unregister<ProjectPluginSet>(plugins_) && stopped;
        offered_ = false;
    }

    if (policy_ != nullptr) {
        stopped = services.Unregister<GameFeaturePolicy>(*policy_) && stopped;
        policy_ = nullptr;
    }

    return stopped;
}

bool FeatureGame::Frame(uint32 count) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        if (!engine->RunFrame()) {
            return false;
        }
    }

    return true;
}

ErrorCode FeatureGame::Go(StringView feature, GameFeatureState target, StringView tag) noexcept {
    auto asked = features->SetTargetState(feature, target,
                                          tag.IsEmpty() ? GameFeatureCallback() : log.Answer(tag));
    return asked ? ErrorCode::None : asked.Error();
}

bool FeatureGame::Reach(StringView feature, GameFeatureState target) noexcept {
    if (Go(feature, target) != ErrorCode::None) {
        return false;
    }

    for (uint32 frame = 0; frame < ReachFrames && !IsAt(feature, target); ++frame) {
        if (!Frame()) {
            return false;
        }
    }

    return IsAt(feature, target);
}

bool FeatureGame::IsAt(StringView feature, GameFeatureState state) const noexcept {
    const Optional<GameFeatureState> now = features->StateOf(feature);
    return now.HasValue() && now.Value() == state;
}

World& FeatureGame::Current() noexcept {
    auto world = WithGame([](GameInstance& instance) noexcept {
        return reinterpret_cast<uptr>(instance.CurrentWorld());
    });
    return *reinterpret_cast<World*>(world.Value());
}

bool FeatureGame::OpenNext(NetMode mode) noexcept {
    MapDesc map = game.defaultMap;
    map.name = "Island";
    const auto opened = WithGame([&](GameInstance& instance) noexcept {
        if (instance.GetNetMode() != mode) {
            if (auto changed = instance.SetNetMode(mode); !changed) {
                return changed;
            }
        }

        return instance.OpenWorld(map);
    });
    return opened.IsOk();
}

uint32 FeatureGame::CountType(ObjectHandle actor, TypeId type) noexcept {
    return test::actor_extension::CountComponents(Current(), actor, type);
}

bool FeatureGame::IsAssetLoaded(uint64 id) noexcept {
    return engine->GetSubsystem<EngineAssetsSubsystem>()
        ->Manager()
        .Loader()
        .FindPackage(asset_test::FixedId(id))
        .IsOk();
}

} // namespace rocks::game_feature_test
