#pragma once

#include <Core/Optional.h>
#include <Core/Delegate.h>
#include <Core/Function.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <GameFeatures/GameFeatureInfo.h>
#include <GameFeatures/GameFeatureState.h>

namespace rocks {

class GameFeatureInstance;
class StringBuilderBase;

namespace detail {
class GameFeatureMachine;
} // namespace detail

// 요청의 답이다. 요청한 상태를 만족하면 성공, 가다가 실패하면 그 오류, 기대는 기능이 실패하면
// DependencyFailed, 다른 요청이 대신하면 Cancelled, 엔진이 끝나면 ShuttingDown이다.
using GameFeatureCallback = Function<void(Result<void>)>;

// 켜고 끄는 게임 기능을 맡는 엔진 Subsystem이다(UE UGameFeaturesSubsystem — Docs/Design/
// ModularGameplay 5.3·6.4절). 기능 하나는 기술자에 gameFeature가 있는 켜진 플러그인 하나이고,
// 목록은 호스트가 HostServices에 올린 ProjectPluginSet에서 온다. 올리지 않았으면 기능이 없다.
//
// 상태는 프레임 시작에, World Tick 밖에서 한 단계씩 바뀐다. 기대는 기능은 함께 올라가고, 더
// 필요하지 않으면 함께 내려간다.
//
// 사용 예(호스트):
//   const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType(),
//                                             GameFeatureSubsystem::Type()};
//   config.subsystems = subsystems;
//
// 사용 예(게임):
//   auto* features = engine.GetSubsystem<GameFeatureSubsystem>();
//   auto done = GameFeatureCallback::TryCreate(
//       allocator, [](Result<void> result) noexcept { ShowFishingMenu(result.IsOk()); });
//   if (auto asked = features->SetTargetState("Fishing", GameFeatureState::Active,
//                                             Move(done.Value())); !asked) {
//       Log::Warning(LogMyGame, "Fishing cannot be turned on: {Error}",
//                    ErrorCodeName(asked.Error()));
//   }
//
// 스레드: 게임 스레드에서만 쓴다.
class ROCKS_GAMEFEATURES_API GameFeatureSubsystem final : public EngineSubsystem {
public:
    // 엔진 설정의 Subsystem 목록에 넣는 생성 정보다. EngineAssetsSubsystem이 함께 있어야 한다.
    static EngineSubsystemType Type() noexcept;

    explicit GameFeatureSubsystem(Allocator& allocator) noexcept;
    ~GameFeatureSubsystem() override;
    GameFeatureSubsystem(const GameFeatureSubsystem&) = delete;
    GameFeatureSubsystem& operator=(const GameFeatureSubsystem&) = delete;

    // 기능 목록과 시작 상태를 정한다. 아직 어떤 기능도 올리지 않는다. 오류: CVar game.features를
    // 읽을 수 없으면 InvalidArgument, 할당 실패.
    Result<void> Initialize(Engine& engine) noexcept override;
    void OnFrameBegin(Engine& engine) noexcept override;
    void BeginShutdown(Engine& engine) noexcept override;
    void Deinitialize(Engine& engine) noexcept override;

    // feature가 갈 상태를 정한다. 다음 프레임부터 한 단계씩 간다. done은 프레임 시작에 꼭 한 번
    // 온다(이미 그 상태여도 다음 프레임이다). 낮추면 이 기능에 기대는 기능도 같은 상태로 낮춘다.
    // 그것이 끄기를 붙잡으면 답도 그때까지 기다린다.
    // 오류(아무것도 바뀌지 않고 done은 호출자에게 남는다): 없는 기능 NotFound, 정책이 이 기능이나
    // 기대는 기능을 거절하면 Unsupported, 정책의 함수 안이면 Busy, 엔진이 끝나는 중 ShuttingDown,
    // 할당 실패.
    Result<void> SetTargetState(StringView feature, GameFeatureState target,
                                GameFeatureCallback&& done = {}) noexcept;

    // 모든 기능을 시작 상태까지 올리고 돌아온다. 에셋은 기다려 읽는다. GameFeatureInstance가 첫
    // 게임 World를 열 때 한 번 부르고, 그 뒤의 호출은 아무것도 하지 않는다. 이미 SetTargetState를
    // 받은 기능은 그 값을 따른다. 이르지 못한 기능은 Error를 남기고 나머지는 계속한다. action이나
    // 알림 안에서는 부르지 않는다(무시하고 Error를 남긴다).
    void EnterInitialStates() noexcept;

    // 지금 상태다. 없는 기능이면 빈 값이다.
    Optional<GameFeatureState> StateOf(StringView feature) const noexcept;

    // 켜져 있는지다. 끄는 중(action이 붙잡은 동안)이거나 없는 기능이면 거짓이다.
    bool IsActive(StringView feature) const noexcept;

    // 마지막 실패의 이유다(영어, 다음 프레임이나 다음 요청까지 유효). 없으면 빈 값이다.
    StringView LastError(StringView feature) const noexcept;

    // 기능 수와 index번째 기능이다(기대는 기능이 앞이다). index가 범위 밖이면 Fatal이다.
    usize Count() const noexcept;
    GameFeatureInfo At(usize index) const noexcept;

    // 기능마다 한 줄로 상태·목표·기대는 기능·붙잡은 이유·마지막 오류를 out에 붙인다
    // (game.listfeatures). 오류: 할당 실패.
    Result<void> Describe(StringBuilderBase& out) const noexcept;

    // 상태가 한 단계 바뀐 뒤 온다(기능 이름, 앞 상태, 새 상태). 받는 쪽은 SetTargetState를 불러도
    // 된다.
    MulticastDelegate<void(StringView, GameFeatureState, GameFeatureState)> stateChanged;
    // 상태로 가지 못했을 때 온다(기능 이름, 가려던 상태, 오류). 이유는 LastError다.
    MulticastDelegate<void(StringView, GameFeatureState, ErrorCode)> failed;

private:
    friend class GameFeatureInstance;

    // 게임이 들고 날 때다(GameFeatureInstance만 부른다 — detail::GameFeatureMachine).
    Result<void> AddInstance(GameFeatureInstance& instance) noexcept;
    Result<void> OpenInstanceWorld(GameFeatureInstance& instance, bool netModeChanged) noexcept;
    void CloseInstanceWorld(GameFeatureInstance& instance) noexcept;
    void JoinInstancePlayer(GameFeatureInstance& instance, ObjectHandle playerController) noexcept;
    void RegenerateInstanceActors(GameFeatureInstance& instance) noexcept;
    void RemoveInstance(GameFeatureInstance& instance) noexcept;

    Allocator& allocator_;
    UniquePtr<detail::GameFeatureMachine> machine_;
};

} // namespace rocks

// 다른 모듈이 GetSubsystem<GameFeatureSubsystem>()으로 찾는다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::GameFeatureSubsystem, ROCKS_GAMEFEATURES_API)
