#pragma once

#include <Ai/AiSettings.h>
#include <Ai/Perception/AiPerceptionListener.h>
#include <Ai/Perception/AiSense.h>
#include <Ai/Perception/AiSenseMask.h>
#include <Ai/Perception/AiSenseTypeInfo.h>
#include <Ai/Perception/AiStimulus.h>
#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Name.h>
#include <World/ActorNoise.h>
#include <World/ActorObserver.h>
#include <World/World.h>

namespace rocks {

class AiPerceptionComponent;
class GameplayDebuggerReport;

// World 하나의 AI perception이다(UE UAIPerceptionSystem — Docs/Design/AiRuntime 9.10절). 감각 종류
// 표와 감각 instance, listener(perception component), 자극 원천(Actor)을 쥐고 매 Tick 감각을 갱신해
// listener에 자극을 넘긴다. Initialize가 World의 소음 처리기(hearing)와 Actor 관찰자(Pawn
// 시작·Actor 끝)를 건다.
//
// 호스트가 World Subsystem 목록에 넣는다:
//   (void)config.worldSubsystems.TryPushBack(AiPerceptionSystem::Type());
//
// 사용 예:
//   if (auto* perception = world.GetSubsystem<AiPerceptionSystem>()) {
//       (void)perception->RegisterSource(perception->SenseNameOf(hearing), actor);
//   }
//
// AI를 끈 맵(WorldSettings::enableAiSystem)에서는 새 listener와 원천의 등록이 NotReady이고, 소음과
// 새 Pawn을 받지 않는다. 이미 등록한 것은 풀 때까지 그대로다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API AiPerceptionSystem final : public WorldSubsystem {
public:
    explicit AiPerceptionSystem(Allocator& allocator) noexcept;
    ~AiPerceptionSystem() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "AiPerceptionSystem", Game·Tryout·Preview
    // World).
    static WorldSubsystemType Type() noexcept;

    // 설정을 읽고 내장 감각 종류를 등록하고 World 소음 처리기·Actor 관찰자를 건다. 자리가 이미
    // 쓰이면 Error 뒤 AlreadyRegistered다. 할당 실패는 그 오류다.
    Result<void> Initialize(World& world) noexcept override;
    // 모든 Autoregister Pawn 감각의 원천 등록을 대기에 넣고 aging 시각을 지금으로 둔다(UE
    // StartPlay).
    void OnWorldBeginPlay(World& world) noexcept override;
    // 걸어 둔 자리를 비우고 감각·표를 지운다.
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // 매 프레임 갱신이다(UE Tick 순서 — 9.10절).
    void OnTick(World& world, const TickContext& context) noexcept override;

    // --- 감각 종류(9.9절) ---

    // 감각 종류를 등록한다. 오류: 같은 이름이 있으면 AlreadyExists, MaxAiSenses를 넘으면
    // CapacityExceeded, 빈 이름·함수 없음 InvalidArgument, 할당 실패.
    Result<AiSenseId> RegisterSenseType(const AiSenseTypeInfo& info) noexcept;

    // 이름(대소문자 무시 — Name 규칙)의 감각 번호다(없으면 InvalidAiSenseId).
    AiSenseId SenseIdOf(Name sense) const noexcept;
    AiSenseId SenseIdOf(StringView sense) const noexcept;
    // 감각 이름(Name — World 이름 pool이 없으면 None)·글자다.
    Name SenseNameOf(AiSenseId sense) const noexcept;
    StringView SenseText(AiSenseId sense) const noexcept;
    // config의 감각 종류다(없으면 InvalidAiSenseId — 9.9절).
    AiSenseId SenseIdOfConfig(const InstancedStruct<AiSenseConfig>& config) const noexcept;
    // config의 공통 부분이다(sense 종류의 설정이 아니면 null).
    const AiSenseConfig* ConfigBase(AiSenseId sense,
                                    const InstancedStruct<AiSenseConfig>& config) const noexcept;
    // config를 게임플레이 디버거의 보고서에 쓴다. perception은 config를 가진 component다. 감각
    // 종류의 설정이 아니면 아무것도 쓰지 않는다.
    void DescribeConfigTo(const InstancedStruct<AiSenseConfig>& config,
                          const AiPerceptionComponent& perception,
                          GameplayDebuggerReport& out) const noexcept;
    // 감각 종류 수다(AiActorPerceptionInfo 자극 자리 수).
    usize SenseTypeCount() const noexcept {
        return senseTypes_.Size();
    }

    // sense의 instance다(없으면 null — 처음 필요할 때 만든다).
    AiSense* SenseInstance(AiSenseId sense) const noexcept;
    // instance를 만들어 돌려준다(이미 있으면 그것 — UE RegisterSenseClass). 오류: 범위 밖
    // InvalidArgument, 할당 실패.
    Result<AiSense*> InstantiateSense(AiSenseId sense) noexcept;

    // Sense 형식의 instance다(만들어졌을 때만 — UE OnEvent의 감각 찾기). Sense::SenseTypeName으로
    // 찾는다(이름은 겹치지 않으므로 그 자리의 instance는 Sense다 — 내장 감각은 Initialize가 먼저
    // 등록한다).
    template <class Sense>
    Sense* InstantiatedSense() const noexcept {
        const AiSenseId id = SenseIdOf(Sense::SenseTypeName);
        return static_cast<Sense*>(SenseInstance(id));
    }

    // --- listener(UE 같은 이름 — component가 자기 Borrow 안에서 부른다) ---

    // listener를 등록하거나(번호 없음) 속성(team·filter)을 다시 읽는다. 오류: 할당 실패.
    Result<void> UpdateListener(AiPerceptionComponent& component) noexcept;
    // listener를 뺀다(없으면 아무것도 하지 않는다).
    void UnregisterListener(AiPerceptionComponent& component) noexcept;
    // sense 설정이 바뀌었다. 감각·listener가 없으면 Warning이다.
    void OnListenerConfigUpdated(AiSenseId sense, AiPerceptionComponent& component) noexcept;
    void OnListenerForgetsActor(const AiPerceptionComponent& component,
                                ObjectHandle actor) noexcept;
    void OnListenerForgetsAll(const AiPerceptionComponent& component) noexcept;

    // listener 기록이다(없으면 null).
    AiPerceptionListener* FindListener(AiPerceptionListenerId id) noexcept;
    usize ListenerCount() const noexcept {
        return listeners_.Count();
    }

    // listener마다 visitor(AiPerceptionListener&)다(등록 순서 — 도는 동안 listener를 더하거나 빼지
    // 않는다).
    template <class Visitor>
    void ForEachListener(Visitor&& visitor) noexcept {
        for (auto [id, listener] : listeners_) {
            (void)id;
            visitor(listener);
        }
    }

    // --- 원천(UE 같은 이름) ---

    // actor를 sense 원천으로 등록 대기에 넣는다(instance가 없으면 만든다 — UE
    // RegisterSourceForSenseClass). 오류: 모르는 이름 NotFound, null actor InvalidArgument, 할당
    // 실패.
    Result<void> RegisterSource(Name sense, ObjectHandle actor) noexcept;
    Result<void> RegisterSource(AiSenseId sense, ObjectHandle actor) noexcept;
    // actor를 만들어진 모든 감각의 원천으로 등록 대기에 넣는다. 오류: 할당 실패.
    Result<void> RegisterSource(ObjectHandle actor) noexcept;
    // actor를 sense(InvalidAiSenseId면 모든 감각) 원천에서 뺀다. 대기에서도 뺀다.
    void UnregisterSource(ObjectHandle actor, AiSenseId sense = InvalidAiSenseId) noexcept;
    // actor가 등록된 원천인 감각이다(대기 제외 — 시험·진단).
    AiSenseMask SourceSenses(ObjectHandle actor) const noexcept;

    // --- 자극 ---

    // delay초 뒤에 listener에 자극을 넘긴다(UE RegisterDelayedStimulus). 오류: 할당 실패(Error
    // 로그).
    void RegisterDelayedStimulus(AiPerceptionListenerId listener, float delay,
                                 ObjectHandle instigator, const AiStimulus& stimulus) noexcept;

    // 이 Tick의 World 게임 시간(초)이다(UE CurrentTime).
    double CurrentTime() const noexcept {
        return currentTime_;
    }

    World& GetWorld() const noexcept {
        return *world_;
    }

    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

    // --- 설정(9.7절 — Initialize가 읽은 값) ---

    // Initialize가 읽은 AI 설정 사본이다(설정 문맥이 없으면 기본값 — sight 예산 등).
    const AiSettings& Settings() const noexcept {
        return settings_;
    }

    bool ForgetStaleActors() const noexcept {
        return settings_.forgetStaleActors;
    }

    float PerceptionAgingRate() const noexcept {
        return settings_.perceptionAgingRate;
    }

    float HearingSpeedOfSoundSq() const noexcept {
        return settings_.hearingSpeedOfSoundSq;
    }

    CollisionChannel SightCollisionChannel() const noexcept {
        return settings_.defaultSightCollisionChannel;
    }

private:
    struct SenseTypeEntry {
        AiSenseTypeInfo info;
        Name name;
        UniquePtr<AiSense> instance;
    };

    struct SourceRegistration {
        AiSenseId sense = InvalidAiSenseId;
        ObjectHandle actor;
    };

    struct DelayedStimulus {
        double deliveryTime = 0.0;
        AiPerceptionListenerId listener = InvalidAiPerceptionListenerId;
        ObjectHandle instigator;
        AiStimulus stimulus;
    };

    static void OnNoise(void* context, const ActorNoise& noise) noexcept;
    static void OnActor(void* context, World& world, const ActorNotice& notice) noexcept;

    Result<void> RegisterBuiltInSenses() noexcept;
    void PerformSourceRegistration() noexcept;
    bool AgeStimuli(float amount) noexcept;
    bool DeliverDelayedStimuli(bool sort) noexcept;
    void ProcessListenerStimuli() noexcept;
    void CacheListenerLocations() noexcept;
    void OnNewPawn(ObjectHandle pawn) noexcept;
    void RegisterPlayingPawns(AiSenseId sense) noexcept;
    void RemoveListener(AiPerceptionListenerId id) noexcept;
    // listener 속성(team·filter·owner)을 component에서 다시 읽는다.
    void ReadListenerProperties(AiPerceptionListener& listener,
                                const AiPerceptionComponent& component) noexcept;

    Allocator* allocator_;
    World* world_ = nullptr;
    Array<SenseTypeEntry> senseTypes_;
    OrderedMap<AiPerceptionListenerId, AiPerceptionListener> listeners_;
    OrderedMap<ObjectHandle, AiSenseMask, Hash<ObjectHandle>> registeredSources_;
    Array<SourceRegistration> sourcesToRegister_;
    Array<DelayedStimulus> delayedStimuli_;
    AiPerceptionListenerId nextListenerId_ = 1;
    double currentTime_ = 0.0;
    double nextStimuliAgingTick_ = 0.0;
    bool handlePawnNotification_ = false;
    bool tookNoiseHandler_ = false;
    bool tookActorObserver_ = false;
    AiSettings settings_;
};

} // namespace rocks

// 다른 모듈이 GetSubsystem<AiPerceptionSystem>()으로 찾으므로 모듈 사이에 같은 키를 쓴다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::AiPerceptionSystem, ROCKS_AI_API)
