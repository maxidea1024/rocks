#include "WorldInternal.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionSettings.h>
#include <Config/ConfigContext.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <Platform/SecureRandom.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/MovementEventHold.h>
#include <World/SceneComponent.generated.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Physics/WorldGravity.h>
#include <World/World.h>
#include <World/World.module.generated.h>
#include <World/WorldBoundsSettings.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldLog.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::World)

namespace rocks {

namespace {

// World Registry는 Level 클러스터를 쓴다(Docs/Design/GarbageCollectionScale.ko.md 13.3절).
// WorldOnly 생성은 World가 준 키로만 된다(Docs/Design/LevelPackage/06-World.ko.md 6.7절).
RegistryOptions WorldRegistryOptions(const WorldDesc& desc, const void* creationKey) noexcept {
    RegistryOptions options = desc.objects;
    options.clusters = options.clusters || desc.levelClusters;
    options.policy.worldOnlyCreationKey = creationKey;
    return options;
}

// 목록에 없는 필수 의존을 하나씩 알린다. 다른 모듈의 Subsystem인데 export 키를 선언하지 않으면
// Modular에서 키가 달라 목록에 있어도 찾지 못한다(Docs/Design/BuildTargets 3.8절 BS8e).
void LogUnlistedDependencies(StringView world, Span<const WorldSubsystemType> types) noexcept {
    for (const WorldSubsystemType& type : types) {
        for (const SubsystemKey dependency : type.dependencies) {
            bool listed = false;
            for (const WorldSubsystemType& candidate : types) {
                listed = listed || candidate.key == dependency;
            }

            if (!listed) {
                Log::Error(LogWorld,
                           "World {World} cannot start: subsystem {Subsystem} requires a subsystem "
                           "that is not in the list. If another module offers it, its header must "
                           "declare ROCKS_DECLARE_NATIVE_TYPE_KEY",
                           world, type.name);
            }
        }
    }
}

} // namespace

Result<void> TickSettings::Validate(const TickSettings& settings) noexcept {
    return IsValidTickSettings(settings) ? Result<void>::Success()
                                         : Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool IsValidTickSettings(const TickSettings& settings) noexcept {
    if (!math::IsFinite(settings.intervalSeconds) || settings.intervalSeconds < 0.0) {
        return false;
    }

    // OnTick 단계는 고정(Physics)·LateUpdate 단계와 겹치지 않아야 한다. 그 단계는 전용 hook을 쓴다.
    if (settings.tick) {
        return static_cast<uint32>(settings.phase) < TickPhaseCount &&
               settings.phase != TickPhase::Physics && settings.phase != TickPhase::LateUpdate;
    }

    return true;
}

const char* EndPlayReasonName(EndPlayReason reason) noexcept {
    switch (reason) {
    case EndPlayReason::Destroyed:
        return "Destroyed";
    case EndPlayReason::LevelTransition:
        return "LevelTransition";
    case EndPlayReason::RemovedFromWorld:
        return "RemovedFromWorld";
    case EndPlayReason::Quit:
        return "Quit";
    case EndPlayReason::TryoutEnded:
        return "TryoutEnded";
    }

    return "Unknown";
}

const char* WorldKindName(WorldKind kind) noexcept {
    switch (kind) {
    case WorldKind::Game:
        return "Game";
    case WorldKind::Editor:
        return "Editor";
    case WorldKind::Tryout:
        return "Tryout";
    case WorldKind::Preview:
        return "Preview";
    case WorldKind::Inactive:
        return "Inactive";
    }

    return "Unknown";
}

bool WorldSubsystemGameOnly(const void* owner) noexcept {
    const WorldKind kind = static_cast<const World*>(owner)->Kind();
    return kind == WorldKind::Game || kind == WorldKind::Tryout;
}

bool WorldSubsystemEditorOnly(const void* owner) noexcept {
    return static_cast<const World*>(owner)->Kind() == WorldKind::Editor;
}

bool WorldSubsystemWithPreview(const void* owner) noexcept {
    const WorldKind kind = static_cast<const World*>(owner)->Kind();
    return kind == WorldKind::Game || kind == WorldKind::Editor || kind == WorldKind::Tryout ||
           kind == WorldKind::Preview;
}

namespace {

// WorldSubsystem 기본 생성 판정이다: Game·Editor·Tryout World(UE DoesSupportWorldType 기본 — Game·
// Editor·PIE).
bool DefaultWorldSubsystemWanted(const World& world) noexcept {
    const WorldKind kind = world.Kind();
    return kind == WorldKind::Game || kind == WorldKind::Editor || kind == WorldKind::Tryout;
}

} // namespace

const char* ActorStateName(ActorState state) noexcept {
    switch (state) {
    case ActorState::Constructed:
        return "Constructed";
    case ActorState::Initialized:
        return "Initialized";
    case ActorState::Playing:
        return "Playing";
    case ActorState::PendingDestroy:
        return "PendingDestroy";
    }

    return "Unknown";
}

const char* ComponentStateName(ComponentState state) noexcept {
    switch (state) {
    case ComponentState::Constructed:
        return "Constructed";
    case ComponentState::Initialized:
        return "Initialized";
    case ComponentState::Playing:
        return "Playing";
    case ComponentState::PendingDestroy:
        return "PendingDestroy";
    }

    return "Unknown";
}

Result<void> RegisterWorldTypes(ModuleRegistration& registration) noexcept {
    // 생성 집계 함수가 의존 모듈(CoreTypeBindings)부터 base 먼저 등록하고, 이미 들어온 모듈·이미
    // 등록된 같은 C++ 타입은 lease로 붙잡아 성공한다(멱등). 실패하면 이 호출의 기록을 되돌린다.
    return generated::World::RegisterModuleTypes(registration);
}

World::World(Allocator& allocator, TypeRegistry& types, const WorldDesc& desc) noexcept
    : allocator_(allocator),
      objects_(allocator, types, desc.context, WorldRegistryOptions(desc, &creationKeyTag_)),
      name_(allocator), ticks_(allocator), subsystems_(allocator), subsystemTypes_(desc.subsystems),
      timeStep_(desc.timeStep), actors_(allocator), movedActors_(allocator),
      movedComponents_(allocator), rerootedActors_(allocator), reportedLocalMoves_(allocator),
      actorIndex_(allocator), entityIndex_(allocator), levels_(allocator), levelSlots_(allocator),
      componentRecords_(allocator), componentAnchors_(allocator), componentAnchorFrames_(allocator),
      componentNameCounters_(allocator), pendingStart_(allocator),
      pendingComponentStart_(allocator), destroyActors_(allocator), destroyComponents_(allocator),
      detachedChildren_(allocator), heldChildren_(allocator), regenerationSlots_(allocator),
      regenerationEnded_(allocator), regenerationPlaced_(allocator),
      regenerationListeners_(allocator), regenerationPrepareListeners_(allocator),
      worldSettingsType_(desc.worldSettingsType != TypeId{} ? desc.worldSettingsType
                                                            : ObjectTypeIdOf<WorldSettings>()),
      worldSettingsListeners_(allocator), levelListeners_(allocator), levelReloaders_(allocator),
      streamingProviders_(allocator), loadQueries_(allocator), gcBudget_(desc.gcBudget),
      gcScheduler_(desc.gcScheduler), settings_(desc.settings), tags_(desc.tags),
      collisionProfiles_(allocator), gcSchedule_(desc.gcSchedule) {
    kind_ = desc.kind;
    hasAuthority_ = desc.hasAuthority;
    streamingMode_ = desc.streamingMode;
    isDedicatedServer_ = desc.isDedicatedServer;
    ApplyRpcWorld();
    outer_ = desc.outerSubsystems;
    if (desc.seed) {
        seed_ = *desc.seed;
    } else if (!platform::TryFillSecureRandom(&seed_, sizeof(seed_))) {
        // 난수 없이도 게임은 돈다. 매번 같은 seed라는 것만 알린다.
        seed_ = 0;
        Log::Warning(LogWorld,
                     "World {World} could not read a random seed from the system; seed 0 is used",
                     desc.name);
    }

    registryPolicyConflict_ = desc.objects.policy.worldOnlyCreationKey != nullptr;
    // 이름은 진단용이다. 복사에 실패하면 빈 이름으로 둔다.
    auto named = name_.TryAssign(desc.name);
    (void)named;
    // 맡은 기본값(3.2절 테이블)과 시계 범위를 만든 때부터 맞춘다(WorldSettings 3.4.5절).
    ApplyFrameTimeRange();
}

Result<void> World::AddPhysicsVolume(ObjectHandle volume) noexcept {
    if (volume.IsNull() || physicsVolumes_.Contains(volume)) {
        return Result<void>::Success();
    }

    return physicsVolumes_.TryPushBack(volume);
}

void World::RemovePhysicsVolume(ObjectHandle volume) noexcept {
    const usize index = physicsVolumes_.Find(volume);
    if (index < physicsVolumes_.Size()) {
        (void)physicsVolumes_.TryRemoveAtSwap(index);
    }
}

bool World::HoldOverlaps(ObjectHandle component) noexcept {
    if (movementEventHold_ == nullptr) {
        return false;
    }

    movementEventHold_->Note(component);
    return true;
}

Result<void> World::SetPhysicsScene(PhysicsScene* scene) noexcept {
    // 접점은 Initialized(Subsystem 초기화 중과 BeginPlay 전)와 TearingDown(정리 중)에만 바꾼다 —
    // 게임 진행 중에 바뀌면 body가 다른 장면을 가리킨다(PhysicsModule 7.1.1절).
    if (state_ != WorldState::Initialized && state_ != WorldState::TearingDown) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (scene != nullptr && physicsScene_ != nullptr && physicsScene_ != scene) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    physicsScene_ = scene;
    // 중력 기본값의 출처가 바뀐다(Docs/Design/WorldSettings 3.4.2절 2항). 꽂으면 같은 값이어도
    // 장면에 넘긴다(3.4.3절).
    RefreshSettingsValues(scene != nullptr);
    return Result<void>::Success();
}

Result<void> World::SetNavigationSystem(NavigationSystem* system) noexcept {
    // 물리 장면 접점과 같은 규칙이다(Docs/Design/Navigation 4.6절 NV2a — 진행 중에 바뀌면 질의가
    // 다른 navmesh를 본다).
    if (state_ != WorldState::Initialized && state_ != WorldState::TearingDown) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (system != nullptr && navigationSystem_ != nullptr && navigationSystem_ != system) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    navigationSystem_ = system;
    return Result<void>::Success();
}

Result<void> World::SetBodyMaterialResolver(BodyMaterialResolver* resolver) noexcept {
    // 물리 장면 접점과 같은 규칙이다(PhysicsModule 7.1.31절 PH7a2 — 진행 중에 바뀌면 요청이 다른
    // 접점에 남는다).
    if (state_ != WorldState::Initialized && state_ != WorldState::TearingDown) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (resolver != nullptr && bodyMaterialResolver_ != nullptr &&
        bodyMaterialResolver_ != resolver) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    bodyMaterialResolver_ = resolver;
    return Result<void>::Success();
}

Result<void> World::SetRenderLightScene(RenderLightScene* scene) noexcept {
    // 물리 장면 접점과 같은 규칙이다(Renderer 24.3절 — 진행 중에 바뀌면 광원이 다른 장면에 남는다).
    if (state_ != WorldState::Initialized && state_ != WorldState::TearingDown) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (scene != nullptr && renderLightScene_ != nullptr && renderLightScene_ != scene) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    renderLightScene_ = scene;
    return Result<void>::Success();
}

Result<void> World::SetRenderVisualizerScene(RenderVisualizerScene* scene) noexcept {
    // 광원 접점과 같은 규칙이다(Renderer 39.5e절 RS13d2c).
    if (state_ != WorldState::Initialized && state_ != WorldState::TearingDown) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (scene != nullptr && renderVisualizerScene_ != nullptr && renderVisualizerScene_ != scene) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    renderVisualizerScene_ = scene;
    return Result<void>::Success();
}

Result<void> World::SetRenderTerrainScene(RenderTerrainScene* scene) noexcept {
    // 광원 접점과 같은 규칙이다(Renderer 45.2.1절 TNR1).
    if (state_ != WorldState::Initialized && state_ != WorldState::TearingDown) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (scene != nullptr && renderTerrainScene_ != nullptr && renderTerrainScene_ != scene) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    renderTerrainScene_ = scene;
    return Result<void>::Success();
}

Result<void> World::SetRenderMaterialScene(RenderMaterialScene* scene) noexcept {
    // 광원 접점과 같은 규칙이다(Terrain 14.4.2절 TNR1c2).
    if (state_ != WorldState::Initialized && state_ != WorldState::TearingDown) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (scene != nullptr && renderMaterialScene_ != nullptr && renderMaterialScene_ != scene) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    renderMaterialScene_ = scene;
    return Result<void>::Success();
}

Result<void> World::AddPostProcessSource(ObjectHandle component) noexcept {
    for (const ObjectHandle source : postProcessSources_) {
        if (source == component) {
            return Result<void>::Success();
        }
    }

    return postProcessSources_.TryPushBack(component);
}

void World::RemovePostProcessSource(ObjectHandle component) noexcept {
    for (usize index = 0; index < postProcessSources_.Size(); ++index) {
        if (postProcessSources_[index] == component) {
            postProcessSources_[index] = postProcessSources_[postProcessSources_.Size() - 1];
            (void)postProcessSources_.TryPopBack();
            return;
        }
    }
}

Result<void> World::BuildWorldCollisionProfiles() noexcept {
    if (settings_ == nullptr) {
        collisionProfiles_ = CollisionProfileTable(allocator_);
        return Result<void>::Success();
    }

    const void* registered = settings_->FindSettings(GeneratedType<CollisionSettings>::Id());
    if (registered == nullptr) {
        collisionProfiles_ = CollisionProfileTable(allocator_);
        return Result<void>::Success();
    }

    auto built =
        BuildCollisionProfileTable(*static_cast<const CollisionSettings*>(registered), allocator_);
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    collisionProfiles_ = Move(built.Value());
    // 물리 표면 이름 테이블도 검사한다(PhysicsModule 7.1.32절 PH7b3 — 틀린 칸은 조용히 쓰지 않고
    // 알린다, 같은 번호면 이름 조회는 첫 칸).
    usize badSurface = 0;
    const auto& collision = *static_cast<const CollisionSettings*>(registered);
    if (!ValidatePhysicalSurfaces(collision, &badSurface)) {
        LogContextScope context("World", Name());
        const PhysicalSurfaceName& entry = collision.physicalSurfaces[badSurface];
        Log::Warning(LogWorld,
                     "Physical surface settings entry {Index} (type {Type}, '{Name}') is invalid: "
                     "types must be 1-62, unique and named ({Code})",
                     static_cast<uint64>(badSurface), static_cast<uint32>(entry.type),
                     entry.name.View(), DiagCollisionProfileEntryDropped);
    }

    // 의미 오류로 빠진 항목은 UE처럼 경고로 남긴다(테이블 생성은 실패하지 않는다).
    if (!collisionProfiles_.Diagnostics().IsEmpty()) {
        LogContextScope context("World", Name());
        for (const CollisionProfileDiagnostic& diagnostic : collisionProfiles_.Diagnostics()) {
            Log::Warning(LogWorld,
                         "Collision profile settings entry dropped: kind {Kind}, '{Subject}', "
                         "'{Detail}' ({Code})",
                         static_cast<uint32>(diagnostic.kind), diagnostic.subject.View(),
                         diagnostic.detail.View(), DiagCollisionProfileEntryDropped);
        }
    }

    return Result<void>::Success();
}

World::~World() {
    if (state_ != WorldState::Destroyed) {
        auto finished = Shutdown();
        if (!finished && externalPermits_ != 0) {
            Log::Error(LogWorld, "World destroyed with {Count} external creation permit(s) alive",
                       externalPermits_);
            platform::Fatal("World destroyed while external creation permits are alive");
        }

        if (!finished) {
            platform::Fatal("World destroyed while objects are still borrowed or rooted outside");
        }
    }
}

void World::ReleaseCVarScope() noexcept {
    // 범위를 파괴한다(그 범위의 값은 버리고 자식은 Global에 다시 붙는다 — CVarSystem 8절). 실패는
    // 조용히 버리지 않는다: 다른 스레드에서 World를 끝냈거나(WrongThread) 누가 범위를 먼저
    // 파괴했다(NotFound — 범위는 World가 소유한다). Warning을 남기고 Debug 빌드에서 assert한다.
    if (settings_ == nullptr || cvarScope_.IsGlobal()) {
        return;
    }

    auto destroyed = settings_->DestroyScope(cvarScope_);
    if (!destroyed) {
        Log::Warning(LogWorld, "World {World} could not destroy its CVar scope {Scope}: {Error}",
                     name_.View(), cvarScope_.value, ErrorCodeName(destroyed.Error()));
        if constexpr (IsDebugBuild) {
            ROCKS_ASSERT(destroyed.IsOk());
        }
    }

    cvarScope_ = {};
}

Result<WorldCreationPermit> World::BeginExternalCreation() noexcept {
    if (state_ == WorldState::Created) {
        return Result<WorldCreationPermit>::Failure(ErrorCode::InvalidArgument);
    }

    if (!CanMutate()) {
        return Result<WorldCreationPermit>::Failure(ErrorCode::ShuttingDown);
    }

    if (externalPermits_ == NumericLimits<uint32>::Max()) {
        return Result<WorldCreationPermit>::Failure(ErrorCode::Overflow);
    }

    ++externalPermits_;
    return Result<WorldCreationPermit>::Success(WorldCreationPermit(*this));
}

bool World::CanMutate() const noexcept {
    return state_ == WorldState::Initialized || state_ == WorldState::Playing ||
           state_ == WorldState::EndingPlay;
}

bool World::CanAdoptLevelNow() const noexcept {
    return hookDepth_ == 0 || hookDepth_ == levelStreamingHookDepth_;
}

// --- 초기화·시작 ---

Result<void> World::Initialize() noexcept {
    if (state_ != WorldState::Created) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (hookDepth_ != 0 || inTick_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // World registry는 World의 생성 키 정책이다(LevelPackage 6.7절). 호출자가 WorldDesc::objects에
    // 다른 키나 rejectWorldOnly를 주면 World 객체를 만들 수 없으므로 거부한다(조용히 덮지 않는다).
    if (registryPolicyConflict_ || objects_.Policy().rejectWorldOnly) {
        Log::Error(LogWorld,
                   "World registry options conflict with the world's creation key policy "
                   "(WorldDesc::objects must not set worldOnlyCreationKey or rejectWorldOnly)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto policy = clock_.SetPolicy(timeStep_);
    if (!policy) {
        return policy;
    }

    // 설정 문맥이 있으면 이 World의 CVar 범위를 만든다(Global의 자식 — CVarSystem 14.2절).
    if (settings_ != nullptr) {
        auto created = settings_->CreateScope();
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        cvarScope_ = created.Value();
        // 경계 판정 CVar를 이 문맥에 등록한다(WorldSettings 3.4.4절 — 호스트는 모듈
        // RegisterSettings가 이미 했다. 멱등이라 직접 만든 문맥도 판정이 읽을 수 있다).
        if (auto registered = RegisterWorldBoundsSettings(*settings_); !registered) {
            ReleaseCVarScope();
            return registered;
        }
    }

    // 충돌 profile 테이블이다(CollisionData 9절 CD2). 설정 struct가 등록되지 않은 문맥은 빈
    // 테이블로 둔다.
    if (auto built = BuildWorldCollisionProfiles(); !built) {
        ReleaseCVarScope();
        return built;
    }

    // WorldSettings 클래스는 등록된, 만들 수 있는 WorldSettings 파생이어야 한다(Docs/Design/
    // WorldSettings 2.6절 — 엔진은 시작 때 이미 검사했다. 직접 만든 World의 잘못된 값을 여기서
    // 막는다).
    {
        if (!IsWorldSettingsClass(objects_.Types(), worldSettingsType_)) {
            LogContextScope context("World", Name());
            Log::Error(LogWorld, "WorldDesc::worldSettingsType is not a registered, constructible "
                                 "WorldSettings class");
            ReleaseCVarScope();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    ObjectAccessScope scope(Access());
    auto persistent = CreateLevelInternal("Persistent", true);
    if (!persistent) {
        ReleaseCVarScope();
        return Result<void>::Failure(persistent.Error());
    }

    persistentLevel_ = persistent.Value();

    // Subsystem Initialize가 Actor를 Spawn할 수 있도록 먼저 Initialized로 둔다.
    state_ = WorldState::Initialized;
    // persistent Level의 WorldSettings다(Docs/Design/WorldSettings 2.4절 — UE InitializeNewWorld
    // 자리, 기본값, 저장하지 않음). 실패하면 Created로 되돌린다.
    if (auto settings = SpawnLevelWorldSettings(persistentLevel_, false); !settings) {
        DestroyAllActors(EndPlayReason::Quit);
        while (levels_.Size() != 0) {
            ReleaseLevel(levels_.Size() - 1);
        }

        persistentLevel_ = {};
        ReleaseCVarScope();
        state_ = WorldState::Created;
        return Result<void>::Failure(settings.Error());
    }

    notifiedWorldSettings_ = WorldSettingsActor();
    // 설정 spawn 뒤 값을 읽는다(장면은 아직 없다 — 물리 Subsystem이 꽂을 때 다시 읽는다).
    RefreshWorldSettingsValues();
    Result<void> initialized = Result<void>::Success();
    outerOpen_ = true;
    {
        HookScope hooks(*this);
        // 이 깊이에서는 외부 장부를 묶을 수 있다(Subsystem이 장부 주인을 쥐는 자리 — Prefab
        // 09-Pf3Spawn 12.2.3절). 더 깊은 hook은 그대로 Busy다. 되돌림 Deinitialize도 이 깊이에서
        // 돌지만 묶지 않는다(Initialize 전용 예외).
        subsystemInitHookDepth_ = hookDepth_;
        // 되돌림(이미 초기화한 것의 Deinitialize)에서도 Deinitialize 계약대로 조회 창을 먼저
        // 닫는다.
        initialized = subsystems_.Initialize(subsystemTypes_, *this, &DefaultWorldSubsystemWanted,
                                             &CloseOuterSubsystems);
        subsystemInitHookDepth_ = 0;
    }

    if (!initialized) {
        LogUnlistedDependencies(name_.View(), subsystemTypes_);
        // 그동안 Spawn된 Actor와 Level을 정리하고 Created로 되돌린다. Subsystem Tick 함수는
        // 초기화 중 등록할 수 없지만 표를 함께 비운다(16.8절 ERD195).
        UnregisterSubsystemTickFunctions();
        DestroyAllActors(EndPlayReason::Quit);
        mainLevel_ = {};
        reservedLevel_ = {};
        reservedWorldSettings_ = {};
        notifiedWorldSettings_ = {};
        pendingStart_.Clear();
        pendingComponentStart_.Clear();
        while (levels_.Size() != 0) {
            ReleaseLevel(levels_.Size() - 1);
        }

        persistentLevel_ = {};
        ReleaseCVarScope();
        // 되돌림은 접점을 직접 지운다(곧 Created — 다시 읽지 않고 기본값).
        physicsScene_ = nullptr;
        ResetSettingsValues();
        navigationSystem_ = nullptr;
        bodyMaterialResolver_ = nullptr;
        renderLightScene_ = nullptr;
        renderTerrainScene_ = nullptr;
        renderMaterialScene_ = nullptr;
        renderVisualizerScene_ = nullptr;
        outerOpen_ = false;
        state_ = WorldState::Created;
        return initialized;
    }

    // 생략은 오류가 아니다. 필수 의존 누락만 Warning으로 알린다(조건 거짓은 정상 구성).
    for (const SkippedSubsystem& skipped : subsystems_.Skipped()) {
        if (skipped.reason == SubsystemSkipReason::MissingDependency) {
            LogContextScope context("World", Name());
            Log::Warning(
                LogWorld,
                "Skipped world subsystem {Subsystem}: dependency {Dependency} was not created "
                "({Code})",
                skipped.name, skipped.missing, DiagSubsystemSkippedMissingDependency);
        }
    }

    {
        HookScope hooks(*this);
        for (usize index = 0; index < subsystems_.Count(); ++index) {
            subsystems_.At(index)->PostInitialize(*this);
        }
    }

    // 용량 확보 실패는 tickable이 Tick을 받지 못할 뿐이다(진단은 S14 덤프).
    for (usize index = 0; index < subsystems_.Count(); ++index) {
        WorldSubsystem* subsystem = subsystems_.At(index);
        if (subsystem->IsTickable()) {
            auto added = tickables_.TryPushBack(subsystem);
            (void)added;
        }
    }

    subsystemTypes_ = {};
    return Result<void>::Success();
}

void World::CloseOuterSubsystems(World& world) noexcept {
    world.outerOpen_ = false;
}

Result<void> World::BeginPlay() noexcept {
    // 편집·비활성 World는 게임을 진행하지 않는다(16.4절). EndPlay로 끝난 World는 다시 시작하지
    // 않는다(UE도 EndPlay 뒤 World를 다시 BeginPlay하지 않는다 — 새 World를 만든다).
    if (state_ != WorldState::Initialized || kind_ == WorldKind::Editor ||
        kind_ == WorldKind::Inactive || endedPlay_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (hookDepth_ != 0 || inTick_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ObjectAccessScope scope(Access());
    // Subsystem이 맵을 연 뒤 쓴 WorldSettings 값을 보게 먼저
    // 읽는다(Docs/Design/WorldSettings 3.4.2절).
    RefreshWorldSettingsValues();
    HookScope hooks(*this);
    // UE UWorld::BeginPlay: Subsystem OnWorldBeginPlay → GameMode StartPlay(→ Actor BeginPlay).
    for (usize index = 0; index < subsystems_.Count(); ++index) {
        subsystems_.At(index)->OnWorldBeginPlay(*this);
    }

    if (beginPlayDispatcher_ == nullptr) {
        dispatchingBeginPlay_ = true;
        auto dispatched = DispatchBeginPlay();
        dispatchingBeginPlay_ = false;
        return dispatched;
    }

    dispatchingBeginPlay_ = true;
    beginPlayDispatched_ = false;
    auto started = beginPlayDispatcher_->StartPlay(*this);
    dispatchingBeginPlay_ = false;
    if (beginPlayDispatched_) {
        // 시작은 했다(Playing). StartPlay가 그 뒤 실패했으면 그 오류를 돌려주고, 정리는 EndPlay·
        // Shutdown이 Playing 경로로 한다.
        return started;
    }

    // 시작하지 못했다: OnWorldBeginPlay를 받은 Subsystem이 짝을 잃지 않게 OnWorldEndPlay(역순)로
    // 되돌린다. World는 Initialized에 남고 다시 BeginPlay할 수 있다.
    for (usize index = subsystems_.Count(); index > 0; --index) {
        subsystems_.At(index - 1)->OnWorldEndPlay(*this);
    }

    if (!started) {
        return started;
    }

    LogContextScope context("World", Name());
    Log::Error(LogWorld,
               "BeginPlay dispatch contract violated: StartPlay returned without calling "
               "DispatchBeginPlay ({Code})",
               DiagBeginPlayDispatchContractViolated);
    return Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> World::DispatchBeginPlay() noexcept {
    if (!dispatchingBeginPlay_ || beginPlayDispatched_ || state_ != WorldState::Initialized) {
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "BeginPlay dispatch contract violated: DispatchBeginPlay called {Where} "
                     "({Code})",
                     beginPlayDispatched_ ? "twice" : "outside StartPlay",
                     DiagBeginPlayDispatchContractViolated);
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // StartPlay까지 쓴 값도 플레이의 처음 값이다. 플레이 중에 고정하는 값(3.5절)은 이 뒤로 바뀌지
    // 않는다.
    RefreshWorldSettingsValues();
    beginPlayDispatched_ = true;
    state_ = WorldState::Playing;
    ProcessStarts();
    return Result<void>::Success();
}

Result<void> World::SetBeginPlayDispatcher(BeginPlayDispatcher* dispatcher) noexcept {
    if (state_ != WorldState::Initialized && state_ != WorldState::Created) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    beginPlayDispatcher_ = dispatcher;
    return Result<void>::Success();
}

Result<void> World::EndPlay(EndPlayReason reason) noexcept {
    if (scriptEntryDepth_ != 0) {
        platform::Fatal("World::EndPlay was called inside a script entry; a script stage cannot "
                        "end the World");
    }

    if (state_ != WorldState::Playing) {
        return Result<void>::Success();
    }

    if (inTick_ || hookDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ObjectAccessScope scope(Access());
    // 정리 hook이 낸 지연 변경은 끝에 버린다(7.4절 ERD104 — 대상이 모두 정리된다).
    ChangeTermination termination(*this);
    state_ = WorldState::EndingPlay;
    // 모든 Actor를 그 이유로 정리 대기에 넣고 바로 정리한다(프레임 밖이므로 안전 지점을 기다리지
    // 않는다 — Level마다 레벨 스크립트가 먼저, WorldSettings는 마지막, DestroyAllActors — LD8,
    // DestroyLevel과 같은 규칙).
    DestroyAllActors(reason);
    {
        HookScope hooks(*this);
        for (usize index = subsystems_.Count(); index > 0; --index) {
            subsystems_.At(index - 1)->OnWorldEndPlay(*this);
        }
    }

    // OnWorldEndPlay가 요청한 파괴도 여기서 끝낸다. 정리 hook·OnWorldEndPlay가 Spawn한 Actor는 남아
    // Initialized로 기다리다 Shutdown에서 정리된다(다시 BeginPlay하지 않으므로 시작하지 않는다).
    FlushDestroys();
    outerOpen_ = false;
    endedPlay_ = true;
    state_ = WorldState::Initialized;
    return Result<void>::Success();
}

// --- 조회 ---

World::ActorRecord* World::FindActorRecord(ObjectHandle actor) noexcept {
    const SlotHandle* slot = actorIndex_.Find(actor.slot);
    if (slot == nullptr) {
        return nullptr;
    }

    ActorRecord* record = actors_.Find(*slot);
    return record != nullptr && record->handle == actor ? record : nullptr;
}

const World::ActorRecord* World::FindActorRecord(ObjectHandle actor) const noexcept {
    const SlotHandle* slot = actorIndex_.Find(actor.slot);
    if (slot == nullptr) {
        return nullptr;
    }

    const ActorRecord* record = actors_.Find(*slot);
    return record != nullptr && record->handle == actor ? record : nullptr;
}

World::ComponentSlot World::ComponentSlotAt(ObjectHandle actor, usize index) noexcept {
    auto found = With<Actor>(actor, [index](Actor& owner) noexcept {
        ComponentSlot slot;
        slot.count = owner.components_.Size();
        if (index < slot.count) {
            slot.component = owner.components_[index];
        }

        return slot;
    });
    return found ? found.Value() : ComponentSlot{};
}

ObjectHandle World::FindComponent(ObjectHandle actor, TypeId type) noexcept {
    ObjectAccessScope scope(Access());
    for (usize index = 0;; ++index) {
        const ComponentSlot slot = ComponentSlotAt(actor, index);
        if (index >= slot.count) {
            return {};
        }

        if (slot.component.IsNull() || IsPendingDestroy(slot.component)) {
            continue;
        }

        const auto lease = objects_.AcquireType(Access(), slot.component);
        if (lease && (lease.Value().IsA(type) || lease.Value().Implements(type))) {
            return slot.component;
        }
    }
}

ObjectHandle World::ComponentAt(ObjectHandle actor, usize index) noexcept {
    auto found = With<Actor>(actor, [index](Actor& owner) noexcept {
        return index < owner.components_.Size() ? owner.components_[index] : ObjectHandle{};
    });
    return found ? found.Value() : ObjectHandle{};
}

usize World::ComponentCountOf(ObjectHandle actor) noexcept {
    auto count = With<Actor>(actor, [](Actor& owner) noexcept { return owner.components_.Size(); });
    return count ? count.Value() : 0;
}

Result<ComponentState> World::ReadComponentState(ObjectHandle component) noexcept {
    return With<Component>(component, [](Component& value) noexcept { return value.state_; });
}

bool World::HasActor(ObjectHandle actor) const noexcept {
    return FindActorRecord(actor) != nullptr;
}

Result<ActorState> World::GetActorState(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<ActorState>::Failure(ErrorCode::StaleHandle);
    }

    return Result<ActorState>::Success(record->state);
}

bool World::IsPendingDestroy(ObjectHandle object) const noexcept {
    // 빠른 길: 파괴 대기 객체는 정리가 끝날 때까지 정리 목록에 있다(Actor는 목록에 넣은 뒤 상태를
    // 바꾸고, Component 단독 파괴는 목록에 넣으며, 소유 Actor로 인한 Component는 그 Actor가 목록에
    // 있다 — 정리 round는 처리한 항목만 앞에서 자른다).
    if (destroyActors_.Size() == 0 && destroyComponents_.Size() == 0) {
#if ROCKS_BUILD_DEBUG
        ROCKS_ASSERT(!IsPendingDestroyRecord(object));
#endif
        return false;
    }

    return IsPendingDestroyRecord(object);
}

bool World::IsDestroyRequested(ObjectHandle object) const noexcept {
    if (IsPendingDestroy(object)) {
        return true;
    }

    constexpr uint8 destroyBit = ChangeQueuedBit(DeferredChangeKind::Destroy);
    if (const ActorRecord* record = FindActorRecord(object)) {
        return (record->changeQueued & destroyBit) != 0;
    }

    const ComponentRecord* entry = componentRecords_.Find(object.slot);
    return entry != nullptr && entry->component == object &&
           (entry->changeQueued & destroyBit) != 0;
}

bool World::IsPendingDestroyRecord(ObjectHandle object) const noexcept {
    if (const ActorRecord* record = FindActorRecord(object)) {
        return record->state == ActorState::PendingDestroy;
    }

    const ComponentRecord* entry = componentRecords_.Find(object.slot);
    if (entry == nullptr || entry->component != object) {
        return false;
    }

    if (entry->pendingDestroy) {
        return true;
    }

    const ActorRecord* owner = FindActorRecord(entry->actor);
    return owner != nullptr && owner->state == ActorState::PendingDestroy;
}

ObjectHandle World::GetOwningActor(ObjectHandle object) const noexcept {
    if (FindActorRecord(object) != nullptr) {
        return object;
    }

    const ComponentRecord* entry = componentRecords_.Find(object.slot);
    return entry != nullptr && entry->component == object ? entry->actor : ObjectHandle{};
}

Result<uint64> World::GetSpawnOrder(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<uint64>::Failure(ErrorCode::StaleHandle);
    }

    return Result<uint64>::Success(record->spawnOrder);
}

namespace {

// 안정 key의 종류다. 값이나 섞는 방식을 바꾸면 남겨 둔 World seed로 같은 실행을 되풀이하지 못한다
// (WorldRandomSeed_ValuesStayTheSame가 값을 고정한다).
enum class RandomKeyKind : uint64 {
    World = 1,
    Entity = 2,
    RuntimeSpawn = 3,
    Loose = 4,
    Respawn = 5
};

uint64 MixRandomKey(uint64 seed, RandomKeyKind kind) noexcept {
    return HashCombine(MixHash(seed), static_cast<uint64>(kind));
}

} // namespace

uint64 World::RandomSeedOf(ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return MixRandomKey(seed_, RandomKeyKind::World);
    }

    // 객체에서 Outer를 올라가며 이름을 섞는다. 섞는 순서는 안쪽부터다.
    ObjectAccessScope scope(Access());
    uint64 names = 0;
    // 이름이 늘 들어가는 크기라 할당하지 않는다. 메모리 상태가 seed를 바꾸지 않는다.
    StringBuilder<MaxNameComponentBytes + 1> name(allocator_);
    ObjectHandle current = object;
    const ActorRecord* actor = nullptr;
    for (;;) {
        actor = FindActorRecord(current);
        if (actor != nullptr) {
            const ObjectHandle maker = ParentComponentOf(current);
            if (maker.IsNull()) {
                break;
            }

            // 자식 Actor는 만든 컴포넌트 아래에 있는 것으로 본다. 다시 만들면 값이 달라진다.
            names = HashCombine(names, actor->childNumber);
            current = maker;
            continue;
        }

        name.Clear();
        auto outer = objects_.GetOuter(Access(), current);
        if (!outer || outer.Value().IsNull() || !objects_.GetName(Access(), current, name)) {
            return HashCombine(MixRandomKey(seed_, RandomKeyKind::Loose), ++looseRandomSeeds_);
        }

        names = HashCombine(names, HashStringBytes(name.View()));
        current = outer.Value();
    }

    uint64 key = 0;
    if (actor->runtimeSpawn != 0) {
        key = HashCombine(MixRandomKey(seed_, actor->respawned ? RandomKeyKind::Respawn
                                                               : RandomKeyKind::RuntimeSpawn),
                          actor->runtimeSpawn);
    } else {
        key = HashCombine(
            HashCombine(MixRandomKey(seed_, RandomKeyKind::Entity), actor->entityId.high),
            actor->entityId.low);
    }

    return HashCombine(key, names);
}

Result<ObjectHandle> World::GetActorLevel(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::StaleHandle);
    }

    return Result<ObjectHandle>::Success(record->level);
}

Result<ComponentState> World::GetComponentState(ObjectHandle component) noexcept {
    return ReadComponentState(component);
}

Result<uint32> World::GetComponents(ObjectHandle actor, Span<ObjectHandle> out) noexcept {
    if (FindActorRecord(actor) == nullptr) {
        return Result<uint32>::Failure(ErrorCode::StaleHandle);
    }

    return With<Actor>(actor, [out](Actor& owner) noexcept {
        const usize count = owner.components_.Size();
        for (usize index = 0; index < count && index < out.Size(); ++index) {
            out[index] = owner.components_[index];
        }

        return static_cast<uint32>(count);
    });
}

Result<void> World::Shutdown(EndPlayReason reason) noexcept {
    if (scriptEntryDepth_ != 0) {
        platform::Fatal("World::Shutdown was called inside a script entry; a script stage cannot "
                        "end the World");
    }

    if (state_ == WorldState::Destroyed) {
        return Result<void>::Success();
    }

    // 끝내기를 미루는 Busy 경로도 요청으로 센다(ShutdownRequested).
    shutdownRequested_ = true;
    if (inTick_ || hookDepth_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 바깥 생성 허가가 남아 있으면 그 허가로 만든 객체가 편입 전일 수 있다(LevelPackage 6.7절).
    // 상태를 바꾸지 않고 Busy다(허가를 쥔 쪽이 편입을 끝낼 수 있게). 다시 시도하는 쪽(Engine)이
    // 미룬 사실을 남긴다(inTick·hook의 Busy와 같다).
    if (externalPermits_ != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ObjectAccessScope scope(Access());
    ChangeTermination termination(*this);
    // 게임 진행 중이면 먼저 끝낸다(OnWorldEndPlay는 EndPlay가 부른다).
    if (state_ == WorldState::Playing) {
        auto ended = EndPlay(reason);
        if (!ended) {
            return ended;
        }
    }

    if (state_ != WorldState::TearingDown) {
        const bool initialized = state_ != WorldState::Created;
        state_ = WorldState::TearingDown;
        ticks_.Close();
        // 엔진 단계 콜백을 건 모듈이 World보다 먼저 내려가도 포인터가 남지 않게 비운다.
        for (EngineStageSlot& stage : engineStages_) {
            stage = {};
        }

        // 재생성 묶음이 놓지 않은 자리는 계약 위반이다(크게 알리고 장부 칸을 한 번 놓는다 — 32.76절
        // c6a2-D4).
        ReleaseOpenRegenerationSlots();
        regenerationEnded_.Clear();
        heldChildren_.Clear();
        regenerationPlaced_.Clear();
        // 남은 Actor(EndPlay 뒤 Spawn·Play하지 않은 World)도 종료 이유로 정리한다.
        DestroyAllActors(reason);
        pendingStart_.Clear();
        pendingComponentStart_.Clear();
        tickables_.Clear();
        // Subsystem Tick 함수는 PreDeinitialize 전에 푼다(16.8절 ERD195).
        UnregisterSubsystemTickFunctions();
        lifeSpans_.Clear();
        if (initialized) {
            HookScope hooks(*this);
            // 게임 진행은 EndPlay가 끝냈다(OnWorldEndPlay). 바깥 조회 창 닫기 →
            // PreDeinitialize(역순) → Deinitialize(역순)(16.5절).
            outerOpen_ = false;
            for (usize index = subsystems_.Count(); index > 0; --index) {
                subsystems_.At(index - 1)->PreDeinitialize(*this);
            }

            subsystems_.Deinitialize(*this);
        }

        // 장면을 소유한 Subsystem이 정리됐으므로 남은 접점은 빌린 포인터일 뿐이다.
        physicsScene_ = nullptr;
        navigationSystem_ = nullptr;
        bodyMaterialResolver_ = nullptr;
        renderLightScene_ = nullptr;
        renderTerrainScene_ = nullptr;
        renderMaterialScene_ = nullptr;
        renderVisualizerScene_ = nullptr;
        outerOpen_ = false;

        // 모든 Actor가 정리됐으므로 영구 Level을 포함한 모든 Level 루트를 반환한다.
        while (levels_.Size() != 0) {
            ReleaseLevel(levels_.Size() - 1);
        }

        persistentLevel_ = {};
        mainLevel_ = {};
        reservedLevel_ = {};
        reservedWorldSettings_ = {};
        notifiedWorldSettings_ = {};
        ResetSettingsValues();
        ReleaseCVarScope();
    }

    // 진행 중인 증분 GC를 끝내거나 취소한 뒤 전체 수집으로 남은 저장소를 회수한다.
    if (objects_.CollectionPhase() == GcPhase::Marking) {
        auto cancelled = objects_.CancelCollection(Access());
        (void)cancelled;
    }

    for (uint32 attempt = 0;
         attempt < detail::FullCollectionFinishSteps && objects_.CollectionPhase() != GcPhase::Idle;
         ++attempt) {
        auto stepped =
            objects_.StepCollection(Access(), detail::UnboundedFinishBudget, gcScheduler_);
        if (!stepped) {
            return Result<void>::Failure(stepped.Error());
        }
    }

    for (uint32 attempt = 0; attempt < 8; ++attempt) {
        auto collected = objects_.Collect(Access(), gcScheduler_);
        if (!collected) {
            return Result<void>::Failure(collected.Error());
        }

        if (collected.Value().reclaimed == 0) {
            break;
        }
    }

    auto closed = objects_.Shutdown(Access());
    if (!closed) {
        return closed;
    }

    gcPending_ = false;
    state_ = WorldState::Destroyed;
    return Result<void>::Success();
}

WorldStats World::Stats() const noexcept {
    WorldStats stats;
    stats.levels = static_cast<uint32>(levels_.Size());
    stats.actors = static_cast<uint32>(actors_.Size());
    stats.components = componentCount_;
    for (const ActorRecord& record : actors_) {
        if (record.state == ActorState::PendingDestroy) {
            ++stats.pendingDestroyActors;
        }
    }

    stats.pendingDestroyComponents = static_cast<uint32>(destroyComponents_.Size());
    stats.waitingToStart = static_cast<uint32>(pendingStart_.Size());
    stats.spawnedTotal = spawnedTotal_;
    stats.destroyedTotal = destroyedTotal_;
    stats.ticks = ticks_.Stats();
    stats.engineStageFailures = engineStageFailures_;
    for (uint32 index = 0; index < EngineStageCount; ++index) {
        stats.engineStageNanoseconds[index] = engineStageNanoseconds_[index];
    }

    for (const ActorRecord& record : actors_) {
        // 걸린 타이머와, 시작 전이라 시작 때 걸 initialLifeSpan이다.
        const bool beforeStart =
            record.state == ActorState::Constructed || record.state == ActorState::Initialized;
        if (record.lifeSpanSequence != 0 || (beforeStart && record.initialLifeSpan > 0.0)) {
            ++stats.pendingLifeSpans;
        }
    }

    for (uint32 index = 0; index < TickPhaseCount; ++index) {
        stats.phaseNanoseconds[index] = phaseNanoseconds_[index];
    }

    stats.tickNanoseconds = tickNanoseconds_;
    stats.skippedTicks = skippedTicks_;
    stats.repairedBypasses = repairedBypasses_;
    stats.deferredDestroyFrames = deferredDestroyFrames_;
    stats.deferredChangeApplies = deferredChangeApplies_;
    stats.externalLifecycleFailures = externalLifecycleFailures_;
    stats.externalBorrows = objects_.Stats().borrows;
    return stats;
}

} // namespace rocks
