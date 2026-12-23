#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <EnginePlume/EffectOcclusionQueryMode.h>
#include <EnginePlume/EffectTickBehavior.h>
#include <EnginePlume/EffectWarmupOverride.h>
#include <EnginePlume/PlumeEffectHandle.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/Event.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeAgeDriver.h>
#include <Plume/PlumeAgeUpdateMode.h>
#include <Plume/PlumeStoredParameter.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeTypeId.h>
#include <World/SceneComponent.h>

// 위치를 따라가는 효과 컴포넌트다(Docs/Design/Plume/12-GameplayIntegration.ko.md 12.1절,
// 08-Simulation/08.22-Pu5hWorldAndComponent.ko.md 8.22.5–8.22.7·8.22.12절 — UE UNiagaraComponent).
// 등록되면 system 자산을 ComponentAssetLoader로 요청하고, 준비되면 공유 실행 데이터로 World의
// PlumeWorldSubsystem 묶음에 인스턴스를 더해 돌린다. 시뮬레이션은 subsystem phase 항목이 돌리고,
// 컴포넌트는 수명(활성·비활성·완료)과 인스턴스 값을 맡는다.
//
// 사용 예:
//   auto component = world.AddComponent<EffectComponent>(actor);
//   world.With<EffectComponent>(component.Value(), [&](EffectComponent& effect) noexcept {
//       return effect.SetSystem(sparks);   // autoActivate면 준비 뒤 OnStart에서 활성한다
//   });
//
// 수명: 인스턴스는 컴포넌트 해제·SetSystem·ReinitializeSystem·자산 바뀜에서 지운다. 완료는
// 인스턴스를 지우지 않는다(다시 Activate하면 같은 인스턴스를 재설정한다). subsystem이 없는
// World(전용 서버 등)에서는 활성하지 않는다(autoDestroy면 파괴 요청).
//
// 스레드: World의 게임 스레드 전용이다.
namespace rocks {

// maxTimeBeforeForceUpdateTransform 기본값이다(초 — UE MaxTimeBeforeForceUpdateTransform 5).
inline constexpr float EffectDefaultMaxTimeBeforeForceUpdateTransform = 5.0f;

class PlumeSystemInstance;
class PlumeWorldSubsystem;
struct ComponentAssetReady;

ROCKS_CLASS(DisplayName = "Effect", Category = "Effects")
class ROCKS_ENGINEPLUME_API EffectComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectComponent(Allocator& allocator) noexcept;

    // 시작(OnStart)과 SetSystem·준비 통지에서 활성한다(UE bAutoActivate 기본 참). 편집 World도
    // SetSystem·준비 통지로는 활성하지만(UE SetAsset와 같다) 시뮬레이션은 subsystem phase 항목이
    // 돌 때만 진행한다.
    ROCKS_PROPERTY(Edit, Category = "Activation",
                   Help = "Activate the effect when the component starts.")
    bool autoActivate = true;
    // 실효 phase를 정하는 방식이다(8.22.6절 — 다시 계산은 PU5h3c).
    ROCKS_PROPERTY(Edit, Category = "Effect",
                   Help = "How the simulation phase of the effect is chosen.")
    EffectTickBehavior tickBehavior = EffectTickBehavior::UsePrerequisites;
    // 결정성 시드 offset이다(다음 재설정부터 — 8.22.2절).
    ROCKS_PROPERTY(Edit, Category = "Randomness",
                   Help = "Offset added to the deterministic random seed.")
    int32 randomSeedOffset = 0;
    // User 매개변수 override다(값 타입 — 활성 때 인스턴스에 넣는다, PU5h3b). 이름은 World 객체
    // registry의 name pool 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Parameters",
                   Help = "User parameter values used instead of the system defaults.")
    Array<PlumeStoredParameter> parameterOverrides;
    // 시스템 warmup 대신 쓸 값이다.
    ROCKS_PROPERTY(Edit, Category = "Warmup", Help = "Warmup used instead of the system warmup.")
    Optional<EffectWarmupOverride> warmupOverride;
    // 완료되면 컴포넌트를 파괴 요청한다(UE bAutoDestroy).
    ROCKS_PROPERTY(Edit, Category = "Activation",
                   Help = "Destroy the component when the effect completes.")
    bool autoDestroy = false;
    // 묶음 실행에서 빼고 따로 돌린다(UE bForceSolo — PU5h3c).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Effect",
                   Help = "Simulate the effect on its own instead of in a batch.")
    bool forceSolo = false;
    // 나이 갱신 값이다(UE AgeUpdateMode·DesiredAge·SeekDelta·MaxSimTime·
    // bLockDesiredAgeDeltaTimeToSeekDelta·bCanRenderWhileSeeking — 8.20.4절, 동작은 PU5h3c).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Time", Help = "How the effect age advances.")
    PlumeAgeUpdateMode ageUpdateMode = PlumeAgeUpdateMode::TickDeltaTime;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Time", Units = "Seconds",
                   Help = "Age the effect advances to.")
    float desiredAge = 0.0f;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Time", Units = "Seconds",
                   Help = "Step used while seeking to the desired age.")
    float seekDelta = PlumeDefaultSeekDelta;
    ROCKS_PROPERTY(
        Edit, Advanced, Category = "Time", Units = "Seconds",
        Help = "Most simulation time spent seeking in one frame. Zero or less seeks to the end.")
    float maxSimTime = PlumeDefaultMaxSimTime;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Time",
                   Help = "Always advance the desired age in seek delta steps.")
    bool lockDesiredAgeToSeekDelta = true;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Time", Help = "Draw the effect while it seeks.")
    bool canRenderWhileSeeking = true;
    // 시간 배율이다(UE CustomTimeDilation — 1이 아니면 solo, PU5h3c).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Time", Min = 0,
                   Help = "Scale applied to the time of the effect.")
    float customTimeDilation = 1.0f;
    // 시스템 경계를 덮는다(UE SystemFixedBounds — 활성 때 인스턴스에 넣는다).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Bounds",
                   Help = "Bounds used instead of the system bounds.")
    Optional<Box<double>> fixedBounds;

    // --- 뒤 단계 필드(PUD170 — 값만 저장, 기본과 다르면 활성 때 경고) ---
    // 그리기(PU6 렌더러 — UE bRenderingEnabled).
    ROCKS_PROPERTY(Edit, Category = "Rendering",
                   Help = "Draw the effect. Simulation runs either way.")
    bool renderingEnabled = true;
    // 오래 안 움직인 컴포넌트 변환 강제 갱신 간격(초 — PU6, UE MaxTimeBeforeForceUpdateTransform).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Rendering", Units = "Seconds",
                   Help = "Most time before the transform of a still component is refreshed.")
    float maxTimeBeforeForceUpdateTransform = EffectDefaultMaxTimeBeforeForceUpdateTransform;
    // 가림 질의 방식(PU6).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Rendering",
                   Help = "Occlusion query mode of the effect.")
    EffectOcclusionQueryMode occlusionQueryMode = EffectOcclusionQueryMode::Default;
    // 규모 조절 참여(PU12 — UE bAllowScalability).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Scalability",
                   Help = "Let effect scalability cull this effect.")
    bool allowScalability = true;
    // 로컬 플레이어 효과(PU12 — UE bForceLocalPlayerEffect).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Scalability",
                   Help = "Treat the effect as a local player effect.")
    bool forceLocalPlayerEffect = false;
#if ROCKS_WITH_EDITOR_DATA
    // 미리보기 LOD 거리(PU12 — UE PreviewLODDistance, 편집 전용).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Scalability", EditorOnly, Units = "Centimeters",
                   Help = "LOD distance used to preview the effect in the editor.")
    float previewLodDistance = 0.0f;
#endif

    // 효과가 완료됐다(UE OnSystemFinished — 8.22.7절). 인자는 완료한 컴포넌트(자기)다. 받는 함수
    // 안에서 Activate·ReinitializeSystem·Deactivate·파괴를 불러도 된다(PUD177). 돌 이미터 없는
    // 시스템에서 받는 함수가 다시 활성하면 활성 → 완료 → 받는 함수가 끝없이 되풀이되므로(UE와
    // 같다) 그런 받는 함수는 다시 활성할 조건을 따로 둔다.
    //
    // 사용 예:
    //   (void)effect.systemFinished.TryAddLambda(
    //       [](WeakObjectRef<EffectComponent> finished) noexcept { ... });
    ROCKS_PROPERTY(Category = "Effect", Params = "component")
    Event<WeakObjectRef<EffectComponent>> systemFinished;

    // 지금 시스템 참조다.
    const SoftObjectRef<PlumeSystem>& GetSystem() const noexcept {
        return system_;
    }

    // 시스템을 바꾼다(UE SetAsset — 8.22.5절). 같은 참조면 아무것도 하지 않는다. 아니면 인스턴스를
    // 지우고(완료 알림, 파괴 요청 없음 — PUD173) 옛 요청을 놓는다. 새 참조가 있으면
    // resetOverrides일 때 parameterOverrides를 비우고, 등록된 동안 새로 요청해 autoActivate이거나
    // 전에 활성이었으면 준비 뒤 활성한다. 빈 참조면 활성하지 않는다(PUD174). 오류: 할당 실패(참조는
    // 그대로).
    Result<void> SetSystem(const SoftObjectRef<PlumeSystem>& system,
                           bool resetOverrides = true) noexcept;

    // 준비된 공유 실행 데이터를 넣는다(준비 통지가 부르고 시험이 바로 부른다 — StaticMeshComponent
    // ApplyLoadedMeshInfo와 같다). 준비 대기 중이던 활성을 이어 한다.
    // 오류: requested가 null이거나 지금 system(경로 없는 대표 에셋)과 다름·data 없음
    // (InvalidArgument — 늦게 끝난 옛 요청).
    Result<void> ApplyLoadedSystem(AssetId requested,
                                   SharedPtr<const PlumeSystemRuntimeData> data) noexcept;

    // 공유 실행 데이터다(준비 전·실패면 빈 값).
    const SharedPtr<const PlumeSystemRuntimeData>& SystemData() const noexcept {
        return data_;
    }

    // 활성한다(UE Activate·ActivateInternal 단계 — 8.22.5절). reset이면 이미 돌고 있어도 처음부터
    // 다시 돈다. 준비 전이면 준비 뒤로 미룬다. 시스템 없음·로드 실패는 경고·무동작, subsystem
    // 없음은 무동작(autoDestroy면 파괴 요청), 인스턴스를 더하지 못하면 경고 뒤 완료 처리다.
    void Activate(bool reset = false) noexcept;
    // 새 입자를 멈추고 남은 입자가 끝나면 완료한다(UE Deactivate). 완료까지 활성으로 남는다.
    void Deactivate() noexcept;
    // 바로 끝낸다(UE DeactivateImmediate). 완료 처리를 그 안에서 한 번 한다.
    void DeactivateImmediate() noexcept;
    // Activate(true)다(UE ResetSystem).
    void ResetSystem() noexcept;
    // 인스턴스를 지우고 Activate(true)다(UE ReinitializeSystem — 매개변수 배치를 다시 만든다).
    void ReinitializeSystem() noexcept;
    // 인스턴스 일시정지다(UE SetPaused — 8.17절). 값은 컴포넌트에 남아 다음 활성이 푼다(UE와
    // 같다). 오류: 인스턴스 SetPaused의 오류.
    Result<void> SetPaused(bool paused) noexcept;
    bool IsPaused() const noexcept {
        return paused_;
    }

    // 컴포넌트 활성 플래그다(Deactivate 뒤에도 완료까지 참).
    bool IsActive() const noexcept {
        return active_;
    }

    // 인스턴스가 완료인가(인스턴스가 없으면 참 — UE IsComplete).
    bool IsComplete() const noexcept;

    // 인스턴스다(없거나 World 끝 뒤면 nullptr). 수명: 다음 컴포넌트·subsystem 호출까지.
    PlumeSystemInstance* Instance() const noexcept;

    PlumeEffectHandle Effect() const noexcept {
        return effect_;
    }

    // ---- User 매개변수(8.22.12절 PU5h3b1 — UE SetVariableFloat 등) ----
    // 이름의 `User.` 접두는 붙여도 빼도 되고 ASCII 대소문자를 무시한다. 인스턴스가 있으면 인스턴스
    // 값을 바꾸고, 어느 경우든 parameterOverrides에 남겨 다음 활성·재초기화에도 같은 값이 들어간다.
    // 준비 전(공유 값 없음)이면 검사 없이 남기고 활성 때 넣는다(넣지 못하면 그때 경고). 새
    // 인스턴스에는 첫 warmup 전에 들어간다(PUD153).
    //
    // 사용 예:
    //   (void)effect.SetFloat("SpawnRate", 30.0f);            // "User.SpawnRate"
    //   auto rate = effect.GetFloat("User.SpawnRate");        // Result<float>
    //
    // 오류: 시스템에 없는 이름 NotFound, 다른 타입 TypeMismatch(둘 다 경고 — 값·override 그대로),
    // World 밖 컴포넌트 WrongContext, 이름 intern·할당 실패는 그 오류. Get*는 인스턴스 값 →
    // override(선언과 타입이 같을 때) → 시스템 기본값 차례로 찾고 경고하지 않는다.
    //
    // 수명: name은 호출 동안만 쓰고 복사해 둔다(override 이름은 World 이름 풀에 intern). 값은
    // 컴포넌트 수명 동안 parameterOverrides에 남고, SetSystem(…, resetOverrides=true)가 지운다.
    Result<void> SetFloat(StringView name, float value) noexcept;
    Result<void> SetInt(StringView name, int32 value) noexcept;
    Result<void> SetBool(StringView name, bool value) noexcept;
    Result<void> SetVec2(StringView name, const Vec2& value) noexcept;
    Result<void> SetVec3(StringView name, const Vec3& value) noexcept;
    Result<void> SetVec4(StringView name, const Vec4& value) noexcept;
    Result<void> SetPosition(StringView name, const Vec3d& value) noexcept;
    Result<void> SetQuat(StringView name, const Quat& value) noexcept;
    Result<void> SetMatrix(StringView name, const Mat4& value) noexcept;
    Result<void> SetColor(StringView name, const LinearColor& value) noexcept;
    Result<float> GetFloat(StringView name) const noexcept;
    Result<int32> GetInt(StringView name) const noexcept;
    Result<bool> GetBool(StringView name) const noexcept;
    Result<Vec2> GetVec2(StringView name) const noexcept;
    Result<Vec3> GetVec3(StringView name) const noexcept;
    Result<Vec4> GetVec4(StringView name) const noexcept;
    Result<Vec3d> GetPosition(StringView name) const noexcept;
    Result<Quat> GetQuat(StringView name) const noexcept;
    Result<Mat4> GetMatrix(StringView name) const noexcept;
    Result<LinearColor> GetColor(StringView name) const noexcept;

    // 뒤 단계 setter다(PUD170 — PU6·PU12에서 동작). 지금은 Unsupported이고 필드를 바꾸지 않는다.
    Result<void> SetRenderingEnabled(bool enabled) noexcept;
    Result<void> SetAllowScalability(bool allow) noexcept;

    // 활성 때의 실효 phase다(8.22.6절 표 — 0 PrePhysics … 3 PreRender).
    uint32 CalculatePhase() const noexcept;

    bool IsReadyToStart() const noexcept override;
    void OnStart() noexcept override;
    void OnDisable() noexcept override;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;

private:
    PlumeWorldSubsystem* Subsystem() const noexcept;
    // 인스턴스 요청 상태가 Active이거나 준비 대기인가(UE SetAsset bWasActive).
    bool WasRequestedActive() const noexcept;
    // 시스템이 바뀐 뒤의 공통 차례다(SetSystem·RestartSystemLoad — PUD174).
    void ChangeSystem(bool wasActive, bool resetOverrides) noexcept;
    // subsystem 완료 알림을 받는다(PlumeEffectOwner — World::With로 컴포넌트를 찾는다).
    static void OnEffectComplete(World& world, ObjectHandle component, PlumeEffectHandle effect,
                                 uint64 activation) noexcept;
    // 준비 통지다(ComponentAssetLoader).
    static void OnSystemReady(const ComponentAssetReady& ready) noexcept;
    void HandleNotice(PlumeEffectHandle effect, uint64 activation) noexcept;
    // 완료 처리다(UE OnSystemComplete — 한 번만).
    void Complete() noexcept;
    // 인스턴스를 지운다(UE DestroyInstance).
    void DestroyInstance() noexcept;
    void RequestSystem() noexcept;
    void ReleaseSystem() noexcept;
    // system 필드 Apply다(옛 요청 놓기·인스턴스 지우기·새 요청 — 33.3절 1 ERD168).
    void RestartSystemLoad() noexcept;
    void ApplyInstanceValues(PlumeSystemInstance& instance, bool useWarmup) noexcept;
    // warmupOverride를 쓸 수 있는가(없으면 거짓, 쓸 수 없으면 경고 뒤 거짓 — 활성마다 한 번).
    bool UseWarmupOverride() noexcept;
    // 매개변수 공통 차례다(value는 저장 형식 byte — position은 Vec3d).
    Result<void> SetParameter(StringView name, PlumeTypeId type, Span<const uint8> value) noexcept;
    Result<void> GetParameter(StringView name, PlumeTypeId type, Span<uint8> out) const noexcept;
    // 공유 값의 User 선언이다(없으면 nullptr).
    const PlumeSimUserParameter* FindDeclared(StringView name) const noexcept;
    // parameterOverrides의 같은 이름 항목 index다(없으면 IndexNone).
    usize FindOverride(StringView name) const noexcept;
    Result<void> StoreOverride(StringView name, PlumeTypeId type, Span<const uint8> value) noexcept;
    // 지금 공유 값으로 도는 인스턴스다(바뀐 자산의 옛 인스턴스·준비 전이면 nullptr).
    PlumeSystemInstance* CurrentInstance() const noexcept;
    // override를 공유 값 선언에 맞춘다(이름은 선언 이름, 값은 override byte — 공유 값·override가
    // 바뀌기 전까지 유효). 맞지 않는 항목은 경고하고 뺀다.
    void ResolveOverrides(Array<PlumeSimUserParameter>& resolved) const noexcept;
    // 재설정 활성 때 override를 인스턴스에 넣는다(실패는 항목마다 경고).
    void ApplyOverrides(PlumeSystemInstance& instance) noexcept;
    // 활성 때 소유 Actor 속도다(못 읽으면 경고 뒤 0 — warmup 첫 tick용, PUD176).
    Vec3d ActivationOwnerVelocity() const noexcept;
    void WarnDeferredFields() noexcept;

    // 시스템 참조다. 리플렉션 쓰기는 setter를 지나고 undo는 Apply로 다시 요청한다(33.3절 1).
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartSystemLoad", Name = "system", Edit,
                   Category = "Effect", Help = "Plume system the component simulates.")
    SoftObjectRef<PlumeSystem> system_;
    ROCKS_SETTER(AssignSystem, system_)

    ROCKS_NATIVE() SharedPtr<const PlumeSystemRuntimeData> data_;
    ROCKS_NATIVE() PlumeEffectHandle effect_;
    // 지금 활성 번호다(subsystem 활성 번호 — 완료 알림 대조).
    ROCKS_NATIVE() uint64 activation_ = 0;
    ROCKS_NATIVE() bool active_ = false;
    ROCKS_NATIVE() bool paused_ = false;
    // 완료 처리를 마쳤다(UE bIsFullyComplete — 활성이 내리고 완료 처리가 올린다).
    ROCKS_NATIVE() bool fullyComplete_ = true;
    // 활성 호출(AddEffect·instance.Activate) 중이다(그 사이 알림은 무시 — PUD171).
    ROCKS_NATIVE() bool activating_ = false;
    // 준비 전 활성 요청(UE bAwaitingActivationDueToNotReady·bActivateShouldResetWhenReady).
    ROCKS_NATIVE() bool awaitingReady_ = false;
    ROCKS_NATIVE() bool awaitingReset_ = false;
    // 완료 처리가 파괴 요청을 하지 않는다(해제·인스턴스 지우기 중 — UE
    // DestroyInstanceNotComponent).
    ROCKS_NATIVE() bool suppressDestroy_ = false;
    // 로드 실패 통지를 받았다(PUD175 — 시스템이 바뀌면 지운다).
    ROCKS_NATIVE() bool loadFailed_ = false;
    // 인스턴스를 더할 때 쓴 공유 값이다(단계 4 — 자산이 바뀌었는지 대조).
    ROCKS_NATIVE() const PlumeSystemRuntimeData* effectData_ = nullptr;
    // 미룬 필드 경고를 낸 필드 bit다.
    ROCKS_NATIVE() uint32 deferredWarned_ = 0;
};

} // namespace rocks
