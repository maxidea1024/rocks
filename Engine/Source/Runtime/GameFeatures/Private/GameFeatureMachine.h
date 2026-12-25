#pragma once

#include "GameFeatureRecord.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <GameFeatures/GameFeatureInfo.h>

namespace rocks {

class AssetManager;
class Engine;
class GameFeatureInstance;
class GameFeaturePolicy;
class ProjectPluginSet;

namespace detail {

// 기능들의 상태를 한 단계씩 옮기는 기계다(Docs/Design/ModularGameplay 6.4–6.5절). 기능은 의존
// 순서로 두므로 오르기는 앞에서, 내려가기는 뒤에서 훑는다.
//
// 규칙:
// - 기능의 목표는 요청한 상태와 기대는 쪽이 필요로 하는 상태 가운데 높은 것이다.
// - 오르기는 기대는 기능이 모두 그 단계에 있을 때, 내려가기는 나에게 기대는 기능이 모두 그 아래에
// 있을
//   때만 한다. 그래서 기대는 기능의 상태가 나보다 낮은 때는 없다.
// - hook·답·알림 안에서 SetTargetState가 다시 올 수 있다. 그래서 기록은 주소가 바뀌지 않고, 바깥을
// 부른
//   뒤에는 목표를 다시 셈한다.
//
// 스레드: 게임 스레드 전용이다.
class GameFeatureMachine {
public:
    GameFeatureMachine(Allocator& allocator, Engine& engine, AssetManager& assets,
                       GameFeatureSubsystem& owner) noexcept;
    ~GameFeatureMachine();
    GameFeatureMachine(const GameFeatureMachine&) = delete;
    GameFeatureMachine& operator=(const GameFeatureMachine&) = delete;

    // 켜진 기능의 목록과 시작 상태를 만든다. plugins가 null이면 기능이 없다. policy는 null일 수
    // 있고 이 객체보다 오래 산다. overrides는 game.features의 값이다. 오류: 맞지 않는 overrides
    // InvalidArgument, 할당 실패.
    Result<void> Build(const ProjectPluginSet* plugins, GameFeaturePolicy* policy,
                       StringView overrides) noexcept;

    // 프레임 하나만큼 나아간다. seconds는 이 프레임의 실제 시간이다.
    void Advance(double seconds) noexcept;
    void EnterInitialStates() noexcept;
    // 모든 기능을 Installed로 내리고 남은 답에 ShuttingDown을 준다. 여러 번 불러도 된다.
    void Shutdown() noexcept;

    Result<void> SetTargetState(StringView feature, GameFeatureState target,
                                GameFeatureCallback&& done) noexcept;

    // 게임이 첫 World를 연다. 켜진 기능마다 instance와 그 World(CurrentWorld)를 넣는다. action이
    // 실패한 기능은 Error를 남기고 이 instance에서만 뺀다. 오류(아무것도 바뀌지 않는다): action이나
    // 알림 안이면 Busy, 할당 실패.
    Result<void> AddInstance(GameFeatureInstance& instance) noexcept;
    // 넣은 instance가 다음 World를 열었다. 실패는 AddInstance와 같다. 오류: Busy.
    Result<void> OpenWorld(GameFeatureInstance& instance, bool netModeChanged) noexcept;
    // CurrentWorld가 끝났다. instance는 남는다.
    void CloseWorld(GameFeatureInstance& instance) noexcept;
    // 플레이어가 CurrentWorld의 PlayerController와 이어졌다.
    void JoinPlayer(GameFeatureInstance& instance, ObjectHandle playerController) noexcept;
    // CurrentWorld의 Actor나 컴포넌트가 새 객체가 되었다.
    void RegenerateActors(GameFeatureInstance& instance) noexcept;
    // 게임이 끝난다. 넣지 않은 instance면 아무것도 하지 않는다.
    void RemoveInstance(GameFeatureInstance& instance) noexcept;

    usize Count() const noexcept {
        return records_.Size();
    }

    GameFeatureInfo At(usize index) const noexcept;
    // 없는 기능이면 null이다.
    const GameFeatureRecord* Find(StringView feature) const noexcept;
    Result<void> Describe(StringBuilderBase& out) const noexcept;

private:
    // 다음 프레임에 줄 답이다.
    struct Answer {
        GameFeatureCallback done;
        ErrorCode error = ErrorCode::None;
    };

    GameFeatureRecord& Record(usize index) noexcept {
        return *records_[index];
    }

    usize IndexOf(StringView feature) const noexcept;
    Result<void> AddFeature(const ProjectPluginSet& plugins, usize index) noexcept;
    Result<void> ApplyOverrides(StringView overrides) noexcept;

    // 표지를 지우고 index와 그것이 기대는(건너 포함) 기능에 표시한다.
    void MarkDependencies(usize index) noexcept;
    // 표지를 지우고 index에 기대는(건너 포함) 기능에 표시한다. index 자신은 뺀다.
    void MarkDependents(usize index) noexcept;
    // 정책이 index와 그것이 기대는 기능을 올려도 된다고 하는지다. 거절은 Warning으로 남긴다.
    bool IsAllowed(usize index) noexcept;

    void UpdateGoals() noexcept;
    // 더 갈 수 없을 때까지 걸음을 옮긴다.
    void Run() noexcept;
    // 옮겼으면 참이다.
    bool StepUp(usize index) noexcept;
    bool StepDown(usize index) noexcept;
    bool SettleHolds(usize index) noexcept;

    // 요청을 내거나(기다리지 않는 문맥) 바로 읽는다(EnterInitialStates).
    void BeginRegister(usize index) noexcept;
    void BeginLoad(usize index) noexcept;
    Result<void> RequestData(GameFeatureRecord& record, AssetId asset) noexcept;
    Result<void> RequestAssets(GameFeatureRecord& record, AssetId asset,
                               Span<const StringView> bundles, Span<const AssetId> extra) noexcept;
    Result<void> LoadAssetsNow(GameFeatureRecord& record, AssetId asset,
                               Span<const StringView> bundles, Span<const AssetId> extra) noexcept;
    // 다 읽었다. hook을 부르고 상태를 옮긴다.
    void FinishLoad(usize index) noexcept;
    void CancelLoad(GameFeatureRecord& record) noexcept;

    void EnterRegistered(usize index) noexcept;
    void EnterLoaded(usize index) noexcept;
    void EnterActive(usize index) noexcept;
    // 데이터의 action마다 실행 객체를 만든다. 실패하면 reason에 이유를 쓴다.
    Result<void> CreateRuns(GameFeatureRecord& record, StringBuilderBase& reason) noexcept;

    // 앞의 count개 action에 짝이 되는 나오는 hook을 역순으로 부른다.
    void Unregister(GameFeatureRecord& record, usize count) noexcept;
    void Unload(GameFeatureRecord& record, usize count) noexcept;
    void Deactivate(GameFeatureRecord& record, usize count) noexcept;
    void ReleaseAssets(GameFeatureRecord& record) noexcept;
    void ReleaseData(GameFeatureRecord& record) noexcept;

    // instance와 그 World와 플레이어를 모든 action에 넣는다. 실패하면 넣은 것을 되돌리고 failed에
    // 그 순번을 쓴다. 자리는 AddInstance가 잡아 두었다.
    Result<void> Join(GameFeatureRecord& record, GameFeatureInstance& instance,
                      usize& failed) noexcept;
    // instance의 World를 모든 action에 넣는다. 되돌리기는 Join과 같다.
    Result<void> AddWorld(GameFeatureRecord& record, GameFeatureInstance& instance,
                          usize& failed) noexcept;
    // World에 있는 플레이어를 out 뒤에 붙인다.
    Result<void> CollectPlayers(GameFeatureInstance& instance,
                                Array<ObjectHandle>& out) const noexcept;
    // player가 World에 살아 있는 플레이어의 PlayerController인지다.
    static bool IsPlayer(World& world, ObjectHandle playerController) noexcept;
    // 플레이어를 모든 action에 알린다. hook이 World를 없애거나 플레이어를 내보내면 거기서 그친다.
    static void TellPlayer(GameFeatureRecord& record, GameFeatureInstance& instance, World& world,
                           ObjectHandle playerController) noexcept;
    // 앞의 count개 action에서 World를 역순으로 뺀다. World가 없으면 아무것도 하지 않는다.
    void RemoveWorld(GameFeatureRecord& record, GameFeatureInstance& instance,
                     usize count) noexcept;
    // 앞의 count개 action에서 instance를 역순으로 뺀다. World는 먼저 뺐다.
    void Leave(GameFeatureRecord& record, GameFeatureInstance& instance, usize count) noexcept;
    // 모든 instance를 넣은 역순으로 뺀다.
    void LeaveAll(GameFeatureRecord& record) noexcept;

    void SetState(usize index, GameFeatureState state) noexcept;
    // 걸음이 실패했다. 되돌리기는 부르는 쪽이 이미 했다.
    void Fail(usize index, GameFeatureState attempted, ErrorCode error, StringView reason) noexcept;
    // hook이 실패했다. 이유에 순번을 적는다.
    void FailHook(usize index, GameFeatureState attempted, usize action, ErrorCode error) noexcept;
    void NotifyFailures() noexcept;

    // 요청이 이루어진 기능의 답을 모아 준다.
    void Answers() noexcept;
    void QueueAnswer(GameFeatureRecord& record, ErrorCode error) noexcept;
    bool IsSatisfied(const GameFeatureRecord& record) const noexcept;
    // 다음 프레임에도 할 일이 있는지 다시 본다.
    void RefreshPending() noexcept;
    void WarnLongHolds(double seconds) noexcept;

    // World를 넣거나 빼며 action을 도는 중이다. hook이 그 World를 없애면 CloseWorld가 남은 몫을
    // 마저 뺀다.
    struct WorldWalk {
        GameFeatureRecord* record = nullptr;
        GameFeatureInstance* instance = nullptr;
        // World를 가진 앞의 action 수다.
        usize count = 0;
    };

    Allocator& allocator_;
    Engine& engine_;
    AssetManager& assets_;
    GameFeatureSubsystem& owner_;
    GameFeaturePolicy* policy_ = nullptr;
    // 의존 순서다(기대는 기능이 뒤).
    Array<UniquePtr<GameFeatureRecord>> records_;
    // 게임 World를 연 적이 있는 게임이다.
    Array<GameFeatureInstance*> instances_;
    // 자리는 SetTargetState가 미리 잡는다.
    Array<Answer> answers_;
    // 이 실행 파일이 쓰는 bundle이다.
    bool clientAssets_ = true;
    bool serverAssets_ = true;
    // 옮길 것이 남아 있다. 없으면 프레임마다 하는 일이 없다.
    bool pending_ = false;
    bool running_ = false;
    // EnterInitialStates 안이다. 에셋을 기다려 읽는다.
    bool blocking_ = false;
    bool entered_ = false;
    bool closed_ = false;
    // 정책에 묻는 중이다.
    bool asking_ = false;
    WorldWalk walk_;
};

} // namespace detail
} // namespace rocks
