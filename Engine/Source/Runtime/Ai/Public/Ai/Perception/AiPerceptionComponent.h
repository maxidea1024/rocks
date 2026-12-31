#pragma once

#include <Ai/Perception/AiActorPerceptionInfo.h>
#include <Ai/Perception/AiPerceptionListener.h>
#include <Ai/Perception/AiPerceptionNotice.h>
#include <Ai/Perception/AiSenseConfig.h>
#include <Ai/Perception/AiSenseMask.h>
#include <Ai/Perception/AiStimulus.h>
#include <Base/TypeTraits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Name.h>
#include <Gameplay/Ai/GenericTeamId.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <World/Component.h>

namespace rocks {

class AiPerceptionSystem;

// AI가 감각으로 아는 것을 모으는 컴포넌트다(UE UAIPerceptionComponent — Docs/Design/AiRuntime
// 9.11절). 깨어날 때 perception 시스템에 listener로 등록하고, 시스템이 넘긴 자극을 대상 Actor마다
// 감각별로 모은다. owner가 AiController면 그 perception component로 걸리고 갱신된 Actor를
// ActorsPerceptionUpdated로 알린다. 다른 owner는 관찰자(AddObserver)로 받는다. Tick하지 않는다.
//
// 사용 예:
//   AiSenseConfigHearing hearing;
//   hearing.hearingRange = 1500.0f;
//   (void)perception.ConfigureSense(hearing);
//   Array<ObjectHandle> enemies(allocator);
//   (void)perception.HostileActors(enemies);
//
// 스레드: World의 게임 스레드 전용이다. 관찰자는 이 component의 Borrow 안에서 불린다.
ROCKS_CLASS(WorldOnly, DisplayName = "AI Perception", Category = "AI")
class ROCKS_AI_API AiPerceptionComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit AiPerceptionComponent(Allocator& allocator) noexcept;
    ~AiPerceptionComponent() noexcept override;

    // --- 설정(UE 같은 이름) ---

    // config와 같은 형식 칸이 있으면 바꾸고 없으면 더한다(UE ConfigureSense). 이미 listener면 새
    // 설정은 감각에 등록하고, 있던 설정은 만료 나이만 바꾼 뒤 시스템에 알린다. 오류: 할당 실패,
    // World 밖 InvalidArgument.
    template <class Config>
    Result<void> ConfigureSense(const Config& config) noexcept {
        static_assert(IsBaseOfV<AiSenseConfig, Config>, "Config must derive from AiSenseConfig");
        for (usize index = 0; index < sensesConfig.Size(); ++index) {
            if (Config* existing = sensesConfig[index].template Get<Config>()) {
                *existing = config;
                return ApplyConfiguredSense(index, false);
            }
        }

        auto made = EmplaceSenseConfig<Config>();
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        *sensesConfig[made.Value()].template Get<Config>() = config;
        return ApplyConfiguredSense(made.Value(), true);
    }

    // sense 설정이다(없으면 null — UE GetSenseConfig).
    const AiSenseConfig* SenseConfig(AiSenseId sense) const noexcept;

    template <class Config>
    const Config* SenseConfig() const noexcept {
        for (const InstancedStruct<AiSenseConfig>& config : sensesConfig) {
            if (const Config* found = config.template Get<Config>()) {
                return found;
            }
        }

        return nullptr;
    }

    // 시스템에 listener 속성을 다시 읽게 한다(UE RequestStimuliListenerUpdate).
    void RequestStimuliListenerUpdate() noexcept;

    // sense를 켜고 끈다(UE UpdatePerceptionAllowList). 설정이 없으면 Warning 뒤 무시한다.
    void UpdatePerceptionAllowList(AiSenseId sense, bool enable) noexcept;
    // 이름으로 켜고 끈다(UE SetSenseEnabled — 모르는 이름이면 아무것도 하지 않는다).
    void SetSenseEnabled(Name sense, bool enable) noexcept;
    // 설정이 있고 켜졌는지다(UE IsSenseEnabled).
    bool IsSenseEnabled(Name sense) const noexcept;
    bool IsSenseEnabled(AiSenseId sense) const noexcept;

    // 우세 감각을 바꾼다(UE SetDominantSense — 모든 인지 정보에도 둔다). None이면 없음이다.
    void SetDominantSense(Name sense) noexcept;
    AiSenseId DominantSenseId() const noexcept {
        return dominantSenseId_;
    }

    // 받는 감각이다(UE GetPerceptionFilter).
    AiSenseMask PerceptionFilter() const noexcept {
        return perceptionFilter_;
    }

    AiPerceptionListenerId ListenerId() const noexcept {
        return listenerId_;
    }

    // --- 몸·위치(UE 같은 이름) ---

    // owner가 Controller면 그 Pawn, 아니면 owner다(UE GetBodyActor).
    ObjectHandle BodyActor() const noexcept;
    // owner의 눈 시점이다(UE GetLocationAndDirection). 시점이 없으면 거짓이고 출력은 그대로다.
    bool LocationAndDirection(Vec3d& location, Vec3d& direction) const noexcept;
    // owner의 team이다(UE GetTeamIdentifier).
    GenericTeamId TeamIdentifier() const noexcept;

    // --- 인지 정보 질의(UE 같은 이름 — 목록 함수는 out 끝에 더하고 할당 실패만 오류다) ---

    // actor 정보다(없으면 null). 포인터는 다음 자극 처리·잊기 전까지 유효하다.
    const AiActorPerceptionInfo* ActorInfo(ObjectHandle actor) const noexcept;
    // 마지막으로 안 위치다(UE GetActorLocation — 없으면 AiInvalidLocation).
    Vec3d PerceivedActorLocation(ObjectHandle actor) const noexcept;
    // 적이고 아는 자극이 있는 대상이다(UE GetHostileActors).
    Result<void> HostileActors(Array<ObjectHandle>& out) const noexcept;
    // sense로 아는 적이다(UE GetHostileActorsBySense — 모르는 감각이면 Warning 뒤 성공).
    Result<void> HostileActorsBySense(Name sense, Array<ObjectHandle>& out) const noexcept;
    // 지금 감지 중인 대상이다(None이면 모든 감각 — UE GetCurrentlyPerceivedActors).
    Result<void> CurrentlyPerceivedActors(Name sense, Array<ObjectHandle>& out) const noexcept;
    // 아는(기억 포함) 대상이다(None이면 모든 감각 — UE GetKnownPerceivedActors).
    Result<void> KnownPerceivedActors(Name sense, Array<ObjectHandle>& out) const noexcept;
    // sense 자극이 가장 어린 대상 정보다(UE GetFreshestTrace — 없으면 null).
    const AiActorPerceptionInfo* FreshestTrace(AiSenseId sense) const noexcept;
    // 감지 성공 자극 중 가장 어린 나이다(UE GetYoungestStimulusAge — 없으면 NeverHappenedAge).
    float YoungestStimulusAge(ObjectHandle actor) const noexcept;
    bool HasAnyActiveStimulus(ObjectHandle actor) const noexcept;
    bool HasAnyCurrentStimulus(ObjectHandle actor) const noexcept;
    bool HasActiveStimulus(ObjectHandle actor, AiSenseId sense) const noexcept;
    // 인지 정보 수다(죽은 대상 포함 — 시험·진단).
    usize PerceivedActorCount() const noexcept {
        return perceptualData_.Count();
    }

    // --- 잊기(UE 같은 이름) ---

    void ForgetActor(ObjectHandle actor) noexcept;
    void ForgetAll() noexcept;

    // --- 자극(시스템이 부른다 — UE 같은 이름) ---

    // 처리 대기에 넣는다(만료 나이는 그 감각의 maxAge).
    void RegisterStimulus(ObjectHandle source, const AiStimulus& stimulus) noexcept;
    // 대기 자극을 처리한다(UE ProcessStimuli — 9.11절).
    void ProcessStimuli() noexcept;
    // 나이를 더하고 만료된 자극이 생겼는지 돌려준다(UE AgeStimuli).
    bool AgeStimuli(float rate) noexcept;
    // 처리할 자극이 있는지다.
    bool HasStimuliToProcess() const noexcept {
        return !stimuliToProcess_.IsEmpty();
    }

    // 시스템이 listener 번호를 둔다(UE StoreListenerId).
    void StoreListenerId(AiPerceptionListenerId id) noexcept {
        listenerId_ = id;
    }

    // --- 관찰자(AID56) ---

    // owner로 묶은 관찰자를 더한다(등록 순서로 부른다). 오류: 빈 delegate InvalidArgument, 할당
    // 실패.
    Result<AiPerceptionObserverHandle> AddObserver(const void* owner,
                                                   AiPerceptionObserver observer) noexcept;
    void RemoveObserver(AiPerceptionObserverHandle handle) noexcept;
    void RemoveObserversFrom(const void* owner) noexcept;

    // 감각 설정이다(UE SensesConfig — Instanced 하위 객체 대신 InstancedStruct, AID54).
    ROCKS_PROPERTY(Edit, Category = "AI Perception", Help = "Senses this component listens with.")
    Array<InstancedStruct<AiSenseConfig>> sensesConfig;
    // 위치를 정할 때 앞서는 감각 이름이다(UE DominantSense — None이면 없음).
    ROCKS_PROPERTY(Edit, Category = "AI Perception",
                   Help = "Sense that wins when choosing the last known location.")
    Name dominantSense;

protected:
    Result<void> OnAwake() noexcept override;
    void OnDestroy(EndPlayReason reason) noexcept override;

    // 성공 자극을 저장할지 정한다(UE ConditionallyStoreSuccessfulStimulus): 더 어리거나 강하면
    // 바꾼다. 반환은 바뀜으로 볼지다(기본 거짓).
    virtual bool ConditionallyStoreSuccessfulStimulus(AiStimulus& store,
                                                      const AiStimulus& stimulus) noexcept;
    // 만료 자극이다(UE HandleExpiredStimulus — 기본은 아무것도 하지 않는다).
    virtual void HandleExpiredStimulus(AiStimulus& store) noexcept {
        (void)store;
    }

private:
    struct StimulusToProcess {
        ObjectHandle source;
        AiStimulus stimulus;
    };

    struct ObserverEntry {
        AiPerceptionObserverHandle handle = InvalidAiPerceptionObserverHandle;
        const void* owner = nullptr;
        AiPerceptionObserver observer;
        bool removed = false;
    };

    template <class Config>
    Result<usize> EmplaceSenseConfig() noexcept {
        auto pushed = sensesConfig.TryPushBack(InstancedStruct<AiSenseConfig>());
        if (!pushed) {
            return Result<usize>::Failure(pushed.Error());
        }

        const usize index = sensesConfig.Size() - 1;
        auto made = sensesConfig[index].template Emplace<Config>(ConfigTypes(), ConfigAllocator());
        if (!made) {
            (void)sensesConfig.TryRemoveAt(index);
            return Result<usize>::Failure(made.Error());
        }

        return Result<usize>::Success(index);
    }

    TypeRegistry& ConfigTypes() const noexcept;
    Allocator& ConfigAllocator() const noexcept;
    Result<void> ApplyConfiguredSense(usize index, bool added) noexcept;
    // 감각을 찾거나 등록을 풀 시스템이다(AI를 껐어도 준다).
    AiPerceptionSystem* System() const noexcept;
    // listener를 걸거나 고칠 시스템이다. 아직 listener가 아니고 AI를 끈 맵이면 null이다
    // (IsAiSystemEnabled).
    AiPerceptionSystem* ListeningSystem() const noexcept;
    // sensesConfig를 모두 등록하고 listener로 건다. 감각이 없으면 걸지 않는다.
    Result<void> RegisterSenses(AiPerceptionSystem& system) noexcept;
    // config를 시스템에 등록한다(감각 instance·filter·만료 나이 — UE RegisterSenseConfig).
    Result<void> RegisterSenseConfig(AiPerceptionSystem& system,
                                     const InstancedStruct<AiSenseConfig>& config) noexcept;
    Result<void> SetMaxStimulusAge(AiSenseId sense, float maxAge) noexcept;
    AiSenseId SenseIdOf(Name sense) const noexcept;
    void CleanUp() noexcept;
    void RemoveDeadData() noexcept;
    bool IsAlive(ObjectHandle actor) const noexcept;
    void Notify(const AiPerceptionNotice& notice) noexcept;
    bool HasObservers() const noexcept;
    void SweepRemovedObservers() noexcept;
    template <class Predicate>
    Result<void> FilteredActors(Predicate&& predicate, Array<ObjectHandle>& out) const noexcept;

    ROCKS_NATIVE() Allocator* allocator_;
    ROCKS_NATIVE()
    OrderedMap<ObjectHandle, AiActorPerceptionInfo, Hash<ObjectHandle>> perceptualData_;
    ROCKS_NATIVE() Array<StimulusToProcess> stimuliToProcess_;
    ROCKS_NATIVE() Array<float> maxActiveAge_;
    ROCKS_NATIVE() Array<UniquePtr<ObserverEntry>> observers_;
    ROCKS_NATIVE() AiSenseMask perceptionFilter_;
    ROCKS_NATIVE() AiPerceptionListenerId listenerId_ = InvalidAiPerceptionListenerId;
    ROCKS_NATIVE() AiSenseId dominantSenseId_ = InvalidAiSenseId;
    ROCKS_NATIVE() AiPerceptionObserverHandle nextObserverHandle_ = 1;
    ROCKS_NATIVE() uint32 notifyDepth_ = 0;
    ROCKS_NATIVE() bool pendingObserverRemoval_ = false;
    ROCKS_NATIVE() bool forgetStaleActors_ = false;
    ROCKS_NATIVE() bool cleanedUp_ = false;
    // OnAwake를 지났다(뒤에 더한 설정을 바로 등록한다).
    ROCKS_NATIVE() bool awake_ = false;
};

} // namespace rocks
