#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <EnginePlume/EffectEmitterBounds.h>
#include <EnginePlume/EffectObjectLoad.h>
#include <EnginePlume/EffectObjectSlot.h>
#include <EnginePlume/EffectWorldObject.h>
#include <EnginePlume/EffectOcclusionQueryMode.h>
#include <EnginePlume/EffectTickBehavior.h>
#include <EnginePlume/EffectWarmupOverride.h>
#include <EnginePlume/PlumeCollectionValues.h>
#include <EnginePlume/PlumeEffectHandle.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Meta/Annotations.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/Event.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeAgeDriver.h>
#include <Plume/PlumeAgeUpdateMode.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumeStoredParameter.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeUserPortChange.h>
#include <Plume/PlumeUserPortView.h>
#include <Plume/PlumeTypeId.h>
#include <World/Primitives/PrimitiveComponent.h>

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
// 렌더: PrimitiveComponent 파생이다(UE UFXSystemComponent : UPrimitiveComponent —
// Docs/Design/Plume/ 10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.4절, PUD421). 기본 충돌
// profile은 NoCollision, overlap 이벤트 끔, decal 받지 않음이다. World에 장면
// 표현(PlumeSceneBridge)이 있고 렌더 장면에 보일 때 Render 상태(장면 행 하나)를 가진다.
// 그림자·custom depth·투명 정렬·그리기 거리·선택은 메시와 같은 PrimitiveComponent 필드다.
//
// 수명: 인스턴스는 컴포넌트 해제·SetSystem·ReinitializeSystem·자산 바뀜에서 지운다. 완료는
// 인스턴스를 지우지 않는다(다시 Activate하면 같은 인스턴스를 재설정한다). subsystem이 없는
// World(전용 서버 등)에서는 활성하지 않는다(autoDestroy면 파괴 요청).
//
// 스레드: World의 게임 스레드 전용이다.
namespace rocks {

// maxTimeBeforeForceUpdateTransform 기본값이다(초 — UE MaxTimeBeforeForceUpdateTransform 5).
inline constexpr float EffectDefaultMaxTimeBeforeForceUpdateTransform = 5.0f;

// solo 보조 tick 함수 번호다(Component 보조 Tick 항목 0 — 08.23-Pu5h3cPhaseSoloTime.ko.md).
inline constexpr uint8 EffectSoloTickFunction = 0;

class MaterialBase;
class PlumeSceneBridge;
class PlumeSystemInstance;
class PlumeWorldSubsystem;
class StaticMesh;
struct ComponentAssetReady;

namespace detail {
struct EffectArrayPortAccess;
}

ROCKS_CLASS(DisplayName = "Effect", Category = "Effects")
class ROCKS_ENGINEPLUME_API EffectComponent final : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

    // 배열 포트 게임 API(EffectArrayPorts.h — Docs/Design/Plume/09-DataPorts/
    // 09.13-Pu8f2ArrayPorts.ko.md 9.13.6절)가 검사·읽기·설정 한 길을 부른다.
    friend struct detail::EffectArrayPortAccess;

public:
    explicit EffectComponent(Allocator& allocator) noexcept;

    // 시작(OnStart)과 SetSystem·준비 통지에서 활성한다(UE bAutoActivate 기본 참). 편집 World도
    // SetSystem·준비 통지로는 활성하지만(UE SetAsset와 같다) 시뮬레이션은 subsystem phase 항목이
    // 돌 때만 진행한다.
    ROCKS_PROPERTY(Edit, Category = "Activation",
                   Help = "Activate the effect when the component starts.")
    bool autoActivate = true;
    // 결정성 시드 offset이다(다음 재설정부터 — 8.22.2절).
    ROCKS_PROPERTY(Edit, Category = "Randomness",
                   Help = "Offset added to the deterministic random seed.")
    int32 randomSeedOffset = 0;

private:
    // User 매개변수 override다(값 타입 — 활성 때 인스턴스에 넣는다, PU5h3b). 이름은 World 객체
    // registry의 name pool 이름이다.
    // 객체 override(Object 타입 — PU7d3b)는 이름·타입만 남고(값 byte 없음) 참조는
    // parameterOverrideObjects의 같은 차례 원소다. 리플렉션 쓰기는 setter를 지나 Apply가 객체
    // slot을 다시 맞춘다(10.17.4절).
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartObjectLoads", Name = "parameterOverrides", Edit,
                   Category = "Parameters",
                   Help = "User parameter values used instead of the system defaults.")
    Array<PlumeStoredParameter> parameterOverrides_;
    // 객체 User 매개변수 override의 에셋 참조다(k번째 객체 override ↔ k번째 원소 — Docs/Design/
    // Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.4절). 등록된 동안 ComponentAssetLoader
    // slot ComponentPlumeUserObjectSlotFirst + k로 연다(32개까지).
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartObjectLoads", Name = "parameterOverrideObjects", Edit,
                   Category = "Parameters",
                   Help = "Assets of object user parameter overrides, in override order.")
    Array<SoftObjectRef<Object>> parameterOverrideObjects_;
    // User 포트 override다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.7절 개정
    // 150 — UE OverrideParameters의 DI 사본). k번째 이름(World name pool 이름, 대소문자 무시로
    // 유일) ↔ k번째 객체(이 컴포넌트의 하위 객체). 이름 표의 리플렉션 쓰기는 setter를 지나 Apply가
    // 실행 객체를 다시 만든다. 객체 표는 Registry 참조 필드라 setter·Apply를 둘 수 없어(RMC2903)
    // 리플렉션 쓰기가 다음 다시 맞추기(시스템 준비·등록 해제·RefreshUserPort)에 반영된다.
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartUserPorts", Name = "userPortOverrideNames", Edit,
                   Category = "Parameters",
                   Help = "Names of the data port user parameters this component overrides.")
    Array<Name> userPortOverrideNames_;
    ROCKS_PROPERTY(ReadOnly, Name = "userPortOverrideObjects", Edit, Category = "Parameters",
                   Help = "Data port objects used instead of the system defaults, in name order.")
    ObjectRefArray<PlumeDataPort> userPortOverrideObjects_;
    // 매개변수 컬렉션 override 값이다(Docs/Design/Plume/12-GameplayIntegration/
    // 12.12-Pu11a2CollectionRuntime.ko.md 12.12.5절 — UE OverrideParameterCollections의 transient
    // 목록). 컬렉션마다 하나이고 저장하지 않는다. 바꾸기는 SetCollectionOverride 무리로만 한다.
    ROCKS_PROPERTY(Transient, Name = "collectionOverrides")
    ObjectRefArray<PlumeCollectionValues> collectionOverrides_;

public:
    // --- 매개변수 컬렉션 override(12.12.5절, C++ — Sparks는 PU15) ---
    // 같은 컬렉션의 override를 values로 바꾸거나 더한다(같은 객체면 아무것도 하지 않는다). 효과가
    // 있으면 다시 묶는다(PlumeWorldSubsystem::RebindEffectCollections — 실패는 Error 로그와 효과
    // 완료). override는 solo를 요구하지 않는다(PUD539).
    //   auto wind = collections->CreateValues(windId);
    //   (void)effect.SetCollectionOverride(WeakObjectRef<PlumeCollectionValues>(wind.Value().Handle()));
    // 오류: 빈·지운 값이나 다른 World의 값 InvalidArgument, 할당 실패, 다시 묶기 오류.
    Result<void> SetCollectionOverride(WeakObjectRef<PlumeCollectionValues> values) noexcept;
    // values를 뺀 뒤 다시 묶는다. 없으면 NotFound(로그 없음 — UE도 조용하다).
    Result<void> RemoveCollectionOverride(WeakObjectRef<PlumeCollectionValues> values) noexcept;
    // 모든 override를 빼고 다시 묶는다.
    void ClearCollectionOverrides() noexcept;
    // collection의 override 값이다(없으면 빈 참조).
    WeakObjectRef<PlumeCollectionValues> CollectionOverride(AssetId collection) const noexcept;

    // 저장된 override 목록 전체를 바꾼다(Details·undo의 리플렉션 쓰기와 같은 길 — 같은 값이면
    // 아무것도 하지 않고, 바뀌면 객체 slot을 다시 맞춘다). 이름 하나씩은 Set*·SetObject를 쓴다.
    // 사용 예(모두 지우기 — SetSystem의 resetOverrides와 달리 시스템은 그대로):
    //   (void)effect.AssignParameterOverrides(Array<PlumeStoredParameter>(allocator));
    //   (void)effect.AssignParameterOverrideObjects(Array<SoftObjectRef<Object>>(allocator));
    // 오류: 할당 실패(필드는 그대로). 이름·타입 검사는 활성 때 항목마다 Warning이다.
    ROCKS_SETTER(AssignParameterOverrides, parameterOverrides_)
    ROCKS_GETTER(ParameterOverrides, parameterOverrides_)
    // 객체 override 참조 목록 전체를 바꾼다(위와 같다 — 차례는 객체 override 차례).
    ROCKS_SETTER(AssignParameterOverrideObjects, parameterOverrideObjects_)
    ROCKS_GETTER(ParameterOverrideObjects, parameterOverrideObjects_)
    // User 포트 override 이름 표 전체를 바꾼다(Details·undo의 리플렉션 쓰기와 같은 길 — 바뀌면 모든
    // override 실행 객체를 다시 만든다). 보통은 UserPortOverride·ClearUserPortOverride를 쓴다(객체
    // 표와 함께 바꾼다). 객체 표와 길이가 다르면 짧은 쪽까지만 쓰고 Warning 한 번이다.
    // 사용 예(이름만 비우기 — 객체 표가 남아 어긋난다):
    //   (void)effect.AssignUserPortOverrideNames(Array<Name>(allocator));
    // 오류: 할당 실패(필드는 그대로).
    ROCKS_SETTER(AssignUserPortOverrideNames, userPortOverrideNames_)
    // 시스템 warmup 대신 쓸 값이다.
    ROCKS_PROPERTY(Edit, Category = "Warmup", Help = "Warmup used instead of the system warmup.")
    Optional<EffectWarmupOverride> warmupOverride;
    // 완료되면 컴포넌트를 파괴 요청한다(UE bAutoDestroy).
    ROCKS_PROPERTY(Edit, Category = "Activation",
                   Help = "Destroy the component when the effect completes.")
    bool autoDestroy = false;
    // 나이 갱신 값이다(UE AgeUpdateMode·DesiredAge·SeekDelta·MaxSimTime·
    // bLockDesiredAgeDeltaTimeToSeekDelta·bCanRenderWhileSeeking — 8.20.4절). solo 보조 tick이
    // tick마다 나이 driver에 넣는다(8.23절). 값 검사는 setter가 한다(필드를 바로 쓰면 다음 tick이
    // 거절하고 경고한다).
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

    // 그리기(UE bRenderingEnabled). 꺼도 시뮬레이션은 돈다. 실효 그리기는 IsRenderingEffective다.
    ROCKS_PROPERTY(Edit, Category = "Rendering",
                   Help = "Draw the effect. Simulation runs either way.")
    bool renderingEnabled = true;
    // 렌더 경계를 새 시스템 경계로 바꾸는 최대 간격(초 — UE MaxTimeBeforeForceUpdateTransform,
    // 10.18.4절 경계 규칙). 경계가 커지면 간격과 상관없이 바로 바꾼다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Rendering", Units = "Seconds",
                   Help = "Most time before the render bounds follow the system bounds.")
    float maxTimeBeforeForceUpdateTransform = EffectDefaultMaxTimeBeforeForceUpdateTransform;

    // --- 뒤 단계 필드(PUD170 — 값만 저장, 기본과 다르면 활성 때 경고) ---
    // 가림 질의 방식(PU6e 전 Renderer 플래그 — PUR22·PUD427).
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

    // 인스턴스를 더할 때 쓴 공유 값이다(인스턴스가 없으면 null). SystemData와 다르면 인스턴스가 옛
    // 실행 설정으로 돈다(자산이 바뀐 뒤 다시 활성하기 전 — 장면 표현은 그동안 렌더러 값을 새로 읽지
    // 않는다. 인스턴스가 tick하면 읽은 값이 낡아 묶음을 내지 않고, 일시정지로 tick 표지가 그대로면
    // 앞서 읽은 값으로 낸다 — Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.5절
    // 건너뛰기 3·4).
    const PlumeSystemRuntimeData* InstanceSystemData() const noexcept {
        return effectData_;
    }

    // 활성한다(UE Activate·ActivateInternal 단계 — 8.22.5절). reset이면 이미 돌고 있어도 처음부터
    // 다시 돈다. 준비 전이면 준비 뒤로 미룬다. 로드 실패는 경고·무동작, subsystem 없음은
    // 무동작(둘 다 autoDestroy면 파괴 요청), 인스턴스를 더하지 못하면 경고 뒤 완료 처리다.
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

    // ---- 객체 User 매개변수(10.17.4절 PU7d3b — UE SetVariableObject·SetVariableStaticMesh·
    // SetVariableMaterial·GetVariableObject) ----
    // 이름 규칙은 위 Set*와 같다. 참조는 parameterOverrideObjects에 남기고 등록된 동안
    // ComponentAssetLoader로 연다. 준비되면 인스턴스 저장소에 넣고(그 전과 로드 실패면 시스템 기본
    // 객체), 빈 참조는 바로 객체 없음이다. 같은 이름을 다시 넣으면 그 자리 참조를 바꾸고 다시 연다.
    // 준비 전(공유 값 없음)이면 검사 없이 남기고 활성 때 맞춰 본다.
    //
    // 사용 예:
    //   SoftObjectRef<StaticMesh> rock(allocator);
    //   (void)rock.TryAssign(rockAsset, StringView());
    //   (void)effect.SetStaticMesh("RockMesh", rock);          // "User.RockMesh"
    //   auto handle = effect.GetObject("RockMesh");             // 에셋 Registry handle
    //
    // 오류(값·override 그대로, Warning): World 밖 WrongContext, 하위 객체 경로가 있는 참조
    // InvalidArgument, 시스템에 없는 이름 NotFound, 선언 등급이 Object가 아님(DataPort 선언도 —
    // User 포트는 UserPortOverride)·SetStaticMesh는 staticMesh·SetMaterial은 material 선언이
    // 아님·renderTarget 선언에 빈 참조가 아닌 값 TypeMismatch, 이름 intern·할당 실패는 그 오류.
    // 33번째 객체 override부터는 남기지만 열지 않는다(Warning). 로드 실패(기대 타입 어긋남 포함)는
    // 준비 통지 때 Warning이다.
    //
    // 수명: 등록 전 Set은 참조만 남기고 등록 때 연다. 연 에셋은 컴포넌트가 쥔 lease가 붙잡는다.
    // SetSystem(…, resetOverrides=true)·등록 해제·바뀐 자리 다시 열기가 놓고, 놓기 전에 인스턴스
    // 저장소를 기본 객체로 되돌린다. 같은 참조를 다시 넣으면 다시 열지 않는다.
    Result<void> SetObject(StringView name, const SoftObjectRef<Object>& value) noexcept;
    Result<void> SetStaticMesh(StringView name, const SoftObjectRef<StaticMesh>& mesh) noexcept;
    Result<void> SetMaterial(StringView name, const SoftObjectRef<MaterialBase>& material) noexcept;
    // 인스턴스 저장소 값 → 준비된 override → 시스템 기본 객체 차례다(경고 없음). 에셋 Registry
    // handle이다(빈 handle은 객체 없음). World 값(SetWorldObject)은 돌려주지 않는다 — 그 이름은
    // 가려진 에셋 override·기본 객체다. 오류: 시스템에 없는 이름·준비 전 모르는 이름 NotFound,
    // 선언 등급이 Object가 아님 TypeMismatch(DataPort 매개변수도 — 포트 값은 객체가 아니라 실행
    // 객체 테이블이다, UserPorts).
    Result<ObjectHandle> GetObject(StringView name) const noexcept;
    // ---- World 객체 User 매개변수(EffectComponentWorldObjects.cpp — Docs/Design/Plume/
    // 09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.4절 개정 166, UE SetVariableObject의 살아 있는
    // 객체 판) ----
    // name(위 Set*와 같은 이름 규칙)의 object 타입 User 매개변수에 이 컴포넌트 World의 객체(Actor·
    // 컴포넌트·Sparks 객체)를 넣는다. 주된 쓰임은 Export 포트의 callback handler다. 에셋 override·
    // 기본 객체를 지우지 않고 가린다(ClearWorldObject가 가림을 풀어 다시 보인다). 빈 handle은
    // "객체 없음" World 값이다(UE SetVariableObject(nullptr) — 가림은 그대로). 같은 이름의
    // SetObject는 World 값을 지운다(마지막 호출이 이긴다). 돌고 있는 인스턴스에는 바로 넣고(다음
    // tick부터), 활성·다시 활성·객체 로드 완료 때도 에셋 값보다 뒤에 넣는다(warmup 앞 — World 값이
    // 이긴다). 준비 전(공유 값 없음)이면 이름·타입 검사 없이 남기고 활성 때 맞춰 본다(어긋나면
    // Warning).
    //
    // 사용 예:
    //   // handler Actor가 IPlumeParticleCallbackHandler를 구현한다.
    //   if (auto set = effect.SetWorldObject("Handler", handler.Handle()); !set) { ... }
    //   (void)effect.ClearWorldObject("Handler");                // 에셋 override·기본 객체로
    //
    // 오류(값 그대로, Warning): World 밖 WrongContext, 빈 handle이 아닌데 이 World Registry
    // handle이 아님(에셋 Registry handle — GetObject가 돌려주는 것 — 이나 다른 World의 handle)
    // InvalidArgument, 살아 있지 않음 StaleHandle(출처·생존은 준비 전에도 본다), 시스템에 없는 이름
    // NotFound, 선언 타입이 object가 아님 TypeMismatch(staticMesh·material 등과 DataPort — 렌더러가
    // 읽는 타입에는 World 값을 넣지 않는다), 이름 intern·할당 실패는 그 오류.
    //
    // 수명: 실행 전용이다(저장·리플렉션 칸이 아니다 — 리플렉션 쓰기·undo는 건드리지 않는다). 객체
    // 수명은 늘리지 않는다(약한 handle) — 호출자가 객체를 다른 소유자(Actor·Outer)로 살려야 한다.
    // 지워진 객체는 읽는 쪽이 건너뛴다(Export 전달은 handler마다 Warning 한 번).
    // SetSystem(…, resetOverrides=true)와 등록 해제가 비운다.
    Result<void> SetWorldObject(StringView name, ObjectHandle object) noexcept;
    // name의 World 값을 지워 에셋 override·기본 객체로 되돌린다(없으면 아무것도 하지 않고 성공).
    // 오류: World 밖 WrongContext.
    Result<void> ClearWorldObject(StringView name) noexcept;
    // name의 World 값이다(없으면 빈 handle — 빈 World 값과 구별하지 않는다, 경고 없음). 오류 규칙은
    // GetObject와 같다.
    Result<ObjectHandle> GetWorldObject(StringView name) const noexcept;
    // index번째 객체 override의 준비 통지를 넣는다(로더 통지가 부르고 시험이 바로 부른다 —
    // ApplyLoadedSystem과 같다). error가 None이 아니면 Warning 뒤 기본 객체를 쓴다.
    // 오류: 그 자리가 대기 중이 아니거나 참조가 requested와 다름 InvalidArgument(늦은 통지).
    // refreshed는 이미 끝난 자리에 온 새 판이다(에디터에서 저장한 에셋 —
    // ComponentAssetReady::refreshed).
    Result<void> ApplyLoadedObject(uint32 index, AssetId requested, ObjectHandle object,
                                   ErrorCode error, bool refreshed = false) noexcept;
    // index번째 객체 override의 로드 상태다(범위 밖이면 Idle — 시험·진단).
    EffectObjectLoad ObjectLoadState(uint32 index) const noexcept;
    // ---- User 포트 override(EffectComponentUserPorts.cpp — Docs/Design/Plume/09-DataPorts/
    // 09.10-Pu8dPortRuntime.ko.md 9.10.7절 개정 150, UE GetDataInterface) ----
    // name(User. 앞부분은 있어도 없어도 된다, 대소문자 무시)의 DataPort User 매개변수 override
    // 객체다. 없으면 시스템 기본 User 포트 객체를 이 컴포넌트 아래 같은 class 새
    // 객체(UserPort_<번호>)로 복사해 더하고, 그 객체로 만든 실행 객체를 User 포트 테이블에
    // 넣는다(도는 인스턴스는 SetUserPorts로 바꾼다). 값을 바꾼 뒤에는 RefreshUserPort를 부른다(실행
    // 객체는 객체 값의 사본이다). override는 userPortOverrideNames·userPortOverrideObjects로 레벨에
    // 남는다.
    //
    // 사용 예:
    //   auto port = effect.UserPortOverride("Px");
    //   if (!port) { return Result<void>::Failure(port.Error()); }
    //   auto curve = world.Objects().ResolveForWrite<CurvePort>(world.Access(), port.Value());
    //   // curve로 커브를 바꾼다
    //   (void)effect.RefreshUserPort("Px");
    //
    // 오류(표·테이블 그대로, Warning "Effect user port {Name} could not be overridden ({Error})"):
    // World 밖 WrongContext, 시스템이 준비 전(실행 설정·시스템 lease 없음) InvalidArgument,
    // 시스템에 없는 이름·스크립트가 쓰지 않는 DataPort 매개변수 NotFound, DataPort 선언이 아님·있는
    // 사본의 class가 지금 선언의 포트 class와 다름(시스템이 바뀜 — ClearUserPortOverride 뒤 다시)
    // TypeMismatch, 기본 User 포트 객체가 없음·이름 표와 객체 표의 길이가 다름 CorruptData, 이름
    // intern·만들기· 복사·실행 객체 만들기 오류는 그 오류(만든 객체는 Discard). 수명: 돌려준
    // handle은 World Registry의 이 컴포넌트 하위 객체이고 ClearUserPortOverride·
    // SetSystem(resetOverrides=true)까지 산다.
    Result<ObjectHandle> UserPortOverride(StringView name) noexcept;
    // name override 객체로 실행 객체를 다시 만들어 User 포트 테이블을 바꾼다(옛 실행 객체는 도는
    // 인스턴스가 새 테이블로 바꾼 뒤 놓는다). 오류(경고 없음): World 밖 WrongContext, 실행 설정
    // 없음(준비 전·다시 로드 대기) InvalidArgument, override 없음 NotFound. 실행 객체 만들기 오류는
    // 그 오류(옛 실행 객체 그대로, Warning "Effect user port {Name} could not be
    // refreshed ({Error})").
    Result<void> RefreshUserPort(StringView name) noexcept;
    // name override를 지운다(객체 Discard — 기본 User 포트로 돌아간다). 오류: override 없음
    // NotFound, World 밖 WrongContext, 참조 지우기 오류는 그 오류(표 그대로).
    Result<void> ClearUserPortOverride(StringView name) noexcept;
    // 인스턴스에 준(다음 활성이 줄) User 포트 테이블이다(User 근원 차례 — Docs/Design/Plume/
    // 09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.7절, 시험·진단). 활성하기 전이면 비어 있다.
    // 수명: 다음 override 변경·해제까지 유효하다.
    Span<const PlumePortRuntime* const> UserPorts() const noexcept;
    // ---- StaticMesh User 포트(EffectComponentStaticMeshPorts.cpp —
    // Docs/Design/Plume/09-DataPorts/ 09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.11절, UE Set
    // Niagara Static Mesh Component· Set Niagara Static Mesh
    // Directly·SetNiagaraStaticMeshDIInstanceIndex) ---- 셋 모두 name(User. 앞부분은 있어도 없어도
    // 된다)의 StaticMeshPort override 사본(UserPortOverride)을 고친 뒤 RefreshUserPort를 부른다.
    // 실행 객체가 다시 만들어지므로 도는 인스턴스는 메시를 다시 찾는다.
    //
    // 사용 예(효과가 바위 컴포넌트 표면에서 입자를 낸다):
    //   (void)effect.SetStaticMeshPortComponent("SurfaceMesh", rockComponent);
    //   (void)effect.SetStaticMeshPortInstanceIndex("SurfaceMesh", 3);    // ISM이면 4번째 인스턴스
    //
    // 오류: 인자 검사 InvalidArgument(Warning), 그 밖은 UserPortOverride 오류 그대로(Warning은
    // UserPortOverride가 남김), 선언이 StaticMeshPort가 아님 TypeMismatch, RefreshUserPort 오류.
    // 실패하면 사본 칸은 그대로다(UserPortOverride가 처음 만든 사본은 남는다 — 기본과 같은 값).
    //
    // component(World의 StaticMeshComponent — 파생 포함)에서 메시를 읽게 한다. 원천 Actor는 비운다
    // (PUD345). 빈 handle이나 StaticMeshComponent가 아닌 객체는 InvalidArgument다. component는
    // 저장되지 않고(실행 중 원천) 지워지면 다음 찾기 차례로 넘어간다.
    Result<void> SetStaticMeshPortComponent(StringView name, ObjectHandle component) noexcept;
    // 기본 메시를 mesh로 바꾸고 원천 컴포넌트·원천 Actor를 비운다. 빈 참조는 InvalidArgument다.
    Result<void> SetStaticMeshPortMesh(StringView name,
                                       const SoftObjectRef<StaticMesh>& mesh) noexcept;
    // ISM에서 읽을 인스턴스 번호다(−1은 컴포넌트 자체 변환). 사본 값과 같으면 실행 객체를 다시
    // 만들지 않는다(UE ChangeId를 올리지 않음).
    Result<void> SetStaticMeshPortInstanceIndex(StringView name, int32 index) noexcept;
    // ---- SkeletalMesh User 포트(EffectComponentSkeletalMeshPorts.cpp — Docs/Design/Plume/
    // 09-DataPorts/09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.10절, UE Set Niagara Skeletal Mesh
    // Component·SetSkeletalMeshDataInterfaceSamplingRegions·…FilteredBones·…FilteredSockets) ----
    // 넷 모두 name(User. 앞부분은 있어도 없어도 된다)의 SkeletalMeshPort override 사본을 고친 뒤
    // RefreshUserPort를 부른다(도는 인스턴스는 메시를 다시 찾는다).
    //
    // 사용 예(캐릭터 손 뼈에서 불꽃을 낸다):
    //   (void)effect.SetSkeletalMeshPortComponent("Body", characterMesh);
    //   const Name hands[] = {leftHand, rightHand};
    //   (void)effect.SetSkeletalMeshPortFilteredBones("Body", hands);
    //
    // 오류: World 밖 WrongContext, 인자 검사(아래 — Warning), 그 밖은 UserPortOverride 오류 그대로,
    // 선언이 SkeletalMeshPort가 아님 TypeMismatch, 할당 실패, RefreshUserPort 오류. 실패하면 사본
    // 칸은 그대로다.
    //
    // component(World의 SkinnedMeshComponent — 파생 포함)의 pose와 메시를 읽게 한다. 원천 Actor는
    // 비운다(PUD345). 빈 handle은 InvalidArgument, SkinnedMeshComponent가 아닌(또는 없는) 객체는
    // TypeMismatch다. component는 저장되지 않는다(실행 중 원천).
    Result<void> SetSkeletalMeshPortComponent(StringView name, ObjectHandle component) noexcept;
    // 표본 영역·필터 뼈·필터 소켓 이름 목록을 바꾼다(빈 목록은 비우기). 값이 같으면 다시 만들지
    // 않는다.
    Result<void> SetSkeletalMeshPortSamplingRegions(StringView name,
                                                    Span<const Name> regions) noexcept;
    Result<void> SetSkeletalMeshPortFilteredBones(StringView name, Span<const Name> bones) noexcept;
    Result<void> SetSkeletalMeshPortFilteredSockets(StringView name,
                                                    Span<const Name> sockets) noexcept;

    // 그리기를 켜고 끈다(UE SetRenderingEnabled — 시뮬레이션은 그대로 돈다). 늘 성공한다.
    Result<void> SetRenderingEnabled(bool enabled) noexcept;
    // 실효 그리기다: renderingEnabled이고 seek 중이 아니거나 canRenderWhileSeeking이다(UE
    // SetRenderingEnabled_GT, NC:1062–1067). 장면 표현이 묶음을 낼지 정할 때 읽는다.
    bool IsRenderingEffective() const noexcept;
    // 뒤 단계 setter다(PUD170 — PU12에서 동작). 지금은 Unsupported이고 필드를 바꾸지 않는다.
    Result<void> SetAllowScalability(bool allow) noexcept;

    // ---- 렌더 경계(EffectComponentRender.cpp — 10.18.4절 경계 규칙, PUD424) ----
    // tick한 뒤 장면 표현이 부른다(UE PostSystemTick_GameThread의 경계 갱신). frameIndex의 World
    // 프레임에 처음이면 worldDeltaSeconds를 강제 갱신 시간에 더한다(한 프레임 여러 tick에 한 번).
    // 새 시스템 경계(PlumeSystemInstance::LocalBounds)가 지금 경계 밖이거나 지금 경계가 없거나 강제
    // 갱신 시간이 maxTimeBeforeForceUpdateTransform을 넘으면 지금 경계를 바꾸고 참이다(그때
    // SceneBounds를 행에 보낸다). 인스턴스가 없으면 거짓이다.
    bool UpdateSceneBounds(double worldDeltaSeconds, uint64 frameIndex) noexcept;
    // 렌더 행에 보내는 local 경계다(UE CalcBounds, NC:2453–2476): 지금 경계가 있으면 boundsScale로
    // 키운 것, 없으면 컴포넌트 고정 경계, 없으면 자산 고정 경계, 없으면 원점 중심 반너비 1 cm
    // 상자(반지름 1). 컴포넌트 경계(TryLocalBounds)와 같은 값이다.
    ComponentBounds SceneBounds() const noexcept;
    // 지금 경계다(없으면 무효 — reset 활성이 지운다).
    const PlumeBounds& CurrentSceneBounds() const noexcept {
        return sceneBounds_;
    }

    // 클래스 기본 충돌 profile이다(UE UNiagaraComponent 생성자 NoCollision).
    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(EffectCollisionProfileName);
    }

    // 렌더 행 wireframe 색이다(UE 프록시 선형 (3, 0, 0)을 sRGB 8 bit로 자른 값 — NC:281).
    Color WireframeColorForSceneProxy() const noexcept override {
        return Color(255, 0, 0, 255);
    }

    // 컴포넌트 경계다(SceneBounds — Actor 경계·편집기 초점이 점이 아니게).
    bool TryLocalBounds(ComponentBounds& out) const noexcept override;

    // 효과 컴포넌트의 충돌 profile 이름이다.
    static constexpr const char* EffectCollisionProfileName = "NoCollision";

    // 실효 phase다(8.22.6절 표 — 0 PrePhysics … 3 PreRender). 부착 부모 tick 설정을 못 읽으면
    // 경고하고 PrePhysics다(활성·SetTickBehavior·부착이 부른다 — 프레임마다 다시 보는 계산은
    // 경고하지 않는다, 8.23절). UsePrerequisites면 현재 인스턴스 포트의 tick 그룹 요구가 phase를
    // 올리고, 요구가 서로 어긋나면 경고한다(9.10.8절).
    uint32 CalculatePhase() const noexcept;

    // ---- 실효 phase·solo·시간·경계(08.23-Pu5h3cPhaseSoloTime.ko.md — UE 같은 이름) ----
    // 실효 phase를 정하는 방식이다. 바꾸면 도는 효과의 phase를 다시 계산한다(늦어지면 바로,
    // 빨라지면 다음 경계 — PUD168. solo 효과는 보조 tick이 다음 tick에 본다). 리플렉션
    // 쓰기(Details·undo)도 같다(PUD190).
    //   (void)effect.SetTickBehavior(EffectTickBehavior::ForceLast);
    // 오류: 값 쓰기 오류(생기지 않는다 — Result는 리플렉션 setter 계약).
    Result<void> SetTickBehavior(EffectTickBehavior behavior) noexcept;
    EffectTickBehavior GetTickBehavior() const noexcept {
        return tickBehavior_;
    }

    // 묶음 실행에서 빼고 따로 돌린다(UE SetForceSolo). 값이 바뀌면 solo 모드를 다시 정한다
    // (UpdateSoloMode — 활성 중이면 보조 tick이 돌린다). 리플렉션 쓰기도 같다(PUD190).
    Result<void> SetForceSolo(bool solo) noexcept;
    bool GetForceSolo() const noexcept {
        return forceSolo_;
    }

    // 시간 배율이다(UE SetCustomTimeDilation — 1과 거의 같지 않으면 solo, TickDeltaTime 방식의 dt에
    // 곱한다). 지금 값과 거의 같으면(SmallNumber) 아무것도 하지 않는다.
    //   (void)effect.SetCustomTimeDilation(0.5f);
    // 오류: 유한하지 않거나 음수 InvalidArgument(값 그대로).
    Result<void> SetCustomTimeDilation(float dilation) noexcept;
    float GetCustomTimeDilation() const noexcept {
        return customTimeDilation_;
    }

    // solo 조건이다(UE RequiresSoloMode): forceSolo, 시간 배율이 1과 거의 같지 않음, 시스템 고정
    // 틱(fixedTick > 0). 나이 갱신 방식은 조건이 아니다.
    bool RequiresSolo() const noexcept;

    // 효과를 dt로 ticks번 전진한다(UE AdvanceSimulation). 인스턴스가 없거나 dt ≤ 1e-8이면 성공이고
    // 아무것도 하지 않는다(PUD186).
    //   (void)effect.AdvanceSimulation(30, 1.0f / 30.0f);   // 1초 앞으로
    // 오류: dt가 유한하지 않으면 InvalidArgument(인스턴스 유무와 관계없이), 전진 오류
    // (PlumeWorldSubsystem::AdvanceEffect — 무리 tick·호스트 알림 안 WrongContext 등).
    Result<void> AdvanceSimulation(int32 ticks, float deltaTime) noexcept;
    // FloorToInt(seconds / dt)번 전진한다(UE AdvanceSimulationByTime — 조건은 위와 같다).
    // 오류: seconds·dt가 유한하지 않으면 InvalidArgument, 전진 오류.
    Result<void> AdvanceSimulationByTime(float seconds, float deltaTime) noexcept;

    // 나이 갱신(UE 같은 이름 — 8.20.4절). solo 효과에서 동작한다(나이 갱신 방식만으로는 solo가
    // 되지 않는다 — UE와 같다).
    //   effect.SetAgeUpdateMode(PlumeAgeUpdateMode::DesiredAge);
    //   (void)effect.SeekToDesiredAge(2.0f);
    // 오류: SetDesiredAge·SeekToDesiredAge·SetMaxSimTime은 유한하지 않으면, SetSeekDelta는 유한하지
    // 않거나 0 이하면 InvalidArgument(필드 그대로).
    void SetAgeUpdateMode(PlumeAgeUpdateMode mode) noexcept;
    // 원하는 나이를 둔다(seek 중 아님).
    Result<void> SetDesiredAge(float age) noexcept;
    // 원하는 나이로 seek한다(seek 중 — 끝나면 IsSeeking이 거짓).
    Result<void> SeekToDesiredAge(float age) noexcept;
    Result<void> SetSeekDelta(float delta) noexcept;
    // 한 번에 seek할 최대 시간이다(0 이하면 끝까지).
    Result<void> SetMaxSimTime(float time) noexcept;
    void SetLockDesiredAgeToSeekDelta(bool lock) noexcept;
    void SetCanRenderWhileSeeking(bool can) noexcept;
    // seek가 아직 끝나지 않았는가(UE bIsSeeking).
    bool IsSeeking() const noexcept;

    // 시스템 고정 경계다(UE SetSystemFixedBounds·ClearSystemFixedBounds). 필드와 도는 인스턴스에
    // 넣는다(경계는 다음 인스턴스 tick부터 — LocalBounds).
    //   const Vec3d extent(50.0, 50.0, 50.0);
    //   (void)effect.SetSystemFixedBounds(Box<double>{-extent, extent});
    // 오류: 유한하지 않거나 min > max InvalidArgument(필드·인스턴스 그대로).
    Result<void> SetSystemFixedBounds(const Box<double>& bounds) noexcept;
    void ClearSystemFixedBounds() noexcept;
    const Optional<Box<double>>& GetSystemFixedBounds() const noexcept {
        return fixedBounds_;
    }

    // 이미터 고정 경계다(UE SetEmitterFixedBounds 등 — PUD187). 이름은 ASCII 대소문자를 무시하고
    // 같은 이름의 compiled 이미터 모두에 넣는다. 표에 남아 새 인스턴스에도 들어간다(재설정은
    // 인스턴스 값을 그대로 쓴다). 준비 전(공유 값 없음)이면 이름을 검사하지 않고 남기며 새
    // 인스턴스를 만들 때 없는 이름을 항목마다 경고한다. Clear는 없는 이름이면 아무것도 하지
    // 않는다. Get은 표에 없으면 빈 값이다.
    //   (void)effect.SetEmitterFixedBounds("Sparks", Box<double>{-extent, extent});
    // 오류: 경계가 유한하지 않거나 min > max InvalidArgument, 공유 값에 없는 이름 NotFound, 할당
    // 실패(모두 표 그대로).
    // 수명: emitter는 호출 동안만 쓰고 복사해 둔다.
    Result<void> SetEmitterFixedBounds(StringView emitter, const Box<double>& bounds) noexcept;
    void ClearEmitterFixedBounds(StringView emitter) noexcept;
    Optional<Box<double>> GetEmitterFixedBounds(StringView emitter) const noexcept;

    // 시드 offset을 바꾼다(UE SetRandomSeedOffset — 필드와 도는 인스턴스, 다음 재설정부터 이미터
    // 시드 — 8.22.2절).
    void SetRandomSeedOffset(int32 offset) noexcept;

    // 프레임 처음 phase 다시 계산 함수다(PlumeEffectOwner::phaseOf — 컴포넌트가 없으면
    // PlumePhaseCount).
    static uint32 PhaseOfEffect(World& world, ObjectHandle component) noexcept;
    // 컬렉션 override 목록 함수다(PlumeEffectOwner::collectionsOf — 지운 값은 건너뛴다).
    static Result<void> CollectionsOfEffect(World& world, ObjectHandle component,
                                            Array<ObjectHandle>& out) noexcept;
    // 효과가 있으면 컬렉션을 다시 묶는다(실패는 subsystem이 Error 로그와 완료를 한다).
    Result<void> RebindEffectCollections() noexcept;

    bool IsReadyToStart() const noexcept override;
    void OnStart() noexcept override;
    // solo면 바로 끝내고(PUD189 — 꺼진 컴포넌트는 보조 tick이 돌지 않는다) 아니면 Deactivate다.
    void OnDisable() noexcept override;
    // solo 보조 tick이다(함수 0 — 8.23절 본체 1–5).
    void OnTickFunction(uint8 function, const TickContext& context) noexcept override;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    // Render 상태(10.18.4절): 장면 표현(PlumeSceneBridge)이 있으면 늘 원한다(메시와 같다 — 숨김·
    // 그림자 설정·렌더 연결이 바뀌면 장면이 Render 상태를 다시 만들어 행 여부를 다시 정한다). 행을
    // 둘지는 장면 표현이 WantsRenderScenePrimitive로 정한다(bridge AddEffect·RemoveEffect). 다른
    // 종류는 PrimitiveComponent 동작이다.
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    // PrimitiveComponent 동작 뒤 Render 상태가 있으면 장면 표현에 변환 변경을 알린다.
    void OnTransformUpdated() noexcept override;
    // Render 상태가 있으면 장면 표현이 값만 다시 보내게 한다.
    void OnCustomPrimitiveDataChanged() noexcept override;
    // 시작 전에 활성한 solo 효과의 보조 tick을 건다.
    void OnRegisterTickFunctions() noexcept override;
    // 부착 뒤 phase를 다시 계산한다(떼기는 다음 프레임 처음 — PUD185).
    void OnAttachedToParent(const AttachmentRules& rules) noexcept override;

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
    // 이 컴포넌트만 파괴될 때 이 컴포넌트를 root로 둔 효과 Actor(EffectActor — SpawnEffectAt)도
    // 파괴를 요청한다(PUD192 — 해제가 부른다).
    void DestroyEffectActor() noexcept;
    // 켜지 못하는 컴포넌트가 autoDestroy면 파괴를 요청한다. 완료가 오지 않아 스스로 사라지지
    // 못한다.
    void DestroyIfUnplayable() noexcept;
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
    // ---- World 객체(EffectComponentWorldObjects.cpp — 9.15.4절 개정 166) ----
    // worldObjects_의 같은 이름 항목 index다(없으면 IndexNone — EffectComponent.cpp, 이름 비교
    // 공유).
    usize FindWorldObject(StringView name) const noexcept;
    // name에 적용되는 World 값이 있는가다(항목이 있고 지금 선언이 object 타입 — 객체 slot 맞추기가
    // 덮지 않는다). 거절되는 항목은 세지 않아 같은 이름의 에셋 override가 들어간다.
    bool HasWorldObject(StringView name) const noexcept;
    // World 항목을 선언에 맞춰 resolved 끝에 붙인다(공간 World — 맞지 않는 항목은 경고하고 뺀다).
    void ResolveWorldObjects(Array<PlumeSimUserParameter>& resolved) const noexcept;
    // declared의 지금 에셋 공간 값이다(준비된 override handle, 아니면 기본 객체).
    ObjectHandle AssetObjectValue(const PlumeSimUserParameter& declared) const noexcept;
    // 도는 인스턴스의 declared 값을 지금 에셋 공간 값으로 되돌린다(World 값을 지운 뒤).
    void PushAssetObject(const PlumeSimUserParameter& declared) noexcept;
    // name의 World 항목을 지우고 도는 인스턴스를 에셋 값으로 되돌린다(SetObject·ClearWorldObject).
    void DropWorldObject(StringView name) noexcept;
    // ---- 객체 override(EffectComponentObjects.cpp — 10.17.4절 PU7d3b) ----
    // 객체 Set 공통 차례다(type은 object·staticMesh·material — object는 Object 등급 아무 타입).
    Result<void> SetObjectParameter(StringView name, AssetId asset, StringView objectPath,
                                    PlumeTypeId type) noexcept;
    // override 항목이 객체 override인가(타입 이름이 Object 등급).
    bool IsObjectOverride(const PlumeStoredParameter& stored) const noexcept;
    // overrideIndex 항목의 객체 차례 k다(앞 객체 항목 수).
    usize ObjectOrderOf(usize overrideIndex) const noexcept;
    // k번째 객체 override 항목 index다(없으면 IndexNone).
    usize OverrideOfObject(usize order) const noexcept;
    // k번째 객체 override 이름의 lease다(로그용 — lease를 쥔 동안 View가 유효하다).
    Result<NameLease> ObjectOverrideName(usize order) const noexcept;
    // k번째 객체 override의 공유 값 선언이다(없거나 준비 전이면 nullptr).
    const PlumeSimUserParameter* ObjectOverrideDeclared(usize order) const noexcept;
    // 객체 override가 선언과 맞는가(활성 때 — 10.17.4절 구현 세부).
    static bool ObjectOverrideFits(PlumeTypeId stored, const PlumeSimUserParameter& declared,
                                   bool hasAsset) noexcept;
    // 객체 Set의 저장 차례다(같은 자리 바꾸기·덧붙이기·값 ↔ 객체 바꾸기 뒤 slot 맞추기).
    Result<void> StoreObjectOverride(StringView name, PlumeTypeId type, AssetId asset) noexcept;
    // parameterOverrideObjects를 count개까지 빈 참조로 채운다(리플렉션으로 모자란 상태).
    Result<void> PadObjectReferences(usize count) noexcept;
    // 값 override가 객체 override 자리를 바꿨다(그 참조를 지우고 slot 맞추기).
    void DropObjectOverride(usize order) noexcept;
    // 모든 객체 slot을 놓고 기록을 비운다(놓기 전 인스턴스 저장소를 기본 객체로).
    void ReleaseObjectLoads() noexcept;
    // 바라는 자리와 지금 자리를 맞춘다(같은 자리는 그대로, 바뀐 자리만 놓고 다시 요청). live면
    // 참조를 연다(등록 중·등록된 동안), 아니면 대기 없이 Idle로 둔다.
    void SyncObjectLoads(bool live) noexcept;
    // overrideIndex 항목(객체 차례 order)의 바라는 자리다.
    EffectObjectSlot DesiredObjectSlot(usize overrideIndex, usize order) const noexcept;
    // 바뀐 k번째 자리를 연다(objectSlots_[k]에 바라는 자리가 들어 있다).
    void RequestObjectLoad(usize order, bool live) noexcept;
    // 리플렉션 쓰기 Apply다(slot 맞추기).
    void RestartObjectLoads() noexcept;
    // 도는 인스턴스 저장소의 모든 Object 등급 선언을 기본 객체로 되돌린다.
    void ResetObjectUsers() noexcept;
    // k번째 객체 override의 지금 값(준비면 handle, 아니면 기본 객체)을 도는 인스턴스에 넣는다.
    void PushObjectOverride(usize order) noexcept;
    // User 포트(9.10.7절): 이름(대소문자 무시)의 User 근원 차례다(스크립트가 쓰지 않으면
    // IndexNone).
    usize UserPortIndex(StringView name) const noexcept;
    // ---- User 포트 override(EffectComponentUserPorts.cpp — 9.10.7절) ----
    // name(대소문자 무시, User. 앞부분 무시)의 override 차례다(없으면 IndexNone).
    usize FindUserPortOverride(StringView name) const noexcept;
    // 이름 표·객체 표 중 짧은 쪽 길이다(어긋나면 Warning 한 번).
    usize UserPortOverrideCount() noexcept;
    // name의 User 근원 타입이다(실행 설정이 없거나 User 근원이 아니면 무효 번호).
    PlumeTypeId UserPortSourceType(StringView name) const noexcept;
    // k번째 override 객체로 실행 객체를 만든다(그 이름의 User 근원이 없으면 NotFound, class가
    // 다르면 TypeMismatch).
    Result<UniquePtr<PlumePortRuntime>> MakeUserPortRuntime(usize order) const noexcept;
    // 시스템 기본 User 포트 객체를 이 컴포넌트 아래 새 객체로 복사한다(실패하면 만든 객체를
    // 버린다).
    Result<RootRef<PlumeDataPort>> CopyDefaultUserPort(const PlumeSimUserParameter& declared,
                                                       TypeId objectType) noexcept;
    // 모든 override 실행 객체를 다시 만든다(실행 설정이 없으면 모두 뗀다 — 맞지 않는 override는
    // Warning 뒤 기본값). 그 뒤 테이블을 다시 만든다.
    void RebuildUserPortRuntimes() noexcept;
    // 리플렉션 쓰기 Apply다(RebuildUserPortRuntimes).
    void RestartUserPorts() noexcept;
    // 모든 override를 지운다(SetSystem resetOverrides — 객체 Discard).
    void ClearUserPortOverrides() noexcept;
    // 자리에서 뗀 실행 객체를 보류 목록에 둔다(인스턴스가 없으면 바로 놓는다). 보류할 자리를 잡지
    // 못하면 Warning 뒤 인스턴스를 지우고 놓는다(해제 뒤 사용 막기).
    void RetirePortRuntime(UniquePtr<PlumePortRuntime> runtime) noexcept;
    // User 포트 테이블을 지금 실행 설정으로 다시 만든다: User 근원마다 같은 이름(대소문자 무시)의
    // override 실행 객체, 없으면 실행 설정 기본값이다. 바뀌었으면 현재 인스턴스에 change와 함께
    // 주고(9.13.5절 — 같은 override 객체의 값만 바꿨으면 ValuesOnly), 그 뒤 보류 목록을 놓는다.
    // 옛 실행 설정의 인스턴스가 남아 있으면 아무것도 하지 않는다. 적용 중(완료 알림 처리기)에 다시
    // 불리면 다시 맞춤만 표시하고, 바깥 적용이 끝난 뒤 처음부터 다시 맞춘다(보류는 마지막 적용
    // 뒤에만 놓는다 — PUD297).
    void ApplyUserPorts(PlumeUserPortChange change = PlumeUserPortChange::Replace) noexcept;
    // ApplyUserPorts 한 번의 본체다. 보류 목록을 놓아도 되면 참이다.
    bool ApplyUserPortTable(PlumeUserPortChange change) noexcept;
    // override 사본 하나를 새로 만든다(이름 intern·기본 객체 복사·표 자리 잡기 — 표와 영속 필드에는
    // 아직 넣지 않는다). interned에 이름을 둔다. 실패면 만든 사본을 버렸다.
    Result<ObjectHandle> NewUserPortCopy(const PlumeSimUserParameter& declared, TypeId objectType,
                                         Name& interned) noexcept;
    // NewUserPortCopy로 만든 사본을 영속 필드·이름 표·실행 객체 표에 더한다(자리는 잡혀 있다).
    // 실패면 아무것도 더하지 않는다(사본은 부르는 쪽이 버린다).
    Result<void> AddUserPortCopy(ObjectHandle made, Name name,
                                 UniquePtr<PlumePortRuntime> runtime) noexcept;
    // ---- 배열 포트 게임 API(EffectArrayPorts.cpp — 9.13.6절) ----
    // 객체 values와 context의 새 배열을 맞바꾼다(다시 부르면 되돌린다).
    using UserPortValueSwap = Result<void> (*)(World& world, ObjectHandle object,
                                               void* context) noexcept;
    // 검사 차례(9.13.6절): World 밖 WrongContext, set이면 편집기 World WrongContext(부를 때마다
    // Warning), 실행 설정 없음 InvalidArgument, 선언 없음 NotFound, 포트 class가 portType이 아님
    // TypeMismatch, 스크립트가 쓰지 않는 선언 NotFound. 맞으면 선언이다.
    Result<const PlumeSimUserParameter*> FindArrayUserPort(StringView name, TypeId portType,
                                                           bool set) const noexcept;
    // 지금 읽기 배열의 실행 상태다: CurrentInstance가 있으면 그 User 근원(UserPortData), 없으면
    // 그 이름의 override 실행 객체, 그것도 없으면 실행 설정 기본 User 포트다.
    Result<PlumeUserPortView> ArrayUserPortView(const PlumeSimUserParameter& declared,
                                                TypeId portType) const noexcept;
    // 설정 한 길의 3–6단계다(9.13.6절): override가 없으면 사본을 만들고, swap으로 값을 맞바꾸고,
    // 실행 객체를 만든 뒤 표에 넣고 ApplyUserPorts(ValuesOnly)를 한 번 부른다. 실패면 맞바꿈을
    // 되돌리고 만든 사본을 버린다(아무것도 바뀌지 않는다).
    Result<void> ReplaceUserPortValues(const PlumeSimUserParameter& declared, TypeId portType,
                                       UserPortValueSwap swap, void* context) noexcept;
    static void OnObjectReady(const ComponentAssetReady& ready) noexcept;
    // 활성 때 소유 Actor 속도다(못 읽으면 경고 뒤 0 — warmup 첫 tick용, PUD176).
    Vec3d ActivationOwnerVelocity() const noexcept;
    void WarnDeferredFields() noexcept;
    // 시스템 자산 렌더 덮어쓰기(data_->renderOverrides)를 값이 있는 칸만 컴포넌트 필드에
    // 쓴다(10.18.4절 — PUD433, stencil 값·mask는 자기 칸으로). 쓸 수 없는 값은 Warning이고 그 칸은
    // 그대로다.
    void ApplyRenderOverrides() noexcept;
    // 장면 표현이다(subsystem이 없거나 bridge가 없으면 null).
    PlumeSceneBridge* SceneBridge() const noexcept;
    // 실효 phase 계산이다(warn이면 부모 tick 설정을 못 읽을 때·포트 요구가 어긋날 때 경고).
    uint32 ComputePhase(bool warn) const noexcept;
    // tickBehavior Apply다(인스턴스가 없거나 solo면 아무것도 하지 않는다 — PUD184).
    void RecalculatePhase() noexcept;
    // forceSolo·customTimeDilation Apply다(UE UpdateInstanceSoloMode).
    void UpdateSoloMode() noexcept;
    // fixedBounds Apply다(도는 인스턴스에 넣는다).
    void ApplySystemFixedBounds() noexcept;
    // 인스턴스에 시스템 경계를 넣는다(무효면 경고 뒤 덮기 없음 — PUD176).
    void SetInstanceSystemBounds(PlumeSystemInstance& instance) noexcept;
    // 이미터 경계 표를 인스턴스에 넣는다(newInstance면 없는 이름을 경고).
    void ApplyEmitterBounds(PlumeSystemInstance& instance, bool newInstance) noexcept;
    // 이미터 경계 표의 같은 이름 항목 index다(없으면 IndexNone).
    usize FindEmitterBounds(StringView emitter) const noexcept;
    // 보조 tick을 지금 phase로 건다(Playing 전이면 OnRegisterTickFunctions가 건다).
    void RegisterSoloTick() noexcept;
    void UnregisterSoloTick() noexcept;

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

    // 실효 phase를 정하는 방식이다(8.22.6절). 리플렉션 쓰기는 setter를 지나 phase를 다시
    // 계산한다(PUD190 — 실행 중 API는 SetTickBehavior).
    ROCKS_PROPERTY(ReadOnly, Apply = "RecalculatePhase", Name = "tickBehavior", Edit,
                   Category = "Effect", Help = "How the simulation phase of the effect is chosen.")
    EffectTickBehavior tickBehavior_ = EffectTickBehavior::UsePrerequisites;
    ROCKS_SETTER(AssignTickBehavior, tickBehavior_)
    // 묶음 실행에서 빼고 따로 돌린다(UE bForceSolo — 실행 중 API는 SetForceSolo).
    ROCKS_PROPERTY(ReadOnly, Apply = "UpdateSoloMode", Name = "forceSolo", Edit, Advanced,
                   Category = "Effect",
                   Help = "Simulate the effect on its own instead of in a batch.")
    bool forceSolo_ = false;
    ROCKS_SETTER(AssignForceSolo, forceSolo_)
    // 시간 배율이다(UE CustomTimeDilation — 실행 중 API는 SetCustomTimeDilation).
    ROCKS_PROPERTY(ReadOnly, Apply = "UpdateSoloMode", Name = "customTimeDilation", Edit, Advanced,
                   Category = "Time", Min = 0, Help = "Scale applied to the time of the effect.")
    float customTimeDilation_ = 1.0f;
    ROCKS_SETTER(AssignCustomTimeDilation, customTimeDilation_)
    // 시스템 경계를 덮는다(UE SystemFixedBounds — 활성 때와 Apply가 인스턴스에 넣는다).
    ROCKS_PROPERTY(ReadOnly, Apply = "ApplySystemFixedBounds", Name = "fixedBounds", Edit, Advanced,
                   Category = "Bounds", Help = "Bounds used instead of the system bounds.")
    Optional<Box<double>> fixedBounds_;
    ROCKS_SETTER(AssignFixedBounds, fixedBounds_)

    // 나이 갱신 상태다(보조 tick이 필드를 넣고 seek 중·마지막 원하는 나이는 여기 남는다).
    ROCKS_NATIVE() PlumeAgeDriver ageDriver_;
    // 이미터 고정 경계 표다(PUD187 — 반사하지 않는다).
    ROCKS_NATIVE() Array<EffectEmitterBounds> emitterBounds_;
    // 객체 override k의 로드 기록이다(PU7d3b — 객체 override 수와 같은 길이, 등록 해제에 비움).
    ROCKS_NATIVE() Array<EffectObjectSlot> objectSlots_;
    // World 객체 값이다(9.15.4절 개정 166 — 실행 전용, 넣은 차례, 이름마다 하나).
    ROCKS_NATIVE() Array<EffectWorldObject> worldObjects_;
    // 객체 override 수와 참조 수의 어긋남을 이미 알렸는가다(새로 어긋날 때만 Warning).
    ROCKS_NATIVE() bool objectCountWarned_ = false;
    // User 포트 override 실행 객체다(override 차례 — 맞지 않는 override는 null).
    ROCKS_NATIVE() Array<UniquePtr<PlumePortRuntime>> userPortOverrideRuntimes_;
    // 이름 표와 객체 표 길이 어긋남을 이미 알렸는가다(새로 어긋날 때만 Warning).
    ROCKS_NATIVE() bool userPortCountWarned_ = false;
    // 인스턴스에 준(줄) User 포트 테이블이다(9.10.7절 — User 근원 차례, override 실행 객체 또는
    // 실행 설정 기본값을 가리킨다).
    ROCKS_NATIVE() Array<const PlumePortRuntime*> userPortTable_;
    // 뗐지만 도는 인스턴스(옛 실행 설정의 인스턴스 포함)가 아직 쓸 수 있는 실행 객체다
    // (테이블을 바꾼 뒤·그 인스턴스가 없어진 뒤 ApplyUserPorts가 놓는다).
    ROCKS_NATIVE() Array<UniquePtr<PlumePortRuntime>> retiredUserPorts_;
    // ApplyUserPorts 적용 중인가, 적용 중에 다시 불렸는가와 그 이유(둘 가운데 Replace가 있으면
    // Replace)다(PUD297).
    ROCKS_NATIVE() bool applyingUserPorts_ = false;
    ROCKS_NATIVE() bool reapplyUserPorts_ = false;
    ROCKS_NATIVE() PlumeUserPortChange reapplyUserPortChange_ = PlumeUserPortChange::ValuesOnly;
    // 보조 tick이 마지막으로 돈 World 프레임 번호 + 1이다(0은 아직 — 한 프레임 두 번 막기).
    ROCKS_NATIVE() uint64 soloTickFrame_ = 0;
    // 보조 tick을 건 Plume phase다(World에 걸려 있을 때만 뜻이 있다 — 걸림은
    // World::IsTickFunctionRegistered로 본다. 파괴·EndPlay가 World 쪽에서 풀 수 있으므로).
    ROCKS_NATIVE() uint32 soloTickPhase_ = 0;
    // 보조 tick 경고를 낸 활성인가(활성마다 한 번 — 변환·속도·나이 갱신).
    ROCKS_NATIVE() bool soloTransformWarned_ = false;
    ROCKS_NATIVE() bool soloVelocityWarned_ = false;
    ROCKS_NATIVE() bool soloTickWarned_ = false;
    // 렌더 경계 상태다(UE CurrLocalBounds·ForceUpdateTransformTime — 10.18.4절). boundsFrame_은
    // 강제 갱신 시간에 World delta를 마지막으로 더한 프레임 번호 + 1이다(0은 아직).
    ROCKS_NATIVE() PlumeBounds sceneBounds_;
    ROCKS_NATIVE() double forceUpdateTime_ = 0.0;
    ROCKS_NATIVE() uint64 boundsFrame_ = 0;
};

} // namespace rocks
