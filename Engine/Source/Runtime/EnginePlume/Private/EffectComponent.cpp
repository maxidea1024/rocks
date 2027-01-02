#include <EnginePlume/EffectComponent.h>

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EnginePlume/EffectActor.generated.h>
#include <EnginePlume/EffectActor.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/PlumeEffectOwner.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumePortTickGroups.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeRegistry.h>
#include <World/Component.generated.h>
#include <World/World.h>

#include "EnginePlumeLog.h"
#include "PlumeOwnerVelocity.h"

namespace rocks {

namespace {

// 미룬 필드 경고 bit다(PUD170 — 필드마다 한 번).
enum DeferredField : uint32 {
    DeferredOcclusion = 1u << 2,
    DeferredScalability = 1u << 3,
    DeferredLocalPlayer = 1u << 4,
    DeferredPreviewLod = 1u << 5,
};

// bool User 값의 저장 형식이다(int32 −1·0 — PlumeParameterStore::SetBool).
constexpr int32 TrueBoolBits = -1;
constexpr int32 FalseBoolBits = 0;

// 인스턴스 warmup override "시스템 값"이다(PlumeSystemInstance::SetWarmupOverride).
constexpr int32 SystemWarmupTickCount = -1;

// 컴포넌트 tick phase에 대응하는 Plume phase다(UseComponentTickGroup — Physics면 PostPhysics).
uint32 PhaseOfTick(TickPhase phase) noexcept {
    switch (phase) {
    case TickPhase::PrePhysics:
        return PlumePrePhysicsPhase;
    case TickPhase::Physics:
    case TickPhase::PostPhysics:
        return PlumePostPhysicsPhase;
    case TickPhase::LateUpdate:
        return PlumeLateUpdatePhase;
    case TickPhase::PreRender:
        return PlumePreRenderPhase;
    case TickPhase::Count:
        break;
    }

    return PlumePrePhysicsPhase;
}

// 인스턴스가 받는 warmup override인가(PlumeSystemInstance::SetWarmupOverride·AddInstance 조건).
bool IsUsableWarmup(const EffectWarmupOverride& warmup) noexcept {
    return warmup.tickCount >= 0 && math::IsFinite(warmup.tickDelta);
}

// `User.` 접두다(UE FNiagaraUserRedirectionParameterStore — 이름 비교는 접두 없이 한다).
constexpr StringView UserPrefix = "User.";

StringView WithoutUserPrefix(StringView name) noexcept {
    if (!name.StartsWith(UserPrefix)) {
        return name;
    }

    auto rest = name.TryMidBytes(UserPrefix.ByteCount());
    return rest ? rest.Value() : name;
}

bool SameUserName(StringView left, StringView right) noexcept {
    return EqualsIgnoringAsciiCase(WithoutUserPrefix(left), WithoutUserPrefix(right));
}

template <class T>
Span<const uint8> BytesOf(const T& value) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(T));
}

template <class T>
Span<uint8> MutableBytesOf(T& value) noexcept {
    return Span<uint8>(reinterpret_cast<uint8*>(&value), sizeof(T));
}

// 저장소 하나에 저장 형식 값을 쓴다(position은 SetPosition — 저장소가 tile 기준 값을 만든다).
Result<void> WriteUser(PlumeParameterStore& users, StringView name, PlumeTypeId type,
                       Span<const uint8> value) noexcept {
    if (type == PlumeTypes::Position) {
        if (value.Size() != sizeof(Vec3d)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Vec3d position;
        platform::MemoryCopy(&position, value.Data(), sizeof(Vec3d));
        return users.SetPosition(name, position);
    }

    return users.SetValue(name, type, value);
}

PlumeBounds ToBounds(const Optional<Box<double>>& stored) noexcept {
    if (!stored.HasValue()) {
        return PlumeBounds{};
    }

    return PlumeBounds::FromMinMax(stored.Value().min, stored.Value().max);
}

} // namespace

EffectComponent::EffectComponent(Allocator& allocator) noexcept
    : PrimitiveComponent(allocator), parameterOverrides_(allocator),
      parameterOverrideObjects_(allocator), userPortOverrideNames_(allocator),
      userPortOverrideObjects_(allocator), collectionOverrides_(allocator),
      systemFinished(allocator), system_(allocator), emitterBounds_(allocator),
      objectSlots_(allocator), worldObjects_(allocator), userPortOverrideRuntimes_(allocator),
      userPortTable_(allocator), retiredUserPorts_(allocator) {
    // solo 보조 tick이다(8.23절 — 걸기는 solo 활성 때).
    DeclareTickFunction(EffectSoloTickFunction);
    // UE UNiagaraComponent 생성자 값이다(NC:639–696 — 충돌 profile은 DefaultCollisionProfileName).
    generateOverlapEvents_ = false;
    receivesDecals_ = false;
}

Result<void> EffectComponent::SetSystem(const SoftObjectRef<PlumeSystem>& system,
                                        bool resetOverrides) noexcept {
    if (system == system_) {
        return Result<void>::Success();
    }

    const bool wasActive = WasRequestedActive();
    if (auto assigned = system_.TryAssign(system); !assigned) {
        return assigned;
    }

    ChangeSystem(wasActive, resetOverrides);
    return Result<void>::Success();
}

bool EffectComponent::WasRequestedActive() const noexcept {
    // 실행 요청 상태로 이전 활성을 본다(UE SetAsset bWasActive). 준비 대기도 활성 요청이다.
    const PlumeSystemInstance* instance = Instance();
    return awaitingReady_ || (instance != nullptr &&
                              instance->RequestedExecutionState() == PlumeExecutionState::Active);
}

void EffectComponent::ChangeSystem(bool wasActive, bool resetOverrides) noexcept {
    // 옛 인스턴스·요청을 놓는다(완료 알림, 파괴 요청 없음 — PUD173).
    DestroyInstance();
    ReleaseSystem();
    data_ = SharedPtr<const PlumeSystemRuntimeData>();
    // 실행 설정이 없으니 User 포트 override 실행 객체를 뗀다(새 실행 설정이 다시 만든다).
    RebuildUserPortRuntimes();
    awaitingReady_ = false;
    awaitingReset_ = false;
    loadFailed_ = false;
    // 빈 참조면 여기서 끝낸다(UE SetAsset의 if (Asset) — PUD174).
    if (system_.asset.IsNull()) {
        return;
    }

    if (resetOverrides) {
        // World 객체 값을 먼저 비우고(객체 되돌림이 그 이름을 건너뛰지 않게 — 9.15.4절), 객체
        // lease를 놓고(저장소 되돌림은 인스턴스가 이미 없다) override 둘과 User 포트 override를
        // 함께 비운다(9.10.7절).
        worldObjects_.Clear();
        ReleaseObjectLoads();
        parameterOverrides_.Clear();
        parameterOverrideObjects_.Clear();
        ClearUserPortOverrides();
    }

    if (IsRegistered()) {
        RequestSystem();
        if (autoActivate || wasActive) {
            Activate(false);
        }
    }
}

Result<void>
EffectComponent::ApplyLoadedSystem(AssetId requested,
                                   SharedPtr<const PlumeSystemRuntimeData> data) noexcept {
    // 늦게 끝난 옛 요청이 바뀐 참조 자리에 들어가지 않게 대조한다(ERD64).
    if (requested.IsNull() || !data || system_.asset != requested ||
        system_.objectPath.ByteCount() != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    data_ = Move(data);
    loadFailed_ = false;
    // 자산이 정해졌으니 자산의 렌더 덮어쓰기를 컴포넌트 필드에 쓴다(UE SetAsset, NC:4676–4686).
    ApplyRenderOverrides();
    // 자산 고정 경계가 바뀌었을 수 있다(SceneBounds의 대체 값 — 컴포넌트 bounds 캐시를 버린다).
    InvalidateBounds();
    // 선언을 알게 됐으니 객체 slot의 기대 타입·거절을 다시 맞추고 User 포트 override 실행 객체를
    // 새 실행 설정으로 다시 만든다(10.17.4절·9.10.7절 — 활성 전).
    SyncObjectLoads(IsRegistered());
    RebuildUserPortRuntimes();
    if (awaitingReady_) {
        const bool reset = awaitingReset_;
        awaitingReady_ = false;
        awaitingReset_ = false;
        Activate(reset);
    }

    return Result<void>::Success();
}

void EffectComponent::Activate(bool reset) noexcept {
    // reset 활성은 렌더 경계를 지운다(UE ActivateInternal, NC:1295–1299 — 비활성은 지우지 않는다).
    if (reset && sceneBounds_.valid) {
        sceneBounds_ = PlumeBounds{};
        InvalidateBounds();
    }

    // 1) 자산이 없으면 인스턴스를 지우고 끝낸다(UE NC 1311–1319).
    if (system_.asset.IsNull()) {
        DestroyInstance();
        Log::Warning(LogEnginePlume, "Effect component was not activated: it has no Plume system");
        return;
    }

    // 2) 그릴 수 없는 World(subsystem 없음·정리됨)면 끝낸다. 자동 파괴면 그대로 두면 끝나지
    //    않으므로 파괴한다(UE NC 1324–1333).
    PlumeWorldSubsystem* subsystem = Subsystem();
    if (subsystem == nullptr || subsystem->IsCleanedUp()) {
        DestroyIfUnplayable();
        return;
    }

    // 3) 등록 전이면 끝낸다.
    if (!IsRegistered()) {
        return;
    }

    // 4) 인스턴스가 다른 공유 값(바뀐 자산)으로 돌면 외부 완료로 처리하고 지운다(UE NC 1347–1352).
    if (!effect_.IsNull() && (Instance() == nullptr || effectData_ != data_.Get())) {
        DestroyInstance();
    }

    // 5) 로드가 실패했으면 경고하고 끝낸다(PUD175). 준비 전이면 준비 뒤로 미룬다(UE NC 1369–1376).
    if (!data_ && loadFailed_) {
        Log::Warning(LogEnginePlume,
                     "Effect component was not activated: Plume system {Asset} failed to load",
                     system_.asset);
        // 완료가 오지 않으므로 여기서 없앤다.
        DestroyIfUnplayable();
        return;
    }

    if (!data_) {
        awaitingReady_ = true;
        awaitingReset_ = reset;
        return;
    }

    awaitingReady_ = false;
    awaitingReset_ = false;
    PlumeSystemInstance* instance = Instance();
    // 6) reset이 아니고 컴포넌트·인스턴스가 이미 돌면 끝낸다(UE NC 1464–1474).
    if (!reset && active_ && instance != nullptr &&
        instance->RequestedExecutionState() == PlumeExecutionState::Active &&
        instance->ActualExecutionState() == PlumeExecutionState::Active) {
        return;
    }

    // 7) 일시정지를 풀고 활성 플래그를 켠다(UE SetPausedInternal(false)·SetActiveFlag).
    paused_ = false;
    if (instance != nullptr) {
        (void)instance->SetPaused(false);
    }

    active_ = true;
    WarnDeferredFields();
    fullyComplete_ = false;
    // solo 보조 tick 경고는 활성마다 한 번이다(8.23절).
    soloTransformWarned_ = false;
    soloVelocityWarned_ = false;
    soloTickWarned_ = false;
    // 8) 인스턴스를 더하거나 재설정한다. 활성 호출 안의 알림은 무시하고 돌아온 뒤 완료를 본다
    //    (PUD171 — UE NC 1540–1544).
    const bool useWarmup = UseWarmupOverride();
    if (instance == nullptr) {
        PlumeInstanceSimSettings settings;
        settings.randomSeedOffset = randomSeedOffset;
        // Export 포트 handler가 받는 시스템 자산이다(Docs/Design/Plume/09-DataPorts/
        // 09.15-Pu8f4ExportPort.ko.md 9.15.5절).
        settings.systemAsset = GetSystem().asset;
        if (useWarmup) {
            settings.warmupTickCount = warmupOverride.Value().tickCount;
            settings.warmupTickDelta = warmupOverride.Value().tickDelta;
        }

        // override·소유자 속도는 첫 warmup 전에 들어간다(PUD153 — UE Init이 값을 묶은 뒤 ReInit).
        Array<PlumeSimUserParameter> userValues(parameterOverrides_.GetAllocator());
        ResolveOverrides(userValues);
        settings.userValues = userValues.View();
        // User 포트는 override 실행 객체, 없으면 실행 설정 기본값이다(9.10.7절 — 실행 객체는
        // 인스턴스를 지운 뒤에 놓는다). 테이블을 만들지 못했으면(Warning을 냈다) 기본값이다.
        ApplyUserPorts();
        settings.userPorts = userPortTable_.Size() == data_->userPorts.Size()
                                 ? userPortTable_.View()
                                 : data_->userPorts.View();
        settings.ownerVelocity = ActivationOwnerVelocity();
        if (auto transform = TryWorldTransform()) {
            settings.transform = transform.Value();
        } else {
            // 단위 변환으로 시작한다(첫 phase 항목이 소유자 변환을 다시 넣는다 — PUD176).
            Log::Warning(LogEnginePlume,
                         "Effect of {System} starts at the identity transform: the component world "
                         "transform is not usable ({Error})",
                         data_->name.View(), ErrorCodeName(transform.Error()));
        }

        PlumeEffectOwner owner;
        owner.component = Handle();
        owner.onComplete = &EffectComponent::OnEffectComplete;
        owner.phaseOf = &EffectComponent::PhaseOfEffect;
        owner.collectionsOf = &EffectComponent::CollectionsOfEffect;
        // 더할 때의 phase는 포트 데이터 전 값이라 경고하지 않는다(아래 다시 계산이 한 번 경고한다).
        const uint32 addedPhase = ComputePhase(false);
        activating_ = true;
        auto added = subsystem->AddEffect(data_, addedPhase, owner, settings);
        activating_ = false;
        if (!added) {
            // 인스턴스 없는 활성은 완료다(UE 인스턴스 없음 → OnSystemComplete(true) — PUD176).
            Log::Warning(LogEnginePlume, "Effect of {System} was not added ({Error})",
                         data_->name.View(), ErrorCodeName(added.Error()));
            Complete();
            return;
        }

        effect_ = added.Value();
        effectData_ = data_.Get();
        // 더하기가 활성 1이다(PlumeWorldSubsystem::AddEffect).
        activation_ = 1;
        // 인스턴스의 포트 tick 그룹으로 phase를 다시 정한다(9.10.8절 — 부모 읽기·포트 충돌 경고는
        // 여기서 한 번). solo는 아래 UpdateSoloMode가 정하므로 아직 묶음 phase다.
        if (const uint32 phase = CalculatePhase(); phase != addedPhase) {
            if (auto set = subsystem->SetEffectPhase(effect_, phase); !set) {
                Log::Warning(LogEnginePlume, "Effect of {System} phase was not changed ({Error})",
                             data_->name.View(), ErrorCodeName(set.Error()));
            }
        }

        instance = Instance();
        if (instance != nullptr && fixedBounds_.HasValue()) {
            ApplyInstanceValues(*instance, useWarmup);
        }

        // 이미터 경계 표는 새 인스턴스에만 넣는다(재설정은 인스턴스 값 그대로 — PUD187).
        if (instance != nullptr && !emitterBounds_.IsEmpty()) {
            ApplyEmitterBounds(*instance, true);
        }
    } else {
        auto begun = subsystem->BeginEffectActivation(effect_);
        if (!begun) {
            Log::Warning(LogEnginePlume, "Effect of {System} was not activated ({Error})",
                         data_->name.View(), ErrorCodeName(begun.Error()));
            Complete();
            return;
        }

        activation_ = begun.Value();
        ApplyInstanceValues(*instance, useWarmup);
        // 재설정은 인스턴스 이전 위치가 남아 소유자 속도를 쓰지 않는다(8.22.12절 PU5h3b1).
        ApplyOverrides(*instance);
        activating_ = true;
        auto activated = instance->Activate(PlumeResetMode::ResetSystem);
        activating_ = false;
        if (!activated) {
            Log::Warning(LogEnginePlume, "Effect of {System} was not reset ({Error})",
                         data_->name.View(), ErrorCodeName(activated.Error()));
        }

        // 다시 활성의 warmup이 넣은 미룬 호출을 보낸다(subsystem이 이 활성의 끝을 모른다 —
        // 9.15.5절). 무리 tick 안이면 WrongContext이고 phase 항목 끝이 보낸다.
        (void)subsystem->DeliverDeferredCalls();
    }

    // 9) solo 모드를 정하고 solo면 보조 tick을 건다(UE ActivateInternal 끝 — 8.23절). 아래에서
    //    완료하면 완료 처리가 보조 tick을 푼다.
    UpdateSoloMode();
    instance = Instance();
    if (instance == nullptr || instance->IsComplete()) {
        Complete();
    }
}

void EffectComponent::Deactivate() noexcept {
    awaitingReady_ = false;
    awaitingReset_ = false;
    paused_ = false;
    PlumeSystemInstance* instance = Instance();
    if (instance != nullptr) {
        (void)instance->SetPaused(false);
    }

    if (!active_ || instance == nullptr) {
        active_ = false;
        return;
    }

    // 완료(입자 0)까지 활성으로 남는다(UE NC 1600–1606). 완료 알림이 동기로 오면 그 안에서 플래그가
    // 꺼진다.
    instance->Deactivate(false);
    instance = Instance();
    if (instance == nullptr || instance->IsComplete()) {
        active_ = false;
    }
}

void EffectComponent::DeactivateImmediate() noexcept {
    awaitingReady_ = false;
    awaitingReset_ = false;
    active_ = false;
    if (PlumeSystemInstance* instance = Instance()) {
        instance->Deactivate(true);
    }

    // 완료 알림이 오지 않은 흐름도 완료를 한 번 보장한다(UE NC 1676–1679).
    Complete();
}

void EffectComponent::ResetSystem() noexcept {
    Activate(true);
}

void EffectComponent::ReinitializeSystem() noexcept {
    DestroyInstance();
    Activate(true);
}

Result<void> EffectComponent::SetPaused(bool paused) noexcept {
    paused_ = paused;
    if (PlumeSystemInstance* instance = Instance()) {
        return instance->SetPaused(paused);
    }

    return Result<void>::Success();
}

bool EffectComponent::IsComplete() const noexcept {
    const PlumeSystemInstance* instance = Instance();
    return instance == nullptr || instance->IsComplete();
}

PlumeSystemInstance* EffectComponent::Instance() const noexcept {
    if (effect_.IsNull()) {
        return nullptr;
    }

    const PlumeWorldSubsystem* subsystem = Subsystem();
    return subsystem != nullptr ? subsystem->FindInstance(effect_) : nullptr;
}

Result<void> EffectComponent::SetRenderingEnabled(bool enabled) noexcept {
    renderingEnabled = enabled;
    return Result<void>::Success();
}

bool EffectComponent::IsRenderingEffective() const noexcept {
    return renderingEnabled && (canRenderWhileSeeking || !IsSeeking());
}

Result<void> EffectComponent::SetAllowScalability(bool allow) noexcept {
    static_cast<void>(allow);
    return Result<void>::Failure(ErrorCode::Unsupported);
}

uint32 EffectComponent::CalculatePhase() const noexcept {
    return ComputePhase(true);
}

uint32 EffectComponent::ComputePhase(bool warn) const noexcept {
    // 이번 프레임 데이터가 필요 없는 시스템은 맨 앞이다(UE SI 168–171).
    if (data_ && !data_->requireCurrentFrameData) {
        return PlumePrePhysicsPhase;
    }

    switch (tickBehavior_) {
    case EffectTickBehavior::ForceFirst:
        return PlumePrePhysicsPhase;
    case EffectTickBehavior::ForceLast:
        return PlumePreRenderPhase;
    case EffectTickBehavior::UseComponentTickGroup:
        return PhaseOfTick(GetTickSettings().phase);
    case EffectTickBehavior::UsePrerequisites:
        break;
    }

    // 선행은 부착 부모 주 tick 설정이다(등록·사용 여부와 관계없이 설정 값 — UE
    // max(TickGroup, EndTickGroup), Late hook이면 LateUpdate와 비교). 부모가 없거나 읽지 못하면
    // PrePhysics에서 시작한다.
    uint32 phase = PlumePrePhysicsPhase;
    const ObjectHandle parent = Parent();
    if (!parent.IsNull() && HasWorld()) {
        TickPhase prerequisite = TickPhase::PrePhysics;
        auto read =
            GetWorld().With<Component>(parent, [&prerequisite](Component& component) noexcept {
                const TickSettings& settings = component.GetTickSettings();
                prerequisite = settings.phase;
                if (settings.lateTick && static_cast<uint32>(TickPhase::LateUpdate) >
                                             static_cast<uint32>(prerequisite)) {
                    prerequisite = TickPhase::LateUpdate;
                }

                return Result<void>::Success();
            });
        if (read) {
            phase = PlumeNextPhaseAfter(prerequisite);
        } else if (warn) {
            // 프레임마다 다시 보는 계산은 경고하지 않는다(같은 원인은 활성 때 이미 경고했다 —
            // 8.23절).
            Log::Warning(LogEnginePlume,
                         "Effect phase uses PrePhysics: the attach parent tick settings were not "
                         "read ({Error})",
                         ErrorCodeName(read.Error()));
        }
    }

    // 포트 tick 그룹 요구가 phase를 올린다(9.10.8절, UE CalculateTickGroup — clamp 전 min > max면
    // 경고하고 Plume 범위로만 clamp한다). 인스턴스(포트 데이터)가 없으면 제한 없음이다.
    const PlumeSystemInstance* instance = CurrentInstance();
    if (instance == nullptr) {
        return phase;
    }

    const PlumePortTickGroups groups = instance->PortTickGroups();
    const uint32 required = math::Max(phase, groups.first);
    const uint32 clamped = math::Min(required, PlumePreRenderPhase);
    if (warn && required > groups.last) {
        Log::Warning(LogEnginePlume,
                     "Effect ports require conflicting phases {First} and {Last}; using {Phase}",
                     required, groups.last, clamped);
    }

    return clamped;
}

bool EffectComponent::IsReadyToStart() const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return PrimitiveComponent::IsReadyToStart();
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    const bool pending =
        loader != nullptr && loader->IsPending(Handle(), ComponentPlumeSystemAssetSlot);
    return !pending && PrimitiveComponent::IsReadyToStart();
}

void EffectComponent::OnStart() noexcept {
    PrimitiveComponent::OnStart();
    if (autoActivate) {
        Activate(false);
    }
}

void EffectComponent::OnDisable() noexcept {
    // 꺼진 컴포넌트는 보조 tick이 돌지 않아 solo 인스턴스가 끝나지 않으므로 바로 끝낸다(PUD189).
    // 묶음 인스턴스는 남은 입자를 돌린 뒤 끝난다.
    const PlumeWorldSubsystem* subsystem = Subsystem();
    if (subsystem != nullptr && subsystem->IsEffectSolo(effect_)) {
        DeactivateImmediate();
    } else {
        Deactivate();
    }

    PrimitiveComponent::OnDisable();
}

Result<void> EffectComponent::OnRegister() noexcept {
    if (auto registered = PrimitiveComponent::OnRegister(); !registered) {
        return registered;
    }

    RequestSystem();
    // World는 OnRegister가 성공한 뒤에 등록 표지를 세우므로 여기서는 live로 연다(10.17.4절).
    SyncObjectLoads(true);
    return Result<void>::Success();
}

void EffectComponent::OnUnregister() noexcept {
    // 바로 끝내고 지운다(UE NC 2175–2196 — 풀이 없으므로 늘 지운다). 완료 알림은 보내되 파괴
    // 요청은 하지 않는다.
    DestroyInstance();
    ReleaseSystem();
    // World 객체 값은 그 World의 handle이라 비운다(9.15.4절 — 에셋 override는 레벨에 남는다).
    worldObjects_.Clear();
    ReleaseObjectLoads();
    data_ = SharedPtr<const PlumeSystemRuntimeData>();
    // override 객체는 남기고(레벨에 저장된다) 실행 객체만 뗀다.
    RebuildUserPortRuntimes();
    awaitingReady_ = false;
    awaitingReset_ = false;
    DestroyEffectActor();
    PrimitiveComponent::OnUnregister();
}

void EffectComponent::DestroyEffectActor() noexcept {
    if (!HasWorld()) {
        return;
    }

    // 이 컴포넌트만 파괴될 때다(편집 World도 파괴 때 OnUnregister를 받는다 — OnDestroy는 깨어난
    // 객체만 받는다). Actor가 이미 파괴 대기면(Actor와 함께 정리·World 끝) 할 것이 없다. 서버가
    // 살려 둔 Actor는 서버가 없앤다.
    World& world = GetWorld();
    const ObjectHandle owner = GetOwner();
    const ObjectHandle self = Handle();
    if (owner.IsNull() || !world.IsPendingDestroy(self) || world.IsPendingDestroy(owner) ||
        world.IsActorHeldByServer(owner)) {
        return;
    }

    (void)world.With<EffectActor>(owner, [&](EffectActor& actor) noexcept {
        if (actor.RootComponent() != self) {
            return;
        }

        if (auto destroyed = world.DestroyActor(owner); !destroyed) {
            Log::Warning(LogEnginePlume, "Effect actor was not destroyed with its effect ({Error})",
                         ErrorCodeName(destroyed.Error()));
        }
    });
}

PlumeWorldSubsystem* EffectComponent::Subsystem() const noexcept {
    if (!HasWorld()) {
        return nullptr;
    }

    return GetWorld().GetSubsystem<PlumeWorldSubsystem>();
}

void EffectComponent::OnEffectComplete(World& world, ObjectHandle component,
                                       PlumeEffectHandle effect, uint64 activation) noexcept {
    (void)world.With<EffectComponent>(component, [&](EffectComponent& owner) noexcept {
        owner.HandleNotice(effect, activation);
        return Result<void>::Success();
    });
}

void EffectComponent::HandleNotice(PlumeEffectHandle effect, uint64 activation) noexcept {
    // 활성 호출 안의 알림은 무시한다(돌아온 뒤 완료를 본다 — PUD171). 다른 인스턴스·지난 활성의
    // 늦은 알림도 버린다(8.22.7절 중복 막기).
    if (activating_ || !(effect == effect_) || activation != activation_) {
        return;
    }

    Complete();
}

void EffectComponent::Complete() noexcept {
    if (fullyComplete_) {
        return;
    }

    // UE OnSystemComplete 차례(NC 1827–1886): 보조 tick 풀기 → 플래그 끄기 → 알림 → 자동 파괴.
    UnregisterSoloTick();
    fullyComplete_ = true;
    active_ = false;
    if (!HasWorld()) {
        return;
    }

    World& world = GetWorld();
    const ObjectHandle self = Handle();
    systemFinished.Broadcast({world.Objects(), world.Access(), self},
                             WeakObjectRef<EffectComponent>(self));
    if (!autoDestroy || suppressDestroy_) {
        return;
    }

    // 받는 함수가 이미 파괴했을 수 있다(World 장부로 다시 본다).
    (void)world.With<EffectComponent>(self, [&](EffectComponent&) noexcept {
        if (auto destroyed = world.DestroyFinishedComponent(self); !destroyed) {
            Log::Warning(LogEnginePlume, "Completed effect component was not destroyed ({Error})",
                         ErrorCodeName(destroyed.Error()));
        }

        return Result<void>::Success();
    });
}

void EffectComponent::DestroyInstance() noexcept {
    active_ = false;
    // 이미 완료한 인스턴스도 보조 tick이 남지 않게 푼다(완료 처리는 한 번만 돈다).
    UnregisterSoloTick();
    if (effect_.IsNull()) {
        return;
    }

    // 인스턴스를 컴포넌트에서 먼저 떼어 낸다: 그 인스턴스의 알림은 handle이 달라 버려지고, 완료
    // 받는 함수가 다시 활성하면 새 인스턴스를 만든다(그 인스턴스는 남는다 — PUD177).
    const PlumeEffectHandle effect = effect_;
    effect_ = PlumeEffectHandle{};
    effectData_ = nullptr;
    activation_ = 0;
    // 바로 끝내 완료를 알린 뒤(파괴 요청은 막는다 — UE DestroyInstanceNotComponent, PUD173) 지운다.
    const bool suppressed = suppressDestroy_;
    suppressDestroy_ = true;
    if (PlumeWorldSubsystem* subsystem = Subsystem()) {
        if (PlumeSystemInstance* instance = subsystem->FindInstance(effect)) {
            instance->Deactivate(true);
        }
    }

    Complete();
    suppressDestroy_ = suppressed;
    if (PlumeWorldSubsystem* subsystem = Subsystem()) {
        if (auto removed = subsystem->RemoveEffect(effect);
            !removed && removed.Error() != ErrorCode::StaleHandle) {
            Log::Warning(LogEnginePlume, "Effect instance was not removed ({Error})",
                         ErrorCodeName(removed.Error()));
        }
    }
}

void EffectComponent::DestroyIfUnplayable() noexcept {
    // 편집하는 레벨에 놓은 이펙트는 시스템이 깨졌어도 지우지 않는다. 고치면 다시 쓴다.
    if (!autoDestroy || !HasWorld() || GetWorld().Kind() == WorldKind::Editor) {
        return;
    }

    if (auto destroyed = GetWorld().DestroyFinishedComponent(Handle()); !destroyed) {
        Log::Warning(LogEnginePlume,
                     "Effect component that can not activate was not destroyed ({Error})",
                     ErrorCodeName(destroyed.Error()));
    }
}

void EffectComponent::RequestSystem() noexcept {
    if (system_.asset.IsNull() || !HasWorld()) {
        return;
    }

    // 새 요청이다(다시 등록한 컴포넌트의 옛 실패 표지를 지운다).
    loadFailed_ = false;

    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(EngineRuntime 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogEnginePlume,
                         "Plume system {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager",
                         system_.asset);
        }

        return;
    }

    if (system_.objectPath.ByteCount() != 0) {
        Log::Warning(LogEnginePlume,
                     "Plume system {Asset} is not loaded: sub-object paths are not supported",
                     system_.asset);
        // 준비 통지가 오지 않으므로 실패 표지를 둔다(활성이 대기에 머물지 않는다 — PUD182).
        loadFailed_ = true;
        return;
    }

    auto requested =
        loader->Request(Handle(), ComponentPlumeSystemAssetSlot, system_.asset,
                        GeneratedType<PlumeSystem>::Id(), &EffectComponent::OnSystemReady);
    if (!requested) {
        Log::Warning(LogEnginePlume, "Plume system {Asset} could not be requested: {Error}",
                     system_.asset, ErrorCodeName(requested.Error()));
        loadFailed_ = true;
    }
}

void EffectComponent::ReleaseSystem() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다(33.3절 4).
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentPlumeSystemAssetSlot);
    }
}

void EffectComponent::RestartSystemLoad() noexcept {
    // 리플렉션 쓰기·undo다: 옛 요청·인스턴스를 놓고 등록된 동안 새로 요청한다(33.3절 1). 활성
    // 중이었으면 준비 뒤 다시 활성한다.
    // override는 비우지 않는다(undo가 따로 되돌린다 — PUD174).
    ChangeSystem(WasRequestedActive(), false);
}

void EffectComponent::OnSystemReady(const ComponentAssetReady& ready) noexcept {
    // 1) 에셋 범위에서 공유 값을 찾거나 만든다(33.4절 — 실패는 함수가 원인을 남긴다).
    ErrorCode error = ready.error;
    SharedPtr<const PlumeSystemRuntimeData> data;
    if (error == ErrorCode::None) {
        auto read = ReadPlumeSystemRuntimeData(ready);
        if (read) {
            data = Move(read.Value());
        } else {
            error = read.Error();
        }
    }

    if (error != ErrorCode::None && ready.refreshed) {
        // 새 판을 읽지 못했다. 옛 값을 그대로 쓴다.
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    // 2) World 범위에서 넣는다. 컴포넌트가 사라졌으면 With가 실패한다(무동작).
    (void)ready.world->With<EffectComponent>(
        ready.component, [&](EffectComponent& component) noexcept {
            if (error != ErrorCode::None) {
                // 늦게 끝난 옛 요청이면 버린다(ERD64).
                if (component.system_.asset != ready.asset) {
                    return Result<void>::Success();
                }

                // 공유 값 없이 실패 표지를 둔다(실패도 준비 — 대기 중 활성은 경고로 끝난다,
                // PUD175).
                Log::Warning(LogEnginePlume, "Plume system {Asset} failed to load: {Error}",
                             ready.asset, ErrorCodeName(error));
                component.loadFailed_ = true;
                if (component.awaitingReady_) {
                    component.awaitingReady_ = false;
                    component.awaitingReset_ = false;
                    component.Activate(false);
                }

                return Result<void>::Success();
            }

            (void)component.ApplyLoadedSystem(ready.asset, Move(data));
            return Result<void>::Success();
        });
}

void EffectComponent::ApplyInstanceValues(PlumeSystemInstance& instance, bool useWarmup) noexcept {
    instance.SetRandomSeedOffset(randomSeedOffset);
    // 없거나 쓸 수 없는 override는 시스템 값(수 −1)이다.
    if (useWarmup) {
        (void)instance.SetWarmupOverride(warmupOverride.Value().tickCount,
                                         warmupOverride.Value().tickDelta);
    } else {
        (void)instance.SetWarmupOverride(SystemWarmupTickCount, 0.0f);
    }

    SetInstanceSystemBounds(instance);
}

void EffectComponent::SetInstanceSystemBounds(PlumeSystemInstance& instance) noexcept {
    if (auto bounds = instance.SetSystemFixedBounds(ToBounds(fixedBounds_)); !bounds) {
        // 앞 활성의 값이 남지 않게 덮기를 지운다(PUD176).
        Log::Warning(
            LogEnginePlume,
            "Effect fixed bounds were not used ({Error}): they are not finite or min > max",
            ErrorCodeName(bounds.Error()));
        (void)instance.SetSystemFixedBounds(PlumeBounds{});
    }
}

bool EffectComponent::UseWarmupOverride() noexcept {
    if (!warmupOverride.HasValue()) {
        return false;
    }

    if (IsUsableWarmup(warmupOverride.Value())) {
        return true;
    }

    Log::Warning(LogEnginePlume,
                 "Effect warmup override ({Count} ticks of {Delta} s) is not usable; the system "
                 "warmup runs instead",
                 warmupOverride.Value().tickCount, warmupOverride.Value().tickDelta);
    return false;
}

Result<void> EffectComponent::SetFloat(StringView name, float value) noexcept {
    return SetParameter(name, PlumeTypes::Float, BytesOf(value));
}

Result<void> EffectComponent::SetInt(StringView name, int32 value) noexcept {
    return SetParameter(name, PlumeTypes::Int, BytesOf(value));
}

Result<void> EffectComponent::SetBool(StringView name, bool value) noexcept {
    const int32 bits = value ? TrueBoolBits : FalseBoolBits;
    return SetParameter(name, PlumeTypes::Bool, BytesOf(bits));
}

Result<void> EffectComponent::SetVec2(StringView name, const Vec2& value) noexcept {
    const float components[] = {value.x, value.y};
    return SetParameter(name, PlumeTypes::Vec2, BytesOf(components));
}

Result<void> EffectComponent::SetVec3(StringView name, const Vec3& value) noexcept {
    const float components[] = {value.x, value.y, value.z};
    return SetParameter(name, PlumeTypes::Vec3, BytesOf(components));
}

Result<void> EffectComponent::SetVec4(StringView name, const Vec4& value) noexcept {
    const float components[] = {value.x, value.y, value.z, value.w};
    return SetParameter(name, PlumeTypes::Vec4, BytesOf(components));
}

Result<void> EffectComponent::SetPosition(StringView name, const Vec3d& value) noexcept {
    return SetParameter(name, PlumeTypes::Position, BytesOf(value));
}

Result<void> EffectComponent::SetQuat(StringView name, const Quat& value) noexcept {
    const float components[] = {value.x, value.y, value.z, value.w};
    return SetParameter(name, PlumeTypes::Quat, BytesOf(components));
}

Result<void> EffectComponent::SetMatrix(StringView name, const Mat4& value) noexcept {
    return SetParameter(name, PlumeTypes::Matrix, BytesOf(value.m));
}

Result<void> EffectComponent::SetColor(StringView name, const LinearColor& value) noexcept {
    const float components[] = {value.r, value.g, value.b, value.a};
    return SetParameter(name, PlumeTypes::Color, BytesOf(components));
}

Result<float> EffectComponent::GetFloat(StringView name) const noexcept {
    float value = 0.0f;
    if (auto got = GetParameter(name, PlumeTypes::Float, MutableBytesOf(value)); !got) {
        return Result<float>::Failure(got.Error());
    }

    return Result<float>::Success(value);
}

Result<int32> EffectComponent::GetInt(StringView name) const noexcept {
    int32 value = 0;
    if (auto got = GetParameter(name, PlumeTypes::Int, MutableBytesOf(value)); !got) {
        return Result<int32>::Failure(got.Error());
    }

    return Result<int32>::Success(value);
}

Result<bool> EffectComponent::GetBool(StringView name) const noexcept {
    int32 bits = FalseBoolBits;
    if (auto got = GetParameter(name, PlumeTypes::Bool, MutableBytesOf(bits)); !got) {
        return Result<bool>::Failure(got.Error());
    }

    return Result<bool>::Success(bits != FalseBoolBits);
}

Result<Vec2> EffectComponent::GetVec2(StringView name) const noexcept {
    float components[2] = {};
    if (auto got = GetParameter(name, PlumeTypes::Vec2, MutableBytesOf(components)); !got) {
        return Result<Vec2>::Failure(got.Error());
    }

    return Result<Vec2>::Success(Vec2(components[0], components[1]));
}

Result<Vec3> EffectComponent::GetVec3(StringView name) const noexcept {
    float components[3] = {};
    if (auto got = GetParameter(name, PlumeTypes::Vec3, MutableBytesOf(components)); !got) {
        return Result<Vec3>::Failure(got.Error());
    }

    return Result<Vec3>::Success(Vec3(components[0], components[1], components[2]));
}

Result<Vec4> EffectComponent::GetVec4(StringView name) const noexcept {
    float components[4] = {};
    if (auto got = GetParameter(name, PlumeTypes::Vec4, MutableBytesOf(components)); !got) {
        return Result<Vec4>::Failure(got.Error());
    }

    return Result<Vec4>::Success(Vec4(components[0], components[1], components[2], components[3]));
}

Result<Vec3d> EffectComponent::GetPosition(StringView name) const noexcept {
    Vec3d value = Vec3d::Zero();
    if (auto got = GetParameter(name, PlumeTypes::Position, MutableBytesOf(value)); !got) {
        return Result<Vec3d>::Failure(got.Error());
    }

    return Result<Vec3d>::Success(value);
}

Result<Quat> EffectComponent::GetQuat(StringView name) const noexcept {
    float components[4] = {};
    if (auto got = GetParameter(name, PlumeTypes::Quat, MutableBytesOf(components)); !got) {
        return Result<Quat>::Failure(got.Error());
    }

    return Result<Quat>::Success(Quat(components[0], components[1], components[2], components[3]));
}

Result<Mat4> EffectComponent::GetMatrix(StringView name) const noexcept {
    Mat4 value;
    if (auto got = GetParameter(name, PlumeTypes::Matrix, MutableBytesOf(value.m)); !got) {
        return Result<Mat4>::Failure(got.Error());
    }

    return Result<Mat4>::Success(value);
}

Result<LinearColor> EffectComponent::GetColor(StringView name) const noexcept {
    float components[4] = {};
    if (auto got = GetParameter(name, PlumeTypes::Color, MutableBytesOf(components)); !got) {
        return Result<LinearColor>::Failure(got.Error());
    }

    return Result<LinearColor>::Success(
        LinearColor(components[0], components[1], components[2], components[3]));
}

Result<void> EffectComponent::SetParameter(StringView name, PlumeTypeId type,
                                           Span<const uint8> value) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 1·2) 선언을 아는 동안(공유 값 있음) 이름·타입을 본다(5.3절 — 조용히 버리지 않는다).
    const PlumeSimUserParameter* declared = FindDeclared(name);
    if (data_ && (declared == nullptr || declared->type != type)) {
        const ErrorCode error = declared == nullptr ? ErrorCode::NotFound : ErrorCode::TypeMismatch;
        Log::Warning(LogEnginePlume, "Effect parameter {Name} was not set ({Error})", name,
                     ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    const StringView storedName = declared != nullptr ? declared->name : name;
    if (PlumeSystemInstance* instance = CurrentInstance()) {
        if (auto written = WriteUser(instance->Users(), storedName, type, value); !written) {
            return written;
        }
    }

    // 4) override에 남긴다(3 — 준비 전이면 검사 없이).
    if (auto stored = StoreOverride(storedName, type, value); !stored) {
        Log::Warning(LogEnginePlume, "Effect parameter {Name} override was not kept ({Error})",
                     name, ErrorCodeName(stored.Error()));
        return stored;
    }

    return Result<void>::Success();
}

Result<void> EffectComponent::GetParameter(StringView name, PlumeTypeId type,
                                           Span<uint8> out) const noexcept {
    // 인스턴스 값 → override → 시스템 기본값 차례다(경고 없음 — 조회 함수).
    const PlumeSimUserParameter* declared = FindDeclared(name);
    if (data_ && declared == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (declared != nullptr && declared->type != type) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (const PlumeSystemInstance* instance = CurrentInstance();
        instance != nullptr && declared != nullptr) {
        const PlumeParameterStore& users = instance->Users();
        if (type == PlumeTypes::Position) {
            auto position = users.GetPosition(declared->name);
            if (!position) {
                return Result<void>::Failure(position.Error());
            }

            platform::MemoryCopy(out.Data(), &position.Value(), sizeof(Vec3d));
            return Result<void>::Success();
        }

        return users.GetValue(declared->name, type, out);
    }

    // 선언과 타입이 다른 override(시스템이 바뀐 뒤 남은 값)는 건너뛰고 기본값을 준다.
    const usize found = FindOverride(name);
    if (found != IndexNone) {
        const PlumeStoredParameter& stored = parameterOverrides_[found];
        NamePool* names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
        auto typeName = names != nullptr ? names->Acquire(stored.type)
                                         : Result<NameLease>::Failure(ErrorCode::WrongContext);
        if (!typeName) {
            return Result<void>::Failure(typeName.Error());
        }

        auto storedType = PlumeTypeRegistry::Find(typeName.Value().View());
        if (!storedType) {
            return Result<void>::Failure(storedType.Error());
        }

        if (storedType.Value() == type) {
            if (stored.value.Size() != out.Size()) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            platform::MemoryCopy(out.Data(), stored.value.Data(), out.Size());
            return Result<void>::Success();
        }

        if (declared == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    if (declared == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 기본값이 비면 0이다(PlumeSimUserParameter).
    if (declared->value.IsEmpty()) {
        platform::MemoryZero(out.Data(), out.Size());
        return Result<void>::Success();
    }

    if (declared->value.Size() != out.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    platform::MemoryCopy(out.Data(), declared->value.Data(), out.Size());
    return Result<void>::Success();
}

const PlumeSimUserParameter* EffectComponent::FindDeclared(StringView name) const noexcept {
    if (!data_) {
        return nullptr;
    }

    for (const PlumeSimUserParameter& parameter : data_->userParameters) {
        if (SameUserName(parameter.name, name)) {
            return &parameter;
        }
    }

    return nullptr;
}

usize EffectComponent::FindWorldObject(StringView name) const noexcept {
    NamePool* names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    if (names == nullptr) {
        return IndexNone;
    }

    for (usize index = 0; index < worldObjects_.Size(); ++index) {
        auto lease = names->Acquire(worldObjects_[index].name);
        if (lease && SameUserName(lease.Value().View(), name)) {
            return index;
        }
    }

    return IndexNone;
}

usize EffectComponent::FindOverride(StringView name) const noexcept {
    if (!HasWorld()) {
        return IndexNone;
    }

    NamePool* names = GetWorld().Objects().Names();
    if (names == nullptr) {
        return IndexNone;
    }

    for (usize index = 0; index < parameterOverrides_.Size(); ++index) {
        auto lease = names->Acquire(parameterOverrides_[index].name);
        if (lease && SameUserName(lease.Value().View(), name)) {
            return index;
        }
    }

    return IndexNone;
}

Result<void> EffectComponent::StoreOverride(StringView name, PlumeTypeId type,
                                            Span<const uint8> value) noexcept {
    NamePool* names = GetWorld().Objects().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    auto internedName = names->TryIntern(name);
    if (!internedName) {
        return Result<void>::Failure(internedName.Error());
    }

    auto internedType = names->TryIntern(PlumeTypeRegistry::Name(type));
    if (!internedType) {
        return Result<void>::Failure(internedType.Error());
    }

    // 값을 먼저 만들어 두고 바꾼다(실패하면 override 그대로).
    PlumeStoredParameter replacement(parameterOverrides_.GetAllocator());
    replacement.name = internedName.Value();
    replacement.type = internedType.Value();
    if (auto copied = replacement.value.TryAppend(value); !copied) {
        return copied;
    }

    const usize found = FindOverride(name);
    if (found != IndexNone) {
        // 객체 override 자리를 값으로 바꾸면(준비 전에만 생긴다) 그 참조를 지운다(10.17.4절).
        const bool wasObject = IsObjectOverride(parameterOverrides_[found]);
        const usize order = wasObject ? ObjectOrderOf(found) : IndexNone;
        parameterOverrides_[found] = Move(replacement);
        if (wasObject) {
            DropObjectOverride(order);
        }

        return Result<void>::Success();
    }

    auto added = parameterOverrides_.TryPushBack(Move(replacement));
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

PlumeSystemInstance* EffectComponent::CurrentInstance() const noexcept {
    if (!data_ || effectData_ != data_.Get()) {
        return nullptr;
    }

    return Instance();
}

void EffectComponent::ResolveOverrides(Array<PlumeSimUserParameter>& resolved) const noexcept {
    if (!HasWorld()) {
        return;
    }

    NamePool* names = GetWorld().Objects().Names();
    // 객체 차례는 한 번 걸으며 센다(항목마다 앞을 다시 세지 않는다).
    usize nextObject = 0;
    for (usize index = 0; index < parameterOverrides_.Size(); ++index) {
        const PlumeStoredParameter& stored = parameterOverrides_[index];
        const usize order = IsObjectOverride(stored) ? nextObject++ : IndexNone;
        auto name = names != nullptr ? names->Acquire(stored.name)
                                     : Result<NameLease>::Failure(ErrorCode::WrongContext);
        auto typeName = names != nullptr ? names->Acquire(stored.type)
                                         : Result<NameLease>::Failure(ErrorCode::WrongContext);
        ErrorCode error = ErrorCode::None;
        const PlumeSimUserParameter* declared = nullptr;
        if (!name || !typeName) {
            error = !name ? name.Error() : typeName.Error();
        } else if (auto type = PlumeTypeRegistry::Find(typeName.Value().View()); !type) {
            error = type.Error();
        } else if (declared = FindDeclared(name.Value().View()); declared == nullptr) {
            error = ErrorCode::NotFound;
        } else if (PlumeTypeRegistry::Layout(declared->type)->typeClass ==
                   PlumeTypeClass::DataPort) {
            // DataPort 선언은 값·객체 override가 아니다(User 포트는 UserPortOverride — 9.10.7절).
            error = ErrorCode::TypeMismatch;
        } else if (PlumeTypeRegistry::Layout(type.Value())->typeClass == PlumeTypeClass::Object) {
            // 객체 override는 준비된 것만 넣는다(대기·실패·건너뜀은 기본 객체 — 10.17.4절).
            const bool hasAsset = order < parameterOverrideObjects_.Size() &&
                                  !parameterOverrideObjects_[order].asset.IsNull();
            if (!ObjectOverrideFits(type.Value(), *declared, hasAsset)) {
                error = ErrorCode::TypeMismatch;
            } else if (order < objectSlots_.Size() &&
                       objectSlots_[order].state == EffectObjectLoad::Ready &&
                       !objectSlots_[order].rejected) {
                PlumeSimUserParameter user{
                    declared->name, declared->type, {}, objectSlots_[order].handle};
                if (auto added = resolved.TryPushBack(user); !added) {
                    error = added.Error();
                }
            }
        } else if (declared->type != type.Value()) {
            error = ErrorCode::TypeMismatch;
        } else if (auto added = resolved.TryPushBack(
                       PlumeSimUserParameter{declared->name, declared->type, stored.value.View()});
                   !added) {
            error = added.Error();
        }

        if (error != ErrorCode::None) {
            Log::Warning(LogEnginePlume,
                         "Effect parameter override {Name} was not applied ({Error})",
                         name ? name.Value().View() : StringView("?"), ErrorCodeName(error));
        }
    }

    // World 객체 값은 에셋 override 뒤에 붙어 이긴다(처음 값·다시 활성 모두 차례대로 들어간다 —
    // 9.15.4절 개정 166).
    ResolveWorldObjects(resolved);
}

void EffectComponent::ApplyOverrides(PlumeSystemInstance& instance) noexcept {
    Array<PlumeSimUserParameter> resolved(parameterOverrides_.GetAllocator());
    ResolveOverrides(resolved);
    for (const PlumeSimUserParameter& user : resolved) {
        const bool object =
            PlumeTypeRegistry::Layout(user.type)->typeClass == PlumeTypeClass::Object;
        if (auto written = object ? instance.Users().SetObject(user.name, user.object, user.space)
                                  : WriteUser(instance.Users(), user.name, user.type, user.value);
            !written) {
            Log::Warning(LogEnginePlume,
                         "Effect parameter override {Name} was not applied ({Error})", user.name,
                         ErrorCodeName(written.Error()));
        }
    }
}

Vec3d EffectComponent::ActivationOwnerVelocity() const noexcept {
    // 소유 Actor 속도다(UE 첫 tick의 OwnerActor->GetVelocity — warmup 첫 tick이 지금 값을 쓰고,
    // warmup이 없으면 첫 phase 항목이 다시 읽는다). 못 읽으면 경고하고 0이다(PUD176).
    auto velocity = ReadOwnerVelocity(GetWorld(), GetOwner());
    if (!velocity) {
        Log::Warning(LogEnginePlume,
                     "Effect owner velocity is zero: the owner actor velocity is not usable "
                     "({Error})",
                     ErrorCodeName(velocity.Error()));
        return Vec3d::Zero();
    }

    return velocity.Value();
}

void EffectComponent::WarnDeferredFields() noexcept {
    struct Check {
        bool changed;
        uint32 bit;
        const char* field;
        const char* stage;
    };

    const Check checks[] = {
        {occlusionQueryMode != EffectOcclusionQueryMode::Default, DeferredOcclusion,
         "occlusionQueryMode", "PU6"},
        {!allowScalability, DeferredScalability, "allowScalability", "PU12"},
        {forceLocalPlayerEffect, DeferredLocalPlayer, "forceLocalPlayerEffect", "PU12"},
#if ROCKS_WITH_EDITOR_DATA
        {previewLodDistance != 0.0f, DeferredPreviewLod, "previewLodDistance", "PU12"},
#endif
    };
    for (const Check& check : checks) {
        if (!check.changed || (deferredWarned_ & check.bit) != 0) {
            continue;
        }

        deferredWarned_ |= check.bit;
        Log::Warning(LogEnginePlume,
                     "Effect component field {Field} is not used yet (stage {Stage}); its value "
                     "has no effect",
                     StringView(check.field), StringView(check.stage));
    }
}

} // namespace rocks
