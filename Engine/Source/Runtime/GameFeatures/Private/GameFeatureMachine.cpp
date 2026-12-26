#include "GameFeatureMachine.h"
#include "GameFeatureSettings.h"
#include "GameFeaturesLog.h"

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <GameFeatures/GameFeaturePolicy.h>
#include <Platform/Fatal.h>
#include <Projects/ProjectPluginSet.h>

// 기능 목록·요청·목표·답이다(Docs/Design/ModularGameplay 6.4절). 걸음의 내용은
// GameFeatureTransitions.cpp에 있다.
namespace rocks::detail {
namespace {

// 한 기능이 한 프레임에 갈 수 있는 걸음 수다. 끝에서 끝까지 갔다 오는 거리다. hook이 목표를 서로
// 뒤집어도 프레임이 끝난다.
constexpr uint32 MaxGameFeatureSteps = 6;

// 기술자의 상태 값은 순서가 같다(5.1절).
GameFeatureState StateFromDescriptor(DescriptorGameFeatureState state) noexcept {
    static_assert(static_cast<uint8>(DescriptorGameFeatureState::Active) ==
                      static_cast<uint8>(GameFeatureState::Active) &&
                  static_cast<uint8>(DescriptorGameFeatureState::Loaded) ==
                      static_cast<uint8>(GameFeatureState::Loaded) &&
                  static_cast<uint8>(DescriptorGameFeatureState::Registered) ==
                      static_cast<uint8>(GameFeatureState::Registered));
    return static_cast<GameFeatureState>(state);
}

GameFeatureState HigherState(GameFeatureState left, GameFeatureState right) noexcept {
    return left < right ? right : left;
}

GameFeatureState NextState(GameFeatureState state) noexcept {
    return static_cast<GameFeatureState>(static_cast<uint8>(state) + 1);
}

} // namespace

GameFeatureMachine::GameFeatureMachine(Allocator& allocator, Engine& engine, AssetManager& assets,
                                       GameFeatureSubsystem& owner) noexcept
    : allocator_(allocator), engine_(engine), assets_(assets), owner_(owner), records_(allocator),
      instances_(allocator), answers_(allocator) {
}

GameFeatureMachine::~GameFeatureMachine() = default;

// --- 목록 ---

usize GameFeatureMachine::IndexOf(StringView feature) const noexcept {
    for (usize index = 0; index < records_.Size(); ++index) {
        if (records_[index]->name.View() == feature) {
            return index;
        }
    }

    return IndexNone;
}

const GameFeatureRecord* GameFeatureMachine::Find(StringView feature) const noexcept {
    const usize index = IndexOf(feature);
    return index == IndexNone ? nullptr : records_[index].Get();
}

Result<void> GameFeatureMachine::AddFeature(const ProjectPluginSet& plugins, usize index) noexcept {
    const PluginDescriptor& plugin = plugins.At(index);
    auto made = UniquePtr<GameFeatureRecord>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    GameFeatureRecord& record = *made.Value();
    if (auto named = record.name.TryAssign(plugin.Name()); !named) {
        return named;
    }

    if (auto placed = record.directory.TryAssign(plugin.Directory()); !placed) {
        return placed;
    }

    for (const StringView part : {StringView("/"), plugin.Name(), StringView("/"), plugin.Name()}) {
        if (auto written = record.dataPath.TryAppend(part); !written) {
            return written;
        }
    }

    // 목록이 의존 순서라 기대는 기능은 이미 있다. 기능이 아닌 플러그인은 늘 켜져 있으므로 뺀다.
    for (usize at = 0; at < plugin.DependencyCount(); ++at) {
        const usize dependency = IndexOf(plugin.Dependency(at).name);
        if (dependency == IndexNone) {
            continue;
        }

        if (auto pushed = record.dependencies.TryPushBack(static_cast<uint32>(dependency));
            !pushed) {
            return pushed;
        }
    }

    record.initial = StateFromDescriptor(plugin.GameFeatureInitialState());
    return records_.TryPushBack(Move(made.Value()));
}

Result<void> GameFeatureMachine::ApplyOverrides(StringView overrides) noexcept {
    // 표지는 이미 바꾼 기능이다(같은 기능을 두 번 적으면 어느 쪽을 뜻하는지 알 수 없다).
    GameFeatureOverrideReader reader(overrides);
    while (reader.Next()) {
        const usize index = IndexOf(reader.Feature());
        if (index == IndexNone || Record(index).marked) {
            Log::Error(LogGameFeatures, "game.features: '{Entry}' {Problem}", reader.Entry(),
                       index == IndexNone ? StringView("does not name an enabled game feature")
                                          : StringView("names a feature that is already listed"));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Record(index).marked = true;
        Record(index).initial = reader.State();
    }

    if (!reader.IsValid()) {
        Log::Error(LogGameFeatures,
                   "game.features: '{Entry}' is not <feature>:<Installed|Registered|Loaded|Active>",
                   reader.Entry());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> GameFeatureMachine::Build(const ProjectPluginSet* plugins, GameFeaturePolicy* policy,
                                       StringView overrides) noexcept {
    policy_ = policy;
    if (plugins != nullptr) {
        clientAssets_ = plugins->TargetType() != DescriptorTargetType::Server;
        serverAssets_ = plugins->TargetType() != DescriptorTargetType::Client;
        for (usize index = 0; index < plugins->Count(); ++index) {
            if (!plugins->At(index).IsGameFeature()) {
                continue;
            }

            if (auto added = AddFeature(*plugins, index); !added) {
                return added;
            }
        }
    }

    if (auto applied = ApplyOverrides(overrides); !applied) {
        return applied;
    }

    if (policy_ != nullptr) {
        for (const UniquePtr<GameFeatureRecord>& record : records_) {
            record->initial = policy_->InitialState(record->name.View(), record->initial);
        }
    }

    return Result<void>::Success();
}

// --- 의존 ---

void GameFeatureMachine::MarkDependencies(usize index) noexcept {
    for (usize at = 0; at < records_.Size(); ++at) {
        Record(at).marked = at == index;
    }

    // 기대는 기능은 늘 앞에 있으므로 뒤에서 한 번 훑으면 된다.
    for (usize at = index + 1; at-- > 0;) {
        if (!Record(at).marked) {
            continue;
        }

        for (const uint32 dependency : Record(at).dependencies) {
            Record(dependency).marked = true;
        }
    }
}

void GameFeatureMachine::MarkDependents(usize index) noexcept {
    for (usize at = 0; at < records_.Size(); ++at) {
        Record(at).marked = false;
        for (const uint32 dependency : Record(at).dependencies) {
            Record(at).marked =
                Record(at).marked || dependency == index || Record(dependency).marked;
        }
    }
}

bool GameFeatureMachine::IsAllowed(usize index) noexcept {
    if (policy_ == nullptr) {
        return true;
    }

    MarkDependencies(index);
    for (usize at = 0; at <= index; ++at) {
        if (!Record(at).marked) {
            continue;
        }

        StringBuilder<> reason(allocator_);
        asking_ = true;
        const bool allowed = policy_->IsAllowed(Record(at).name.View(), reason);
        asking_ = false;
        if (!allowed) {
            Log::Warning(LogGameFeatures,
                         "{Feature} cannot be used: the game policy refuses {Refused} ({Reason})",
                         Record(index).name.View(), Record(at).name.View(),
                         reason.View().IsEmpty() ? StringView("no reason given") : reason.View());
            return false;
        }
    }

    return true;
}

void GameFeatureMachine::UpdateGoals() noexcept {
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        record->goal = record->wanted;
        record->settled = record->wanted;
    }

    for (usize index = records_.Size(); index-- > 0;) {
        const GameFeatureRecord& dependent = Record(index);
        // 아직 내려가지 않은 상태도 기대는 기능을 붙잡는다.
        const GameFeatureState needed = HigherState(dependent.goal, dependent.state);
        for (const uint32 dependency : dependent.dependencies) {
            Record(dependency).goal = HigherState(Record(dependency).goal, needed);
            Record(dependency).settled = HigherState(Record(dependency).settled, dependent.settled);
        }
    }
}

// --- 요청 ---

Result<void> GameFeatureMachine::SetTargetState(StringView feature, GameFeatureState target,
                                                GameFeatureCallback&& done) noexcept {
    if (closed_) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (asking_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const usize index = IndexOf(feature);
    if (index == IndexNone) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (static_cast<usize>(target) >= GameFeatureStateCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이 요청이 물리는 답과 나중에 모을 답의 자리를 함께 잡는다. 그래서 답을 모을 때는 실패하지
    // 않는다.
    if (auto reserved = answers_.TryReserve(answers_.Size() + 2 * records_.Size()); !reserved) {
        return reserved;
    }

    if (target > GameFeatureState::Installed && !IsAllowed(index)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    MarkDependents(index);
    StringBuilder<> lowered(allocator_);
    for (usize at = index + 1; at < records_.Size(); ++at) {
        GameFeatureRecord& dependent = Record(at);
        if (!dependent.marked) {
            continue;
        }

        // 시작 전이면 시작 상태도 낮춘다. 그러지 않으면 시작할 때 이 요청을 도로 끌어 올린다.
        if (!entered_ && dependent.initial > target) {
            dependent.initial = target;
        }

        if (dependent.wanted <= target) {
            continue;
        }

        dependent.wanted = target;
        dependent.requested = true;
        QueueAnswer(dependent, ErrorCode::Cancelled);
        // 로그에만 쓰는 이름이다. 할당하지 못하면 목록이 짧아질 뿐이다.
        (void)lowered.TryAppendFormat("{}{}", lowered.View().IsEmpty() ? "" : ", ",
                                      dependent.name.View());
    }

    GameFeatureRecord& record = Record(index);
    QueueAnswer(record, ErrorCode::Cancelled);
    record.wanted = target;
    record.requested = true;
    record.lastError.Clear();
    record.done = Move(done);
    pending_ = true;
    if (!lowered.View().IsEmpty()) {
        Log::Info(LogGameFeatures,
                  "{Feature} goes to {State}, so do the features that need it: "
                  "{Dependents}",
                  record.name.View(), GameFeatureStateName(target), lowered.View());
    }

    return Result<void>::Success();
}

void GameFeatureMachine::EnterInitialStates() noexcept {
    if (entered_ || closed_) {
        return;
    }

    if (running_) {
        Log::Error(LogGameFeatures,
                   "The initial states cannot be entered from a game feature action or event");
        return;
    }

    entered_ = true;
    for (usize index = 0; index < records_.Size(); ++index) {
        GameFeatureRecord& record = Record(index);
        if (record.requested || record.initial == GameFeatureState::Installed ||
            !IsAllowed(index)) {
            continue;
        }

        record.wanted = record.initial;
    }

    blocking_ = true;
    Run();
    blocking_ = false;
    RefreshPending();
    for (usize index = 0; index < records_.Size(); ++index) {
        const GameFeatureRecord& record = Record(index);
        // 실패한 기능은 이미 이유를 남겼다(wanted도 낮췄다).
        if (record.state < record.wanted) {
            Log::Error(LogGameFeatures, "{Feature} did not reach {State} before the game started",
                       record.name.View(), GameFeatureStateName(record.wanted));
        }
    }
}

// --- 진행 ---

void GameFeatureMachine::Run() noexcept {
    running_ = true;
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        record->steps = 0;
    }

    bool moved = true;
    while (moved) {
        moved = false;
        for (usize index = 0; index < records_.Size(); ++index) {
            // hook이 목표를 바꿀 수 있으므로 걸음마다 다시 셈한다.
            UpdateGoals();
            moved = SettleHolds(index) || moved;
            moved = StepUp(index) || moved;
        }

        for (usize index = records_.Size(); index-- > 0;) {
            UpdateGoals();
            moved = StepDown(index) || moved;
        }
    }

    UpdateGoals();
    running_ = false;
}

bool GameFeatureMachine::StepUp(usize index) noexcept {
    GameFeatureRecord& record = Record(index);
    if (record.step == GameFeatureStep::WaitingForHolds) {
        return false;
    }

    if (record.step != GameFeatureStep::None) {
        if (record.goal <= record.state) {
            CancelLoad(record);
            return true;
        }

        if (record.load->IsFinished()) {
            FinishLoad(index);
            return true;
        }

        if (!blocking_) {
            return false;
        }

        // 시작 전에 낸 요청이다. 기다려 읽는 길로 다시 낸다.
        CancelLoad(record);
    }

    if (record.goal <= record.state || record.steps >= MaxGameFeatureSteps) {
        return false;
    }

    const GameFeatureState next = NextState(record.state);
    for (const uint32 dependency : record.dependencies) {
        const GameFeatureRecord& needed = Record(dependency);
        if (needed.state < next || needed.step == GameFeatureStep::WaitingForHolds) {
            return false;
        }
    }

    ++record.steps;
    switch (next) {
    case GameFeatureState::Registered:
        BeginRegister(index);
        break;
    case GameFeatureState::Loaded:
        BeginLoad(index);
        break;
    default:
        EnterActive(index);
        break;
    }

    return true;
}

bool GameFeatureMachine::StepDown(usize index) noexcept {
    GameFeatureRecord& record = Record(index);
    if (record.goal >= record.state || record.step != GameFeatureStep::None ||
        record.steps >= MaxGameFeatureSteps) {
        return false;
    }

    for (usize at = index + 1; at < records_.Size(); ++at) {
        const GameFeatureRecord& dependent = Record(at);
        if (!dependent.dependencies.Contains(static_cast<uint32>(index))) {
            continue;
        }

        if (dependent.state >= record.state || dependent.step == GameFeatureStep::WaitingForHolds) {
            return false;
        }
    }

    ++record.steps;
    switch (record.state) {
    case GameFeatureState::Active:
        Deactivate(record, record.runs.Size());
        (void)SettleHolds(index);
        break;
    case GameFeatureState::Loaded:
        Unload(record, record.runs.Size());
        ReleaseAssets(record);
        SetState(index, GameFeatureState::Registered);
        break;
    default:
        Unregister(record, record.runs.Size());
        ReleaseData(record);
        SetState(index, GameFeatureState::Installed);
        break;
    }

    return true;
}

bool GameFeatureMachine::SettleHolds(usize index) noexcept {
    GameFeatureRecord& record = Record(index);
    if (record.step != GameFeatureStep::WaitingForHolds || !record.holds->IsEmpty()) {
        return false;
    }

    record.step = GameFeatureStep::None;
    record.holds.Reset();
    // 실패한 켜기의 되돌림이면 이미 Loaded다.
    if (record.state == GameFeatureState::Active) {
        SetState(index, GameFeatureState::Loaded);
    }

    return true;
}

void GameFeatureMachine::Advance(double seconds) noexcept {
    if (!pending_) {
        return;
    }

    WarnLongHolds(seconds);
    Run();
    Answers();
    RefreshPending();
}

void GameFeatureMachine::RefreshPending() noexcept {
    pending_ = !answers_.IsEmpty();
    UpdateGoals();
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        pending_ = pending_ || record->goal != record->state ||
                   record->step != GameFeatureStep::None || static_cast<bool>(record->done);
    }
}

void GameFeatureMachine::WarnLongHolds(double seconds) noexcept {
    constexpr double MillisecondsPerSecond = 1000.0;
    const double limit =
        static_cast<double>(GameFeatureHoldWarningVar.Get()) / MillisecondsPerSecond;
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        if (record->step != GameFeatureStep::WaitingForHolds) {
            continue;
        }

        record->holdSeconds += seconds;
        if (record->holdWarned || limit <= 0.0 || record->holdSeconds < limit ||
            record->holds->IsEmpty()) {
            continue;
        }

        record->holdWarned = true;
        StringBuilder<> reasons(allocator_);
        (void)record->holds->Describe(reasons);
        Log::Warning(LogGameFeatures,
                     "{Feature} is still kept from turning off after {Seconds} s: "
                     "{Reasons}",
                     record->name.View(), record->holdSeconds, reasons.View());
    }
}

// --- 답과 실패 ---

bool GameFeatureMachine::IsSatisfied(const GameFeatureRecord& record) const noexcept {
    // settled보다 위면 내려가다 기대는 쪽에 막혀 있는 것이다. 아직 끝나지 않았다.
    return record.state >= record.wanted && record.state <= record.settled &&
           record.step != GameFeatureStep::WaitingForHolds;
}

void GameFeatureMachine::QueueAnswer(GameFeatureRecord& record, ErrorCode error) noexcept {
    if (!record.done) {
        return;
    }

    Answer answer;
    answer.done = Move(record.done);
    answer.error = error;
    record.done = GameFeatureCallback();
    if (auto queued = answers_.TryPushBack(Move(answer)); !queued) {
        platform::Fatal("Game feature answers grew past their reserved storage");
    }
}

void GameFeatureMachine::Answers() noexcept {
    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        if (IsSatisfied(*record)) {
            QueueAnswer(*record, ErrorCode::None);
        }
    }

    // 답을 받은 쪽이 다시 요청하면 뒤에 새 답이 붙을 수 있다. 그것은 다음 프레임에 준다.
    const usize count = answers_.Size();
    for (usize index = 0; index < count; ++index) {
        GameFeatureCallback done = Move(answers_[index].done);
        const ErrorCode error = answers_[index].error;
        done(error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error));
    }

    for (usize index = count; index < answers_.Size(); ++index) {
        answers_[index - count] = Move(answers_[index]);
    }

    // 준 답과 옮긴 답의 자리는 비어 있다. 줄이기만 하므로 실패하지 않는다.
    while (!answers_.IsEmpty() && !answers_.Last().done) {
        (void)answers_.TryPopBack();
    }
}

void GameFeatureMachine::Fail(usize index, GameFeatureState attempted, ErrorCode error,
                              StringView reason) noexcept {
    GameFeatureRecord& record = Record(index);
    Log::Error(LogGameFeatures, "{Feature} could not become {State}: {Reason} ({Error})",
               record.name.View(), GameFeatureStateName(attempted), reason, ErrorCodeName(error));
    // 이유를 담지 못하면 오류 이름만 남는다(로그에는 온전한 이유가 있다).
    if (!record.lastError.TryAssign(reason)) {
        (void)record.lastError.TryAssign(ErrorCodeName(error));
    }

    record.failure = error;
    record.failedState = attempted;
    if (record.wanted > record.state) {
        record.wanted = record.state;
        QueueAnswer(record, error);
    }

    MarkDependents(index);
    for (usize at = index + 1; at < records_.Size(); ++at) {
        GameFeatureRecord& dependent = Record(at);
        if (!dependent.marked || dependent.wanted <= record.state) {
            continue;
        }

        Log::Error(LogGameFeatures, "{Feature} could not become {State}: it needs {Failed}",
                   dependent.name.View(), GameFeatureStateName(dependent.wanted),
                   record.name.View());
        StringBuilder<> text(allocator_);
        if (!text.TryAppendFormat("it needs {}, which could not become {}", record.name.View(),
                                  GameFeatureStateName(attempted)) ||
            !dependent.lastError.TryAssign(text.View())) {
            (void)dependent.lastError.TryAssign(ErrorCodeName(ErrorCode::DependencyFailed));
        }

        dependent.failure = ErrorCode::DependencyFailed;
        dependent.failedState = dependent.wanted;
        dependent.wanted = record.state;
        QueueAnswer(dependent, ErrorCode::DependencyFailed);
    }

    NotifyFailures();
}

void GameFeatureMachine::NotifyFailures() noexcept {
    for (usize index = 0; index < records_.Size(); ++index) {
        GameFeatureRecord& record = Record(index);
        const ErrorCode error = record.failure;
        if (error == ErrorCode::None) {
            continue;
        }

        record.failure = ErrorCode::None;
        owner_.failed.Broadcast(record.name.View(), record.failedState, error);
    }
}

void GameFeatureMachine::SetState(usize index, GameFeatureState state) noexcept {
    GameFeatureRecord& record = Record(index);
    const GameFeatureState from = record.state;
    record.state = state;
    Log::Info(LogGameFeatures, "{Feature} is now {State}", record.name.View(),
              GameFeatureStateName(state));
    owner_.stateChanged.Broadcast(record.name.View(), from, state);
}

// --- 종료 ---

void GameFeatureMachine::Shutdown() noexcept {
    if (closed_) {
        return;
    }

    closed_ = true;
    running_ = true;
    // 기대는 기능이 뒤에 있으므로 뒤에서부터 끝까지 내린다.
    for (usize index = records_.Size(); index-- > 0;) {
        GameFeatureRecord& record = Record(index);
        record.wanted = GameFeatureState::Installed;
        if (record.step == GameFeatureStep::LoadingData ||
            record.step == GameFeatureStep::LoadingAssets) {
            CancelLoad(record);
        }

        if (record.state == GameFeatureState::Active && record.step == GameFeatureStep::None) {
            Deactivate(record, record.runs.Size());
        }

        if (record.step == GameFeatureStep::WaitingForHolds) {
            if (!record.holds->IsEmpty()) {
                StringBuilder<> reasons(allocator_);
                (void)record.holds->Describe(reasons);
                Log::Info(LogGameFeatures,
                          "{Feature} turns off without waiting because the engine is closing: "
                          "{Reasons}",
                          record.name.View(), reasons.View());
            }

            record.step = GameFeatureStep::None;
            record.holds.Reset();
            if (record.state == GameFeatureState::Active) {
                SetState(index, GameFeatureState::Loaded);
            }
        }

        if (record.state == GameFeatureState::Loaded) {
            Unload(record, record.runs.Size());
            ReleaseAssets(record);
            SetState(index, GameFeatureState::Registered);
        }

        if (record.state == GameFeatureState::Registered) {
            Unregister(record, record.runs.Size());
            ReleaseData(record);
            SetState(index, GameFeatureState::Installed);
        }
    }

    for (const UniquePtr<GameFeatureRecord>& record : records_) {
        QueueAnswer(*record, ErrorCode::ShuttingDown);
    }

    for (usize index = 0; index < answers_.Size(); ++index) {
        GameFeatureCallback done = Move(answers_[index].done);
        const ErrorCode error = answers_[index].error;
        done(Result<void>::Failure(error));
    }

    answers_.Clear();
    pending_ = false;
    running_ = false;
}

// --- 조회 ---

GameFeatureInfo GameFeatureMachine::At(usize index) const noexcept {
    if (index >= records_.Size()) {
        platform::Fatal("GameFeatureSubsystem::At index is out of range");
    }

    const GameFeatureRecord& record = *records_[index];
    GameFeatureInfo info;
    info.name = record.name.View();
    info.state = record.state;
    info.wanted = record.wanted;
    info.target = HigherState(record.goal, record.wanted);
    info.waiting = record.step != GameFeatureStep::None;
    info.lastError = record.lastError.View();
    return info;
}

Result<void> GameFeatureMachine::Describe(StringBuilderBase& out) const noexcept {
    for (usize index = 0; index < records_.Size(); ++index) {
        const GameFeatureInfo info = At(index);
        const GameFeatureRecord& record = *records_[index];
        if (auto written = out.TryAppendFormat("{}: {} (target {})", info.name,
                                               GameFeatureStateName(info.state),
                                               GameFeatureStateName(info.target));
            !written) {
            return written;
        }

        for (usize at = 0; at < record.dependencies.Size(); ++at) {
            if (auto written = out.TryAppendFormat("{}{}", at == 0 ? "; needs " : ", ",
                                                   records_[record.dependencies[at]]->name.View());
                !written) {
                return written;
            }
        }

        if (record.step == GameFeatureStep::WaitingForHolds) {
            if (auto written = out.TryAppend("; kept on by: "); !written) {
                return written;
            }

            if (auto written = record.holds->Describe(out); !written) {
                return written;
            }
        } else if (record.step != GameFeatureStep::None) {
            if (auto written = out.TryAppend("; loading assets"); !written) {
                return written;
            }
        }

        if (!info.lastError.IsEmpty()) {
            if (auto written = out.TryAppendFormat("; last error: {}", info.lastError); !written) {
                return written;
            }
        }

        if (auto written = out.TryAppend("\n"); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
