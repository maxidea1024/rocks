#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Text.h>
#include <Plume/AnalyticEmitterTemplate.generated.h>
#include <Plume/PlumeChannel.generated.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Platform/Memory.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeModuleDependency.h>
#include <Plume/PlumeModuleDependencyUsage.h>
#include <Plume/PlumeParameterArchive.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollectionInstance.generated.h>
#include <Plume/PlumeParameterLibrary.generated.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeRecording.generated.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeScaleProfile.generated.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/PlumeValidationRule.h>
#include <Plume/PlumeValidationRuleSet.generated.h>
#include <TestSupport/Test.h>

// PU3a 자산 클래스 시험이다(Docs/Design/Plume/04-AssetModel.ko.md 4.11.5절): 클래스 만들기·UE
// 기본값, 에디터 패키지 저장 왕복(시스템·이미터·스크립트·나머지 자산), 매개변수 저장·읽기와 오류.
namespace plume_asset_tests_file {

using namespace rocks;

namespace {

constexpr uint64 SystemPackageId = 0x9100;
constexpr uint64 EmitterPackageId = 0x9101;
constexpr uint64 ScriptPackageId = 0x9102;
constexpr uint64 OtherPackageId = 0x9110;
constexpr uint64 DefaultsPackageId = 0x9120;

Guid MakeGuid(uint64 value) noexcept {
    Guid guid;
    guid.high = 0x504C554D45000000ull;
    guid.low = value;
    return guid;
}

struct Scene {
    Scene() noexcept {
        ready = env.Ready() && RegisterPlumeTypes(env.modules).IsOk();
    }

    Name Of(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    ObjectRegistry& Source() noexcept {
        return *env.source;
    }

    // 새 에디터 패키지와 그 대표 자산을 만든다.
    template <class T>
    ObjectHandle NewAsset(uint64 id) noexcept {
        ObjectRegistry& registry = Source();
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                               PackageKind::Editor);
        if (!made) {
            return ObjectHandle{};
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        return asset_test::Make<Asset>(registry, TypeIdOf<T>(), package, "");
    }

    template <class T>
    ObjectHandle NewInner(ObjectHandle outer, StringView name) noexcept {
        return asset_test::Make<Object>(Source(), TypeIdOf<T>(), outer, name);
    }

    template <class T>
    T* At(ObjectHandle handle) noexcept {
        return asset_test::Pointer<T>(Source(), handle);
    }

    // 지금 패키지를 쓰고 target Registry에 읽어 대표 자산 handle을 돌려준다(실패면 null).
    ObjectHandle RoundTrip() noexcept {
        Array<uint8> files[1] = {
            asset_test::Write(env.allocator, Source(), package, asset_test::EditorOptions())};
        if (files[0].IsEmpty()) {
            return ObjectHandle{};
        }

        ObjectHandle handles[1];
        if (!asset_test::LoadAll(env, *env.target, files, PackageKind::Editor, nullptr,
                                 Span<RootRef<Object>>(&loadedRoot, 1), handles)) {
            return ObjectHandle{};
        }

        loadedPackage = handles[0];
        auto found = env.target->FindObject(env.target->OwnerAccess(), handles[0], StringView());
        return found ? found.Value() : ObjectHandle{};
    }

    template <class T>
    T* Loaded(ObjectHandle handle) noexcept {
        return asset_test::Pointer<T>(*env.target, handle);
    }

    // 마지막으로 읽은 패키지에서 경로(대표 자산 아래 객체는 그 이름)로 찾는다.
    ObjectHandle LoadedInner(StringView path) noexcept {
        auto found = env.target->FindObject(env.target->OwnerAccess(), loadedPackage, path);
        return found ? found.Value() : ObjectHandle{};
    }

    // owner Borrow를 쥔 채 참조를 쓴다(Registry 규칙).
    template <class Owner, class Field>
    bool SetRef(ObjectHandle owner, Field Owner::* field, ObjectHandle target) noexcept {
        return asset_test::WithBorrow<Owner>(Source(), owner, [&](Owner& value) noexcept {
            return Source()
                .SetReference(Source().OwnerAccess(), owner, value.*field, target)
                .IsOk();
        });
    }

    template <class Owner, class Field>
    bool AddRef(ObjectHandle owner, Field Owner::* field, ObjectHandle target) noexcept {
        return asset_test::WithBorrow<Owner>(Source(), owner, [&](Owner& value) noexcept {
            return Source()
                .AddReference(Source().OwnerAccess(), owner, value.*field, target)
                .IsOk();
        });
    }

    asset_test::AssetEnv env;
    RootRef<Package> packageRoot;
    RootRef<Object> loadedRoot;
    ObjectHandle package{};
    ObjectHandle loadedPackage{};
    bool ready = false;
};

bool SameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return asset_test::SameBytes(left.View(), right.View());
}

bool SameParameters(const Array<PlumeStoredParameter>& left,
                    const Array<PlumeStoredParameter>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].name != right[index].name || left[index].type != right[index].type ||
            !SameBytes(left[index].value, right[index].value)) {
            return false;
        }
    }

    return true;
}

// User 매개변수 다섯(Float·Vec3·Position·Object·DataPort)을 가진 저장소다.
bool FillUserStore(PlumeParameterStore& store, ObjectHandle object, ObjectHandle port) noexcept {
    return store.AddParameter("User.Rate", PlumeTypes::Float).IsOk() &&
           store.AddParameter("User.Offset", PlumeTypes::Vec3).IsOk() &&
           store.AddParameter("User.Target", PlumeTypes::Position).IsOk() &&
           store.AddParameter("User.Profile", PlumeTypes::Object).IsOk() &&
           store.AddParameter("User.Port", PlumeTypes::DataPort).IsOk() &&
           store.SetFloat("User.Rate", 12.5f).IsOk() &&
           store.SetVec3("User.Offset", Vec3(1.0f, -2.0f, 3.5f)).IsOk() &&
           store.SetPosition("User.Target", Vec3d(123456789.25, -5.5, 0.125)).IsOk() &&
           store.SetObject("User.Profile", object).IsOk() &&
           store.SetPort("User.Port", port).IsOk();
}

} // namespace

TEST(Plume_AssetClassesAndUeDefaults) {
    Scene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = scene.Source();
    const auto access = registry.OwnerAccess();
    // 자산은 패키지 안에서만 만든다 — 기본값을 볼 객체는 모두 한 패키지의 대표 자산 아래에 둔다.
    const ObjectHandle holder = scene.NewAsset<PlumeValidationRuleSet>(DefaultsPackageId);
    REQUIRE(!holder.IsNull());
    // 추상 렌더러 기반은 만들 수 없다.
    auto abstract = registry.NewObject<PlumeRendererProperties>(
        access, TypeIdOf<PlumeRendererProperties>(), holder, "PlumeRendererProperties");
    CHECK(!abstract && abstract.Error() == ErrorCode::Unsupported);

    auto system =
        registry.NewObject<PlumeSystem>(access, TypeIdOf<PlumeSystem>(), holder, "PlumeSystem");
    REQUIRE(static_cast<bool>(system));
    const PlumeSystem* systemValue = scene.At<PlumeSystem>(system.Value().Handle());
    REQUIRE(systemValue != nullptr);
    CHECK(systemValue->emitters.Size() == 0);
    CHECK(systemValue->systemSpawn.Handle().IsNull() &&
          systemValue->systemUpdate.Handle().IsNull());
    CHECK(systemValue->userParameters.Size() == 0 && systemValue->userParameterObjects.Size() == 0);
    CHECK(systemValue->scaleProfile.Handle().IsNull());
    CHECK(!systemValue->fixedBounds.HasValue() && !systemValue->initialStreamingBounds.HasValue());
    CHECK(systemValue->warmup.time == 0.0f && systemValue->warmup.tickCount == 0);
    CHECK(systemValue->warmup.tickDelta == 1.0f / 15.0f);
    CHECK(!systemValue->determinism && systemValue->randomSeed == 0);
    CHECK(!systemValue->fixedTick.HasValue());
    CHECK(systemValue->supportLargeWorld);
    CHECK(systemValue->initialOwnerVelocityFromActor);
    CHECK(!systemValue->lwcTileUpdateMode.HasValue());
    CHECK(!systemValue->renderOverrides.castShadow.HasValue() &&
          !systemValue->renderOverrides.receivesDecals.HasValue() &&
          !systemValue->renderOverrides.customDepthStencilWriteMask.HasValue() &&
          !systemValue->renderOverrides.translucencySortDistanceOffset.HasValue());
    CHECK(systemValue->requireCurrentFrameData);
    CHECK(systemValue->maxPoolSize == 32);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(!systemValue->cookOptions.bakeLiveConstants &&
          systemValue->cookOptions.bakeLiveConstantsOnCook);
    CHECK(!systemValue->cookOptions.trimAttributes &&
          systemValue->cookOptions.trimAttributesOnCook);
    CHECK(!systemValue->cookOptions.ignoreParticleReadsForTrim);
    CHECK(!systemValue->cookOptions.compressAttributes);
    CHECK(!systemValue->cookOptions.disableDebugSwitches &&
          systemValue->cookOptions.disableDebugSwitchesOnCook);
    CHECK(systemValue->inlineScripts.Size() == 0);
    CHECK(systemValue->libraryVisibility == PlumeLibraryVisibility::Unexposed);
#endif

    auto profile = registry.NewObject<PlumeScaleProfile>(access, TypeIdOf<PlumeScaleProfile>(),
                                                         holder, "PlumeScaleProfile");
    REQUIRE(static_cast<bool>(profile));
    const PlumeScaleProfile* profileValue = scene.At<PlumeScaleProfile>(profile.Value().Handle());
    CHECK(profileValue->updateFrequency == PlumeScaleUpdateFrequency::SpawnOnly);
    CHECK(profileValue->cullReaction == PlumeCullReaction::KillAndClear);
    CHECK(profileValue->significance == PlumeSignificance::None);
    CHECK(!profileValue->allowCullingForLocalPlayers);

    auto recording = registry.NewObject<PlumeRecording>(access, TypeIdOf<PlumeRecording>(), holder,
                                                        "PlumeRecording");
    REQUIRE(static_cast<bool>(recording));
    const PlumeRecording* recordingValue = scene.At<PlumeRecording>(recording.Value().Handle());
    CHECK(recordingValue->startTime == 0.0f && recordingValue->frameInterval == 0.0f);
    CHECK(recordingValue->frameCount == 0);
    CHECK(recordingValue->attributeCaptureMode == PlumeRecordingCaptureMode::All);
    CHECK(recordingValue->explicitAttributes.Size() == 0);

    auto version = registry.NewObject<PlumeEmitterVersion>(access, TypeIdOf<PlumeEmitterVersion>(),
                                                           holder, "PlumeEmitterVersion");
    REQUIRE(static_cast<bool>(version));
    const PlumeEmitterVersion* versionValue =
        scene.At<PlumeEmitterVersion>(version.Value().Handle());
    CHECK(versionValue->version.major == 1 && versionValue->version.minor == 0);
    CHECK(versionValue->version.visibleInVersionSelector);
    CHECK(!versionValue->deprecated);
    CHECK(versionValue->simTarget == PlumeSimTarget::Cpu);
    CHECK(!versionValue->localSpace && !versionValue->determinism);
    CHECK(versionValue->randomSeed == 0);
    CHECK(versionValue->interpolatedSpawn == PlumeInterpolatedSpawnMode::NoInterpolation);
    CHECK(versionValue->boundsMode == PlumeBoundsMode::Dynamic);
    CHECK(!versionValue->fixedBounds.HasValue());
    CHECK(!versionValue->persistentIds);
    CHECK(versionValue->allocation == ParticleAllocationMode::AutomaticEstimate);
    CHECK(versionValue->preAllocationCount == 0 && versionValue->maxGpuSpawnPerFrame == 0);
    CHECK(versionValue->renderers.Size() == 0 && versionValue->emitterDependencies.Size() == 0);
    CHECK(versionValue->eventHandlers.Size() == 0);
    // 처리기 기본값(UE FNiagaraEventScriptProperties — 8.21.2절).
    const PlumeEventHandler defaultHandler;
    CHECK(defaultHandler.id == Guid() && defaultHandler.sourceEmitterId == Guid());
    CHECK(defaultHandler.mode == PlumeScriptExecutionMode::EveryParticle);
    CHECK(defaultHandler.spawnNumber == 0 && defaultHandler.maxEventsPerFrame == 0);
    CHECK(defaultHandler.minSpawnNumber == 0 && !defaultHandler.randomSpawnNumber);
    CHECK(defaultHandler.updateInitialValues && defaultHandler.sourceEventName.IsNone());
#if ROCKS_WITH_EDITOR_DATA
    CHECK(versionValue->attributesToPreserve.Size() == 0);
    CHECK(!versionValue->summaryView);
#endif

    auto emitter =
        registry.NewObject<PlumeEmitter>(access, TypeIdOf<PlumeEmitter>(), holder, "PlumeEmitter");
    REQUIRE(static_cast<bool>(emitter));
    const PlumeEmitter* emitterValue = scene.At<PlumeEmitter>(emitter.Value().Handle());
    CHECK(emitterValue->versions.Size() == 0 && !emitterValue->versioningEnabled);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(emitterValue->libraryVisibility == PlumeLibraryVisibility::Unexposed);
#endif

    auto script =
        registry.NewObject<PlumeScript>(access, TypeIdOf<PlumeScript>(), holder, "PlumeScript");
    REQUIRE(static_cast<bool>(script));
    const PlumeScript* scriptValue = scene.At<PlumeScript>(script.Value().Handle());
    CHECK(scriptValue->role == PlumeScriptRole::Module);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(scriptValue->versions.Size() == 0 && !scriptValue->versioningEnabled);
#endif

    auto scriptVersion = registry.NewObject<PlumeScriptVersion>(
        access, TypeIdOf<PlumeScriptVersion>(), holder, "PlumeScriptVersion");
    REQUIRE(static_cast<bool>(scriptVersion));
#if ROCKS_WITH_EDITOR_DATA
    const PlumeScriptVersion* scriptVersionValue =
        scene.At<PlumeScriptVersion>(scriptVersion.Value().Handle());
    CHECK(scriptVersionValue->version.major == 1 && scriptVersionValue->version.minor == 0);
    CHECK(!scriptVersionValue->deprecated);
    CHECK(scriptVersionValue->libraryVisibility == PlumeLibraryVisibility::Unexposed);
    CHECK(!scriptVersionValue->suggested);
    CHECK(scriptVersionValue->moduleUsageMask == PlumeDefaultModuleUsageMask);
    CHECK((scriptVersionValue->moduleUsageMask &
           (1u << static_cast<uint32>(PlumeScriptRole::ParticleSimulationStage))) != 0);
    CHECK((scriptVersionValue->moduleUsageMask &
           (1u << static_cast<uint32>(PlumeScriptRole::SystemSpawn))) == 0);
    CHECK(scriptVersionValue->numericOutputTypeSelection ==
          PlumeNumericOutputTypeSelection::Largest);
    PlumeModuleDependency dependency(scene.env.allocator);
    CHECK(dependency.evaluateUsageMask == PlumeModuleDependencyAllUsages);
    CHECK(dependency.requiredVersion.IsEmpty());
#endif

    auto library = registry.NewObject<PlumeParameterLibrary>(
        access, TypeIdOf<PlumeParameterLibrary>(), holder, "PlumeParameterLibrary");
    REQUIRE(static_cast<bool>(library));
    const PlumeParameterLibrary* libraryValue =
        scene.At<PlumeParameterLibrary>(library.Value().Handle());
    CHECK(!libraryValue->promoteToTopInAddMenus && libraryValue->menuSortOrder == 100);

    auto channel =
        registry.NewObject<PlumeChannel>(access, TypeIdOf<PlumeChannel>(), holder, "PlumeChannel");
    REQUIRE(static_cast<bool>(channel));
    const PlumeChannel* channelValue = scene.At<PlumeChannel>(channel.Value().Handle());
    CHECK(channelValue->handler == PlumeChannelHandlerKind::Global);
    CHECK(channelValue->finalWritePhase == PlumeChannelWritePhase::Physics);
    CHECK(channelValue->keepPreviousFrameData && !channelValue->enforceTickGroupReadWriteOrder);

    // 나머지 클래스도 만들 수 있다.
    CHECK(static_cast<bool>(registry.NewObject<PlumeParameterCollection>(
        access, TypeIdOf<PlumeParameterCollection>(), holder, "PlumeParameterCollection")));
    CHECK(static_cast<bool>(registry.NewObject<PlumeParameterCollectionInstance>(
        access, TypeIdOf<PlumeParameterCollectionInstance>(), holder,
        "PlumeParameterCollectionInstance")));
    CHECK(static_cast<bool>(registry.NewObject<AnalyticEmitterTemplate>(
        access, TypeIdOf<AnalyticEmitterTemplate>(), holder, "AnalyticEmitterTemplate")));
    CHECK(static_cast<bool>(registry.NewObject<PlumeValidationRuleSet>(
        access, TypeIdOf<PlumeValidationRuleSet>(), holder, "PlumeValidationRuleSet")));
    PlumeValidationRule rule;
    CHECK(rule.enabled);
}

TEST(Plume_SystemPackageRoundTrip) {
    Scene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = scene.Source();
    const auto access = registry.OwnerAccess();
    const ObjectHandle system = scene.NewAsset<PlumeSystem>(SystemPackageId);
    REQUIRE(!system.IsNull());
    const ObjectHandle spawn = scene.NewInner<PlumeScript>(system, "SystemSpawn");
    const ObjectHandle update = scene.NewInner<PlumeScript>(system, "SystemUpdate");
    const ObjectHandle profile = scene.NewInner<PlumeScaleProfile>(system, "Profile");
    const ObjectHandle fire = scene.NewInner<PlumeEmitter>(system, "Fire");
    const ObjectHandle smoke = scene.NewInner<PlumeEmitter>(system, "Smoke");
    REQUIRE(!spawn.IsNull() && !update.IsNull() && !profile.IsNull() && !fire.IsNull() &&
            !smoke.IsNull());
    scene.At<PlumeScript>(spawn)->role = PlumeScriptRole::SystemSpawn;
    scene.At<PlumeScript>(update)->role = PlumeScriptRole::SystemUpdate;
    scene.At<PlumeScaleProfile>(profile)->cullReaction = PlumeCullReaction::Pause;
    REQUIRE(scene.SetRef(system, &PlumeSystem::systemSpawn, spawn));
    REQUIRE(scene.SetRef(system, &PlumeSystem::systemUpdate, update));
    REQUIRE(scene.SetRef(system, &PlumeSystem::scaleProfile, profile));

    // 이미터 자리 둘(둘째는 꺼짐).
    const ObjectHandle emitters[] = {fire, smoke};
    const char* const names[] = {"Fire", "Smoke"};
    const auto fillEmitters = [&](PlumeSystem& value) noexcept {
        for (usize index = 0; index < 2; ++index) {
            auto added = registry.AddElement(access, system, value.emitters);
            if (!added) {
                return false;
            }

            PlumeEmitterSlot& slot = value.emitters[added.Value()];
            slot.id = MakeGuid(10 + index);
            slot.name = scene.Of(names[index]);
            slot.enabled = index == 0;
            slot.emitterVersion = MakeGuid(20 + index);
            slot.mode = index == 0 ? PlumeEmitterMode::Standard : PlumeEmitterMode::Analytic;
#if ROCKS_WITH_EDITOR_DATA
            slot.isolated = index == 1;
#endif
            if (!registry
                     .SetElementReference(access, system, value.emitters, added.Value(),
                                          slot.emitter, emitters[index])
                     .IsOk()) {
                return false;
            }
        }

        return true;
    };
    REQUIRE(asset_test::WithBorrow<PlumeSystem>(registry, system, fillEmitters));

    // User 매개변수(객체·포트 값은 같은 패키지 안 객체).
    PlumeParameterStore user;
    REQUIRE(FillUserStore(user, profile, spawn));
    PlumeSystem* value = scene.At<PlumeSystem>(system);
    Array<ObjectHandle> objects(scene.env.allocator);
    REQUIRE(static_cast<bool>(
        SavePlumeParameters(user, scene.env.names, value->userParameters, objects)));
    REQUIRE(value->userParameters.Size() == 5);
    REQUIRE(objects.Size() == 2);
    for (const ObjectHandle object : objects) {
        REQUIRE(scene.AddRef(system, &PlumeSystem::userParameterObjects, object));
    }

    value = scene.At<PlumeSystem>(system);
    value->fixedBounds = Box<double>{Vec3d(-10.0, -20.0, -30.0), Vec3d(10.0, 20.0, 30.0)};
    value->warmup = PlumeWarmup{2.0f, 30, 1.0f / 15.0f};
    value->determinism = true;
    value->randomSeed = 77;
    value->fixedTick = 0.01667f;
    value->supportLargeWorld = false;
    value->initialOwnerVelocityFromActor = false;
    value->lwcTileUpdateMode = PlumeLwcTileUpdateMode::RebaseOrResetSimulation;
    value->renderOverrides.castShadow = true;
    value->renderOverrides.customDepthStencilWriteMask = PlumeStencilWriteMask::Bit16;
    value->renderOverrides.translucencySortDistanceOffset = -5.0f;
    value->renderOverrides.customDepthStencilValue = 3;
    value->renderOverrides.translucencySortPriority = -2;
    value->requireCurrentFrameData = false;
    value->maxPoolSize = 4;
    value->initialStreamingBounds = Box<double>{Vec3d(-1.0, -2.0, -3.0), Vec3d(4.0, 5.0, 6.0)};
    value->renderOverrides.receivesDecals = false;
#if ROCKS_WITH_EDITOR_DATA
    value->cookOptions.compressAttributes = true;
    value->cookOptions.trimAttributesOnCook = false;
    value->libraryVisibility = PlumeLibraryVisibility::Library;
    // 시스템 그래프(PU4e2d 필드) — 도메인·main graph·그래프 하나·배치 하나.
    value->graph.domain = scene.Of("Plume");
    value->graph.mainGraph = MakeGuid(70);
    nodegraph::Graph main(scene.env.allocator);
    main.id = MakeGuid(70);
    REQUIRE(static_cast<bool>(value->graph.graphs.TryPushBack(Move(main))));
    nodegraph::GraphLayout mainLayout(scene.env.allocator);
    mainLayout.graph = MakeGuid(70);
    REQUIRE(static_cast<bool>(value->graphLayout.graphs.TryPushBack(Move(mainLayout))));
#endif

    const ObjectHandle loaded = scene.RoundTrip();
    REQUIRE(!loaded.IsNull());
    const PlumeSystem* copy = scene.Loaded<PlumeSystem>(loaded);
    REQUIRE(copy != nullptr);
    REQUIRE(copy->emitters.Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        const PlumeEmitterSlot& slot = copy->emitters[index];
        CHECK(slot.id == MakeGuid(10 + index));
        CHECK(slot.name == scene.Of(names[index]));
        CHECK(slot.enabled == (index == 0));
        CHECK(slot.emitterVersion == MakeGuid(20 + index));
        CHECK(slot.mode == (index == 0 ? PlumeEmitterMode::Standard : PlumeEmitterMode::Analytic));
#if ROCKS_WITH_EDITOR_DATA
        CHECK(slot.isolated == (index == 1));
#endif
        CHECK(slot.emitter.Handle() == scene.LoadedInner(names[index]));
    }

    CHECK(!copy->systemSpawn.Handle().IsNull());
    CHECK(copy->systemSpawn.Handle() == scene.LoadedInner("SystemSpawn"));
    CHECK(scene.Loaded<PlumeScript>(copy->systemUpdate.Handle())->role ==
          PlumeScriptRole::SystemUpdate);
    const ObjectHandle loadedProfile = scene.LoadedInner("Profile");
    CHECK(copy->scaleProfile.Handle() == loadedProfile);
    CHECK(scene.Loaded<PlumeScaleProfile>(loadedProfile)->cullReaction == PlumeCullReaction::Pause);
    CHECK(SameParameters(copy->userParameters, scene.At<PlumeSystem>(system)->userParameters));
    REQUIRE(copy->userParameterObjects.Size() == 2);
    CHECK(copy->userParameterObjects[0] == loadedProfile);
    CHECK(copy->userParameterObjects[1] == copy->systemSpawn.Handle());
    REQUIRE(copy->fixedBounds.HasValue());
    CHECK(copy->fixedBounds.Value().min == Vec3d(-10.0, -20.0, -30.0));
    CHECK(copy->fixedBounds.Value().max == Vec3d(10.0, 20.0, 30.0));
    REQUIRE(copy->initialStreamingBounds.HasValue());
    CHECK(copy->initialStreamingBounds.Value().min == Vec3d(-1.0, -2.0, -3.0));
    CHECK(copy->initialStreamingBounds.Value().max == Vec3d(4.0, 5.0, 6.0));
    CHECK(copy->warmup.time == 2.0f && copy->warmup.tickCount == 30);
    CHECK(copy->determinism && copy->randomSeed == 77);
    REQUIRE(copy->fixedTick.HasValue());
    CHECK(copy->fixedTick.Value() == 0.01667f);
    CHECK(!copy->supportLargeWorld);
    CHECK(!copy->initialOwnerVelocityFromActor);
    REQUIRE(copy->lwcTileUpdateMode.HasValue());
    CHECK(copy->lwcTileUpdateMode.Value() == PlumeLwcTileUpdateMode::RebaseOrResetSimulation);
    CHECK(copy->renderOverrides.castShadow.HasValue() && copy->renderOverrides.castShadow.Value());
    CHECK(copy->renderOverrides.receivesDecals.HasValue() &&
          !copy->renderOverrides.receivesDecals.Value());
    CHECK(!copy->renderOverrides.renderCustomDepth.HasValue());
    CHECK(copy->renderOverrides.customDepthStencilWriteMask.Value() ==
          PlumeStencilWriteMask::Bit16);
    CHECK(copy->renderOverrides.translucencySortDistanceOffset.Value() == -5.0f);
    CHECK(copy->renderOverrides.customDepthStencilValue.Value() == 3);
    CHECK(copy->renderOverrides.translucencySortPriority.Value() == -2);
    CHECK(!copy->requireCurrentFrameData);
    CHECK(copy->maxPoolSize == 4);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(copy->cookOptions.compressAttributes);
    CHECK(!copy->cookOptions.trimAttributesOnCook);
    CHECK(copy->libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(copy->graph.domain == scene.Of("Plume"));
    CHECK(copy->graph.mainGraph == MakeGuid(70));
    REQUIRE(copy->graph.graphs.Size() == 1);
    CHECK(copy->graph.graphs[0].id == MakeGuid(70));
    REQUIRE(copy->graphLayout.graphs.Size() == 1);
    CHECK(copy->graphLayout.graphs[0].graph == MakeGuid(70));
#endif

    // 읽은 매개변수로 실행 저장소를 다시 만들면 값이 같다.
    PlumeParameterStore rebuilt;
    REQUIRE(static_cast<bool>(LoadPlumeParameters(
        copy->userParameters.View(), copy->userParameterObjects.View(), scene.env.names, rebuilt)));
    CHECK(rebuilt.GetFloat("User.Rate").Value() == 12.5f);
    CHECK(rebuilt.GetVec3("User.Offset").Value() == Vec3(1.0f, -2.0f, 3.5f));
    CHECK(rebuilt.GetPosition("User.Target").Value() == Vec3d(123456789.25, -5.5, 0.125));
    CHECK(rebuilt.GetObject("User.Profile").Value() == loadedProfile);
    CHECK(rebuilt.GetPort("User.Port").Value() == copy->systemSpawn.Handle());
}

TEST(Plume_EmitterAndScriptPackageRoundTrip) {
    Scene scene;
    REQUIRE(scene.ready);
    const ObjectHandle emitter = scene.NewAsset<PlumeEmitter>(EmitterPackageId);
    REQUIRE(!emitter.IsNull());
    const ObjectHandle first = scene.NewInner<PlumeEmitterVersion>(emitter, "V1");
    const ObjectHandle second = scene.NewInner<PlumeEmitterVersion>(emitter, "V2");
    const ObjectHandle particleSpawn = scene.NewInner<PlumeScript>(second, "ParticleSpawn");
    REQUIRE(!first.IsNull() && !second.IsNull() && !particleSpawn.IsNull());
    REQUIRE(scene.AddRef(emitter, &PlumeEmitter::versions, first));
    REQUIRE(scene.AddRef(emitter, &PlumeEmitter::versions, second));
    REQUIRE(scene.SetRef(second, &PlumeEmitterVersion::particleSpawn, particleSpawn));
    scene.At<PlumeScript>(particleSpawn)->role = PlumeScriptRole::ParticleSpawn;
    PlumeEmitter* value = scene.At<PlumeEmitter>(emitter);
    value->exposedVersion = MakeGuid(2);
    value->versioningEnabled = true;
#if ROCKS_WITH_EDITOR_DATA
    value->category = Text::FromValue("Fire");
#endif
    PlumeEmitterVersion* version = scene.At<PlumeEmitterVersion>(first);
    version->version = PlumeAssetVersion{1, 0, MakeGuid(1)};
    version->deprecated = true;
    version->deprecationNote = Text::FromValue("Use 1.1");
    version = scene.At<PlumeEmitterVersion>(second);
    version->version = PlumeAssetVersion{1, 1, MakeGuid(2)};
    version->simTarget = PlumeSimTarget::Gpu;
    version->localSpace = true;
    version->boundsMode = PlumeBoundsMode::Fixed;
    version->fixedBounds = Box<double>{Vec3d(-1.0, -1.0, -1.0), Vec3d(1.0, 1.0, 1.0)};
    version->persistentIds = true;
    version->allocation = ParticleAllocationMode::FixedCount;
    version->preAllocationCount = 256;
    version->interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
    version->determinism = true;
    version->randomSeed = 1234;
    version->maxGpuSpawnPerFrame = 64;
    version->version.visibleInVersionSelector = false;
    REQUIRE(static_cast<bool>(version->emitterDependencies.TryPushBack(MakeGuid(99))));
    // 처리기 필드 왕복(8.21.2절)이다.
    constexpr uint64 handlerId = 77;
    constexpr uint64 sourceId = 78;
    constexpr uint64 singleId = 79;
    constexpr int32 spawnNumber = 6;
    constexpr int32 maxEvents = 9;
    constexpr int32 minSpawn = 2;
    PlumeEventHandler handler;
    handler.id = MakeGuid(handlerId);
    handler.mode = PlumeScriptExecutionMode::SpawnedParticles;
    handler.spawnNumber = spawnNumber;
    handler.maxEventsPerFrame = maxEvents;
    handler.sourceEmitterId = MakeGuid(sourceId);
    handler.sourceEventName = scene.Of("LocationEvent");
    handler.randomSpawnNumber = true;
    handler.minSpawnNumber = minSpawn;
    handler.updateInitialValues = false;
    REQUIRE(static_cast<bool>(version->eventHandlers.TryPushBack(handler)));
    PlumeEventHandler single;
    single.id = MakeGuid(singleId);
    single.mode = PlumeScriptExecutionMode::SingleParticle;
    REQUIRE(static_cast<bool>(version->eventHandlers.TryPushBack(single)));
#if ROCKS_WITH_EDITOR_DATA
    version->changeNote = Text::FromValue("Faster sparks");
    version->upgradeHook = scene.Of("Plume.UpgradeFire");
    REQUIRE(
        static_cast<bool>(version->attributesToPreserve.TryPushBack(scene.Of("Particles.Age"))));
    version->parentVersion = MakeGuid(42);
    version->summaryView = true;
    REQUIRE(version->parent.TryAssign(asset_test::FixedId(0x9300), StringView()).IsOk());
#endif

    const ObjectHandle loaded = scene.RoundTrip();
    REQUIRE(!loaded.IsNull());
    const PlumeEmitter* copy = scene.Loaded<PlumeEmitter>(loaded);
    REQUIRE(copy != nullptr);
    CHECK(copy->exposedVersion == MakeGuid(2));
    CHECK(copy->versioningEnabled);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(copy->category.SourcePattern() == StringView("Fire"));
#endif
    REQUIRE(copy->versions.Size() == 2);
    const PlumeEmitterVersion* oldVersion = scene.Loaded<PlumeEmitterVersion>(copy->versions[0]);
    const PlumeEmitterVersion* newVersion = scene.Loaded<PlumeEmitterVersion>(copy->versions[1]);
    REQUIRE(oldVersion != nullptr && newVersion != nullptr);
    CHECK(oldVersion->deprecated &&
          oldVersion->deprecationNote.SourcePattern() == StringView("Use 1.1"));
    CHECK(newVersion->version.minor == 1 && newVersion->version.id == MakeGuid(2));
    CHECK(newVersion->simTarget == PlumeSimTarget::Gpu && newVersion->localSpace);
    CHECK(newVersion->boundsMode == PlumeBoundsMode::Fixed);
    CHECK(newVersion->fixedBounds.Value().max == Vec3d(1.0, 1.0, 1.0));
    CHECK(newVersion->persistentIds && newVersion->preAllocationCount == 256);
    CHECK(newVersion->allocation == ParticleAllocationMode::FixedCount);
    CHECK(newVersion->interpolatedSpawn == PlumeInterpolatedSpawnMode::Interpolation);
    CHECK(newVersion->determinism && newVersion->randomSeed == 1234);
    CHECK(newVersion->maxGpuSpawnPerFrame == 64);
    CHECK(!newVersion->version.visibleInVersionSelector);
    CHECK(oldVersion->version.visibleInVersionSelector);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(newVersion->changeNote.SourcePattern() == StringView("Faster sparks"));
    CHECK(newVersion->upgradeHook == scene.Of("Plume.UpgradeFire"));
    REQUIRE(newVersion->attributesToPreserve.Size() == 1);
    CHECK(newVersion->attributesToPreserve[0] == scene.Of("Particles.Age"));
    CHECK(newVersion->parentVersion == MakeGuid(42));
    CHECK(newVersion->summaryView);
    CHECK(newVersion->parent.asset == asset_test::FixedId(0x9300));
    CHECK(newVersion->parent.objectPath.IsEmpty());
#endif
    CHECK(newVersion->emitterDependencies.Size() == 1 &&
          newVersion->emitterDependencies[0] == MakeGuid(99));
    REQUIRE(newVersion->eventHandlers.Size() == 2);
    const PlumeEventHandler& loadedHandler = newVersion->eventHandlers[0];
    CHECK(loadedHandler.id == MakeGuid(handlerId));
    CHECK(loadedHandler.mode == PlumeScriptExecutionMode::SpawnedParticles);
    CHECK(loadedHandler.spawnNumber == spawnNumber && loadedHandler.maxEventsPerFrame == maxEvents);
    CHECK(loadedHandler.sourceEmitterId == MakeGuid(sourceId));
    CHECK(loadedHandler.sourceEventName == scene.Of("LocationEvent"));
    CHECK(loadedHandler.randomSpawnNumber && loadedHandler.minSpawnNumber == minSpawn);
    CHECK(!loadedHandler.updateInitialValues);
    CHECK(newVersion->eventHandlers[1].id == MakeGuid(singleId));
    CHECK(newVersion->eventHandlers[1].mode == PlumeScriptExecutionMode::SingleParticle);
    CHECK(newVersion->eventHandlers[1].updateInitialValues);
    CHECK(oldVersion->eventHandlers.Size() == 0);
    REQUIRE(!newVersion->particleSpawn.Handle().IsNull());
    CHECK(scene.Loaded<PlumeScript>(newVersion->particleSpawn.Handle())->role ==
          PlumeScriptRole::ParticleSpawn);
    CHECK(newVersion->emitterSpawn.Handle().IsNull());

    // 스크립트 자산: 버전·의존·이름 대응표.
    Scene scripts;
    REQUIRE(scripts.ready);
    const ObjectHandle script = scripts.NewAsset<PlumeScript>(ScriptPackageId);
    REQUIRE(!script.IsNull());
    PlumeScript* scriptValue = scripts.At<PlumeScript>(script);
    scriptValue->role = PlumeScriptRole::DynamicInput;
#if ROCKS_WITH_EDITOR_DATA
    const ObjectHandle scriptVersion = scripts.NewInner<PlumeScriptVersion>(script, "V1");
    REQUIRE(!scriptVersion.IsNull());
    REQUIRE(scripts.AddRef(script, &PlumeScript::versions, scriptVersion));
    scriptValue = scripts.At<PlumeScript>(script);
    scriptValue->exposedVersion = MakeGuid(5);
    scriptValue->versioningEnabled = true;
    PlumeScriptVersion* data = scripts.At<PlumeScriptVersion>(scriptVersion);
    data->version = PlumeAssetVersion{2, 3, MakeGuid(5)};
    data->changeNote = Text::FromValue("Gusts");
    data->deprecated = true;
    data->category = Text::FromValue("Forces");
    data->description = Text::FromValue("Pushes particles");
    data->keywords = Text::FromValue("wind gust");
    data->deprecationNote = Text::FromValue("Use Wind 2");
    data->experimental = true;
    data->experimentalNote = Text::FromValue("Early gusts");
    data->usageNote = Text::FromValue("Place after forces");
    data->libraryVisibility = PlumeLibraryVisibility::Library;
    data->moduleUsageMask = 1u << static_cast<uint32>(PlumeScriptRole::ParticleUpdate);
    auto dependency =
        data->moduleDependencies.TryEmplaceBack(data->moduleDependencies.GetAllocator());
    REQUIRE(static_cast<bool>(dependency));
    dependency.Value()->id = scripts.Of("SolveForces");
    dependency.Value()->type = PlumeModuleDependencyType::PostDependency;
    dependency.Value()->scriptConstraint = PlumeModuleDependencyConstraint::AllScripts;
    REQUIRE(dependency.Value()->requiredVersion.TryAppend(StringView("1.2")).IsOk());
    dependency.Value()->evaluateUsageMask =
        1u << static_cast<uint32>(PlumeModuleDependencyUsage::Update);
    dependency.Value()->description = Text::FromValue("Needs a solver");
    REQUIRE(static_cast<bool>(data->providedDependencies.TryPushBack(scripts.Of("Wind"))));
    REQUIRE(static_cast<bool>(data->inputRenames.TryPushBack(
        PlumeInputRename{scripts.Of("Speed"), scripts.Of("Strength")})));
    data->conversionUtility = scripts.Of("Plume.WindConvert");
    data->numericOutputTypeSelection = PlumeNumericOutputTypeSelection::Scalar;
    REQUIRE(data->deprecationRecommendation.TryAssign(asset_test::FixedId(0x9301), StringView())
                .IsOk());
    String token(scripts.env.allocator);
    REQUIRE(token.TryAppend(StringView("{Strength}")).IsOk());
    REQUIRE(data->inlineFormat.TryPushBack(Move(token)).IsOk());
    // 즉시 상수·static 값(PU4e2d 필드 — isStatic 포함).
    scriptValue = scripts.At<PlumeScript>(script);
    for (const bool isStatic : {false, true}) {
        PlumeStoredParameter parameter(scripts.env.allocator);
        parameter.name = scripts.Of(isStatic ? "Constants.Wind.UseGusts" : "Constants.Wind.Speed");
        parameter.type = scripts.Of(isStatic ? "bool" : "float");
        parameter.isStatic = isStatic;
        const uint8 bytes[] = {0x00, 0x00, 0x80, 0x3F};
        REQUIRE(parameter.value.TryAppend(Span<const uint8>(bytes, sizeof(bytes))).IsOk());
        REQUIRE(scriptValue->liveConstants.TryPushBack(Move(parameter)).IsOk());
    }
#endif

    const ObjectHandle loadedScript = scripts.RoundTrip();
    REQUIRE(!loadedScript.IsNull());
    const PlumeScript* scriptCopy = scripts.Loaded<PlumeScript>(loadedScript);
    REQUIRE(scriptCopy != nullptr);
    CHECK(scriptCopy->role == PlumeScriptRole::DynamicInput);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(scriptCopy->exposedVersion == MakeGuid(5));
    CHECK(scriptCopy->versioningEnabled);
    REQUIRE(scriptCopy->liveConstants.Size() == 2);
    CHECK(scriptCopy->liveConstants[0].name == scripts.Of("Constants.Wind.Speed"));
    CHECK(scriptCopy->liveConstants[0].type == scripts.Of("float"));
    CHECK(!scriptCopy->liveConstants[0].isStatic);
    CHECK(scriptCopy->liveConstants[0].value.Size() == 4);
    CHECK(scriptCopy->liveConstants[1].name == scripts.Of("Constants.Wind.UseGusts"));
    CHECK(scriptCopy->liveConstants[1].isStatic);
    CHECK(scriptCopy->liveConstants[1].value.Size() == 4 &&
          scriptCopy->liveConstants[1].value[3] == 0x3F);
    REQUIRE(scriptCopy->versions.Size() == 1);
    const PlumeScriptVersion* dataCopy =
        scripts.Loaded<PlumeScriptVersion>(scriptCopy->versions[0]);
    REQUIRE(dataCopy != nullptr);
    CHECK(dataCopy->version.major == 2 && dataCopy->version.minor == 3);
    CHECK(dataCopy->changeNote.SourcePattern() == StringView("Gusts"));
    CHECK(dataCopy->deprecated);
    CHECK(dataCopy->description.SourcePattern() == StringView("Pushes particles"));
    CHECK(dataCopy->category.SourcePattern() == StringView("Forces"));
    CHECK(dataCopy->keywords.SourcePattern() == StringView("wind gust"));
    CHECK(dataCopy->deprecationNote.SourcePattern() == StringView("Use Wind 2"));
    CHECK(dataCopy->experimental);
    CHECK(dataCopy->experimentalNote.SourcePattern() == StringView("Early gusts"));
    CHECK(dataCopy->usageNote.SourcePattern() == StringView("Place after forces"));
    CHECK(dataCopy->libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(dataCopy->moduleUsageMask ==
          (1u << static_cast<uint32>(PlumeScriptRole::ParticleUpdate)));
    REQUIRE(dataCopy->moduleDependencies.Size() == 1);
    CHECK(dataCopy->moduleDependencies[0].id == scripts.Of("SolveForces"));
    CHECK(dataCopy->moduleDependencies[0].type == PlumeModuleDependencyType::PostDependency);
    CHECK(dataCopy->moduleDependencies[0].scriptConstraint ==
          PlumeModuleDependencyConstraint::AllScripts);
    CHECK(dataCopy->moduleDependencies[0].description.SourcePattern() ==
          StringView("Needs a solver"));
    CHECK(dataCopy->moduleDependencies[0].requiredVersion.View() == StringView("1.2"));
    CHECK(dataCopy->moduleDependencies[0].evaluateUsageMask ==
          (1u << static_cast<uint32>(PlumeModuleDependencyUsage::Update)));
    REQUIRE(dataCopy->providedDependencies.Size() == 1);
    CHECK(dataCopy->providedDependencies[0] == scripts.Of("Wind"));
    REQUIRE(dataCopy->inputRenames.Size() == 1);
    CHECK(dataCopy->inputRenames[0].from == scripts.Of("Speed"));
    CHECK(dataCopy->inputRenames[0].to == scripts.Of("Strength"));
    CHECK(dataCopy->conversionUtility == scripts.Of("Plume.WindConvert"));
    CHECK(dataCopy->numericOutputTypeSelection == PlumeNumericOutputTypeSelection::Scalar);
    CHECK(dataCopy->deprecationRecommendation.asset == asset_test::FixedId(0x9301));
    REQUIRE(dataCopy->inlineFormat.Size() == 1);
    CHECK(dataCopy->inlineFormat[0].View() == StringView("{Strength}"));
#endif
}

TEST(Plume_OtherAssetsPackageRoundTrip) {
    {
        Scene scene;
        REQUIRE(scene.ready);
        const ObjectHandle collection = scene.NewAsset<PlumeParameterCollection>(OtherPackageId);
        const ObjectHandle instance =
            scene.NewInner<PlumeParameterCollectionInstance>(collection, "Default");
        REQUIRE(!collection.IsNull() && !instance.IsNull());
        REQUIRE(scene.SetRef(collection, &PlumeParameterCollection::defaultInstance, instance));
        REQUIRE(scene.SetRef(instance, &PlumeParameterCollectionInstance::collection, collection));
        // 값 매개변수 하나와 객체 매개변수 하나(같은 패키지의 인스턴스를 가리킨다).
        PlumeParameterStore store;
        REQUIRE(store.AddParameter("Wind", PlumeTypes::Vec3).IsOk());
        REQUIRE(store.AddParameter("Look", PlumeTypes::Object).IsOk());
        REQUIRE(store.SetVec3("Wind", Vec3(3.0f, 0.0f, 0.0f)).IsOk());
        REQUIRE(store.SetObject("Look", instance).IsOk());
        Array<ObjectHandle> objects(scene.env.allocator);
        PlumeParameterCollection* value = scene.At<PlumeParameterCollection>(collection);
        value->collectionNamespace = scene.Of("Weather");
        REQUIRE(SavePlumeParameters(store, scene.env.names, value->parameters, objects).IsOk());
        REQUIRE(objects.Size() == 1);
        REQUIRE(scene.AddRef(collection, &PlumeParameterCollection::parameterObjects, objects[0]));
        REQUIRE(store.SetVec3("Wind", Vec3(9.0f, 0.0f, 0.0f)).IsOk());
        REQUIRE(SavePlumeParameters(store, scene.env.names,
                                    scene.At<PlumeParameterCollectionInstance>(instance)->overrides,
                                    objects)
                    .IsOk());
        REQUIRE(objects.Size() == 1);
        REQUIRE(
            scene.AddRef(instance, &PlumeParameterCollectionInstance::overrideObjects, objects[0]));
        const ObjectHandle loaded = scene.RoundTrip();
        REQUIRE(!loaded.IsNull());
        const PlumeParameterCollection* copy = scene.Loaded<PlumeParameterCollection>(loaded);
        REQUIRE(copy != nullptr);
        CHECK(copy->collectionNamespace == scene.Of("Weather"));
        // 머티리얼 컬렉션 연결은 비어 있다(연결 왕복은 PlumeCollectionMaterialLink 시험 — 12.13절).
        CHECK(copy->sourceMaterialCollection.Handle().IsNull());
        CHECK(SameParameters(copy->parameters,
                             scene.At<PlumeParameterCollection>(collection)->parameters));
        REQUIRE(copy->parameterObjects.Size() == 1);
        CHECK(copy->parameterObjects[0] == copy->defaultInstance.Handle());
        const PlumeParameterCollectionInstance* instanceCopy =
            scene.Loaded<PlumeParameterCollectionInstance>(copy->defaultInstance.Handle());
        REQUIRE(instanceCopy != nullptr);
        CHECK(instanceCopy->collection.Handle() == loaded);
        PlumeParameterStore rebuilt;
        REQUIRE(LoadPlumeParameters(instanceCopy->overrides.View(),
                                    instanceCopy->overrideObjects.View(), scene.env.names, rebuilt)
                    .IsOk());
        CHECK(rebuilt.GetVec3("Wind").Value() == Vec3(9.0f, 0.0f, 0.0f));
        CHECK(rebuilt.GetObject("Look").Value() == copy->defaultInstance.Handle());
    }

    {
        Scene scene;
        REQUIRE(scene.ready);
        const ObjectHandle library = scene.NewAsset<PlumeParameterLibrary>(OtherPackageId + 1);
        REQUIRE(!library.IsNull());
        PlumeParameterLibrary* value = scene.At<PlumeParameterLibrary>(library);
        auto entry = value->parameters.TryEmplaceBack(value->parameters.GetAllocator());
        REQUIRE(static_cast<bool>(entry));
        entry.Value()->id = MakeGuid(7);
        entry.Value()->name = scene.Of("Shared.Gravity");
        entry.Value()->type = scene.Of("float");
        entry.Value()->description = Text::FromValue("World gravity scale");
        REQUIRE(entry.Value()->defaultValue.TryResize(4).IsOk());
        entry.Value()->defaultValue[3] = 0x3F;
        value->promoteToTopInAddMenus = true;
        value->menuSortOrder = 7;
        const ObjectHandle loaded = scene.RoundTrip();
        const PlumeParameterLibrary* copy = scene.Loaded<PlumeParameterLibrary>(loaded);
        REQUIRE(copy != nullptr);
        REQUIRE(copy->parameters.Size() == 1);
        CHECK(copy->parameters[0].id == MakeGuid(7));
        CHECK(copy->parameters[0].name == scene.Of("Shared.Gravity"));
        CHECK(copy->parameters[0].description.SourcePattern() == StringView("World gravity scale"));
        CHECK(copy->parameters[0].defaultValue.Size() == 4 &&
              copy->parameters[0].defaultValue[3] == 0x3F);
        CHECK(copy->promoteToTopInAddMenus && copy->menuSortOrder == 7);
    }

    {
        Scene scene;
        REQUIRE(scene.ready);
        const ObjectHandle profile = scene.NewAsset<PlumeScaleProfile>(OtherPackageId + 2);
        REQUIRE(!profile.IsNull());
        PlumeScaleProfile* value = scene.At<PlumeScaleProfile>(profile);
        value->updateFrequency = PlumeScaleUpdateFrequency::Continuous;
        value->cullReaction = PlumeCullReaction::AsleepAndClear;
        value->significance = PlumeSignificance::Age;
        value->allowCullingForLocalPlayers = true;
        const PlumeScaleProfile* copy = scene.Loaded<PlumeScaleProfile>(scene.RoundTrip());
        REQUIRE(copy != nullptr);
        CHECK(copy->updateFrequency == PlumeScaleUpdateFrequency::Continuous);
        CHECK(copy->cullReaction == PlumeCullReaction::AsleepAndClear);
        CHECK(copy->significance == PlumeSignificance::Age);
        CHECK(copy->allowCullingForLocalPlayers);
    }

    {
        Scene scene;
        REQUIRE(scene.ready);
        const ObjectHandle channel = scene.NewAsset<PlumeChannel>(OtherPackageId + 3);
        REQUIRE(!channel.IsNull());
        PlumeChannel* value = scene.At<PlumeChannel>(channel);
        PlumeChannelVariable hit;
        hit.name = scene.Of("Hit");
        hit.type = scene.Of("position");
#if ROCKS_WITH_EDITOR_DATA
        hit.version = Guid{0x1234, 0x5678};
#endif
        REQUIRE(value->variables.TryPushBack(hit).IsOk());
        value->handler = PlumeChannelHandlerKind::GameplayBurst;
        value->keepPreviousFrameData = false;
        value->enforceTickGroupReadWriteOrder = true;
        value->finalWritePhase = PlumeChannelWritePhase::LateUpdate;
        const PlumeChannel* copy = scene.Loaded<PlumeChannel>(scene.RoundTrip());
        REQUIRE(copy != nullptr);
        REQUIRE(copy->variables.Size() == 1);
        CHECK(copy->variables[0].name == scene.Of("Hit"));
        CHECK(copy->variables[0].type == scene.Of("position"));
#if ROCKS_WITH_EDITOR_DATA
        CHECK(copy->variables[0].version == (Guid{0x1234, 0x5678}));
#endif
        CHECK(copy->handler == PlumeChannelHandlerKind::GameplayBurst);
        CHECK(!copy->keepPreviousFrameData && copy->enforceTickGroupReadWriteOrder);
        CHECK(copy->finalWritePhase == PlumeChannelWritePhase::LateUpdate);
    }

    {
        Scene scene;
        REQUIRE(scene.ready);
        const ObjectHandle recording = scene.NewAsset<PlumeRecording>(OtherPackageId + 4);
        REQUIRE(!recording.IsNull());
        PlumeRecording* value = scene.At<PlumeRecording>(recording);
        value->layoutHash.bytes[0] = 0xAB;
        value->startTime = 0.5f;
        value->frameInterval = 1.0f / 30.0f;
        value->frameCount = 90;
        value->attributeCaptureMode = PlumeRecordingCaptureMode::ExplicitAttributes;
        REQUIRE(value->explicitAttributes.TryPushBack(scene.Of("Particles.Position")).IsOk());
        const PlumeRecording* copy = scene.Loaded<PlumeRecording>(scene.RoundTrip());
        REQUIRE(copy != nullptr);
        CHECK(copy->layoutHash.bytes[0] == 0xAB);
        CHECK(copy->startTime == 0.5f && copy->frameCount == 90);
        CHECK(copy->frameInterval == 1.0f / 30.0f);
        CHECK(copy->attributeCaptureMode == PlumeRecordingCaptureMode::ExplicitAttributes);
        CHECK(copy->explicitAttributes.Size() == 1);
    }

    {
        Scene scene;
        REQUIRE(scene.ready);
        const ObjectHandle analytic = scene.NewAsset<AnalyticEmitterTemplate>(OtherPackageId + 5);
        REQUIRE(!analytic.IsNull());
        AnalyticEmitterTemplate* value = scene.At<AnalyticEmitterTemplate>(analytic);
        REQUIRE(value->allowedModules.TryPushBack(scene.Of("InitializeParticle")).IsOk());
        REQUIRE(value->allowedModules.TryPushBack(scene.Of("AddVelocity")).IsOk());
        const AnalyticEmitterTemplate* copy =
            scene.Loaded<AnalyticEmitterTemplate>(scene.RoundTrip());
        REQUIRE(copy != nullptr);
        REQUIRE(copy->allowedModules.Size() == 2);
        CHECK(copy->allowedModules[1] == scene.Of("AddVelocity"));
    }

    {
        Scene scene;
        REQUIRE(scene.ready);
        const ObjectHandle rules = scene.NewAsset<PlumeValidationRuleSet>(OtherPackageId + 6);
        REQUIRE(!rules.IsNull());
        PlumeValidationRuleSet* value = scene.At<PlumeValidationRuleSet>(rules);
        auto slot = value->rules.TryEmplaceBack();
        REQUIRE(static_cast<bool>(slot));
        REQUIRE(slot.Value()
                    ->Emplace<PlumeValidationRule>(scene.Source().Types(),
                                                   scene.Source().ObjectAllocator())
                    .IsOk());
        slot.Value()->Get<PlumeValidationRule>()->enabled = false;
        const PlumeValidationRuleSet* copy =
            scene.Loaded<PlumeValidationRuleSet>(scene.RoundTrip());
        REQUIRE(copy != nullptr);
        REQUIRE(copy->rules.Size() == 1);
        const PlumeValidationRule* rule = copy->rules[0].Get<PlumeValidationRule>();
        REQUIRE(rule != nullptr);
        CHECK(!rule->enabled);
    }
}

TEST(Plume_ParameterArchiveRoundTripAndErrors) {
    Scene scene;
    REQUIRE(scene.ready);
    const PlumeEnumValue qualities[] = {{"Low", 0}, {"High", 1}};
    auto quality = PlumeTypeRegistry::RegisterEnum("PlumeArchiveQuality", qualities);
    REQUIRE(static_cast<bool>(quality));

    // 저장소에 넣을 수 있는 내장 타입 전부 + 등록 enum.
    PlumeParameterStore source;
    const PlumeTypeId types[] = {
        PlumeTypes::Float,   PlumeTypes::Half,         PlumeTypes::Vec2,     PlumeTypes::Vec3,
        PlumeTypes::Vec4,    PlumeTypes::HalfVec2,     PlumeTypes::HalfVec3, PlumeTypes::HalfVec4,
        PlumeTypes::Color,   PlumeTypes::Quat,         PlumeTypes::Matrix,   PlumeTypes::Position,
        PlumeTypes::Int,     PlumeTypes::Bool,         PlumeTypes::Id,       PlumeTypes::RandInfo,
        PlumeTypes::Double,  PlumeTypes::Object,       PlumeTypes::Material, PlumeTypes::StaticMesh,
        PlumeTypes::Texture, PlumeTypes::RenderTarget, PlumeTypes::DataPort, quality.Value()};
    uint32 objectSlot = 1;
    for (const PlumeTypeId type : types) {
        char name[32] = "P.";
        const StringView typeName = PlumeTypeRegistry::Name(type);
        platform::MemoryCopy(name + 2, typeName.Data(), typeName.ByteCount());
        auto added = source.AddParameter(StringView(name, 2 + typeName.ByteCount()), type);
        REQUIRE(static_cast<bool>(added));
        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
        if (layout->typeClass == PlumeTypeClass::Object) {
            ObjectHandle handle{1, objectSlot++, 1};
            REQUIRE(source.SetObject(source.NameAt(added.Value()), handle).IsOk());
        } else if (layout->typeClass == PlumeTypeClass::DataPort) {
            ObjectHandle handle{1, objectSlot++, 1};
            REQUIRE(source.SetPort(source.NameAt(added.Value()), handle).IsOk());
        } else if (type == PlumeTypes::Position) {
            REQUIRE(
                source.SetPosition(source.NameAt(added.Value()), Vec3d(1.0e9, 2.5, -3.25)).IsOk());
        } else {
            Array<uint8> bytes(scene.env.allocator);
            REQUIRE(bytes.TryResize(layout->valueBytes).IsOk());
            for (usize index = 0; index < bytes.Size(); ++index) {
                bytes[index] = static_cast<uint8>(index * 7 + added.Value());
            }

            if (type == PlumeTypes::Half || type == PlumeTypes::HalfVec2 ||
                type == PlumeTypes::HalfVec3 || type == PlumeTypes::HalfVec4) {
                platform::MemoryZero(bytes.Data(), bytes.Size());
            }

            // bool은 0 또는 -1, enum은 선언한 값만 된다.
            if (type == PlumeTypes::Bool || type == quality.Value()) {
                const int32 valid = type == PlumeTypes::Bool ? -1 : 1;
                platform::MemoryCopy(bytes.Data(), &valid, sizeof(valid));
            }

            REQUIRE(source.SetValueAt(added.Value(), bytes.View()).IsOk());
        }
    }

    Array<PlumeStoredParameter> stored(scene.env.allocator);
    Array<ObjectHandle> objects(scene.env.allocator);
    REQUIRE(SavePlumeParameters(source, scene.env.names, stored, objects).IsOk());
    REQUIRE(stored.Size() == sizeof(types) / sizeof(types[0]));
    CHECK(objects.Size() == 6);
    PlumeParameterStore target;
    REQUIRE(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, target).IsOk());
    REQUIRE(target.Count() == source.Count());
    for (int32 index = 0; index < source.Count(); ++index) {
        CHECK(target.NameAt(index) == source.NameAt(index));
        CHECK(target.TypeAt(index) == source.TypeAt(index));
        CHECK(asset_test::SameBytes(target.ValueAt(index), source.ValueAt(index)));
    }

    CHECK(target.GetPosition("P.position").Value() == Vec3d(1.0e9, 2.5, -3.25));
    CHECK(target.GetObject("P.texture").Value() == source.GetObject("P.texture").Value());
    CHECK(target.GetPort("P.dataPort").Value() == source.GetPort("P.dataPort").Value());

    // 오류는 저장소를 바꾸지 않는다(매개변수 수와 기존 값 그대로).
    PlumeParameterStore untouched;
    REQUIRE(untouched.AddParameter("Keep", PlumeTypes::Int).IsOk());
    REQUIRE(untouched.SetInt("Keep", 77).IsOk());
    const auto keptOnly = [&untouched]() noexcept {
        return untouched.Count() == 1 && untouched.GetInt("Keep").Value() == 77;
    };
    stored[3].type = scene.Of("noSuchType");
    CHECK(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, untouched).Error() ==
          ErrorCode::NotFound);
    CHECK(keptOnly());
    stored[3].type = scene.Of("vec3");
    REQUIRE(stored[3].value.TryResize(11).IsOk());
    CHECK(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, untouched).Error() ==
          ErrorCode::CorruptData);
    CHECK(keptOnly());
    REQUIRE(stored[3].value.TryResize(12).IsOk());
    CHECK(LoadPlumeParameters(stored.View(), Span<const ObjectHandle>(objects.Data(), 5),
                              scene.env.names, untouched)
              .Error() == ErrorCode::CorruptData);
    CHECK(keptOnly());
    stored[0].type = scene.Of("parameterMap");
    REQUIRE(stored[0].value.TryResize(0).IsOk());
    CHECK(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, untouched).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(keptOnly());
    stored[0].type = scene.Of("float");
    REQUIRE(stored[0].value.TryResize(4).IsOk());

    // 목록 안에서 이름이 겹쳐도 AlreadyExists이고 그때까지 더한 것은 지운다.
    const Name secondName = stored[1].name;
    stored[1].name = stored[0].name;
    CHECK(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, untouched).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(keptOnly());
    stored[1].name = secondName;

    // store에 같은 이름이 이미 있어도 AlreadyExists다.
    REQUIRE(untouched.AddParameter("P.int", PlumeTypes::Int).IsOk());
    CHECK(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, untouched).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(untouched.Count() == 2);
    CHECK(untouched.NameAt(0) == StringView("Keep"));
    CHECK(untouched.NameAt(1) == StringView("P.int"));
    CHECK(untouched.GetInt("Keep").Value() == 77);

    // 결합이 있는 store(원본이든 대상이든)는 받지 않는다.
    PlumeParameterStore boundSource;
    PlumeParameterStore boundTarget;
    REQUIRE(boundSource.Bind(boundTarget).IsOk());
    CHECK(
        LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, boundSource).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(
        LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, boundTarget).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(boundSource.Count() == 0 && boundTarget.Count() == 0);
    boundSource.UnbindAll();

    // 다른 pool의 이름·타입 토큰은 검사 단계에서 StaleHandle로 실패하고 저장소를 바꾸지 않는다.
    NamePool foreign(scene.env.allocator);
    REQUIRE(foreign.Initialize().IsOk());
    auto foreignName = foreign.TryIntern("P.vec2");
    REQUIRE(static_cast<bool>(foreignName));
    PlumeParameterStore fresh;
    const Name vec2Name = stored[2].name;
    stored[2].name = foreignName.Value();
    CHECK(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, fresh).Error() ==
          ErrorCode::StaleHandle);
    CHECK(fresh.Count() == 0);
    stored[2].name = vec2Name;
    auto foreignType = foreign.TryIntern("vec2");
    REQUIRE(static_cast<bool>(foreignType));
    stored[2].type = foreignType.Value();
    CHECK(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, fresh).Error() ==
          ErrorCode::StaleHandle);
    CHECK(fresh.Count() == 0);
}

TEST(Plume_ParameterArchiveBoolEnumStruct) {
    Scene scene;
    REQUIRE(scene.ready);
    const PlumeEnumValue levels[] = {{"Off", 0}, {"On", 5}};
    auto level = PlumeTypeRegistry::RegisterEnum("PlumeArchiveLevel", levels);
    REQUIRE(static_cast<bool>(level));
    const PlumeStructMember members[] = {
        {"Weight", PlumeTypes::Float}, {"Count", PlumeTypes::Int}, {"Level", level.Value()}};
    auto pair = PlumeTypeRegistry::RegisterStruct("PlumeArchivePair", members);
    REQUIRE(static_cast<bool>(pair));
    const PlumeTypeLayout* pairLayout = PlumeTypeRegistry::Layout(pair.Value());
    REQUIRE(pairLayout != nullptr && pairLayout->valueBytes == 12);

    PlumeParameterStore source;
    REQUIRE(source.AddParameter("S.Flag", PlumeTypes::Bool).IsOk());
    REQUIRE(source.AddParameter("S.Level", level.Value()).IsOk());
    REQUIRE(source.AddParameter("S.Pair", pair.Value()).IsOk());
    REQUIRE(source.SetBool("S.Flag", true).IsOk());
    const int32 on = 5;
    REQUIRE(source
                .SetValue("S.Level", level.Value(),
                          Span<const uint8>(reinterpret_cast<const uint8*>(&on), sizeof(on)))
                .IsOk());
    uint8 pairBytes[12] = {};
    const float weight = 2.5f;
    const int32 count = 7;
    platform::MemoryCopy(pairBytes, &weight, sizeof(weight));
    platform::MemoryCopy(pairBytes + 4, &count, sizeof(count));
    platform::MemoryCopy(pairBytes + 8, &on, sizeof(on));
    REQUIRE(source.SetValue("S.Pair", pair.Value(), Span<const uint8>(pairBytes, 12)).IsOk());

    Array<PlumeStoredParameter> stored(scene.env.allocator);
    Array<ObjectHandle> objects(scene.env.allocator);
    REQUIRE(SavePlumeParameters(source, scene.env.names, stored, objects).IsOk());
    REQUIRE(stored.Size() == 3);
    CHECK(stored[1].type == scene.Of("PlumeArchiveLevel"));
    CHECK(stored[2].type == scene.Of("PlumeArchivePair"));

    // 왕복: bool·enum·struct 값 byte가 같다.
    PlumeParameterStore target;
    REQUIRE(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, target).IsOk());
    REQUIRE(target.Count() == 3);
    CHECK(target.GetBool("S.Flag").Value());
    for (int32 index = 0; index < 3; ++index) {
        CHECK(target.TypeAt(index) == source.TypeAt(index));
        CHECK(asset_test::SameBytes(target.ValueAt(index), source.ValueAt(index)));
    }

    // bool 값은 0 또는 -1만 된다.
    stored[0].value[0] = 1;
    stored[0].value[1] = 0;
    stored[0].value[2] = 0;
    stored[0].value[3] = 0;
    PlumeParameterStore rejected;
    CHECK(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, rejected).Error() ==
          ErrorCode::CorruptData);
    CHECK(rejected.Count() == 0);
    platform::MemoryZero(stored[0].value.Data(), stored[0].value.Size());
    REQUIRE(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, rejected).IsOk());
    CHECK(!rejected.GetBool("S.Flag").Value());

    // enum 값은 선언한 값만 된다(1은 선언 안 됨).
    stored[1].value[0] = 1;
    PlumeParameterStore badEnum;
    CHECK(LoadPlumeParameters(stored.View(), objects.View(), scene.env.names, badEnum).Error() ==
          ErrorCode::CorruptData);
    CHECK(badEnum.Count() == 0);
}

} // namespace plume_asset_tests_file
