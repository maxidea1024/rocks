#include "../AiLog.h"
#include "../AiVariables.h"
#include "Script/EnvQueryScriptContextRuntime.h"
#include "Script/EnvQueryScriptGeneratorRuntime.h"
#include "Script/EnvQueryScriptInstance.h"

#include <Ai/AiSettings.h>
#include <Ai/AiSystemSwitch.h>
#include <Ai/Eqs/Contexts/EnvQueryContextRegistry.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EnvQueryRecord.h>
#include <Ai/Eqs/Script/EnvQueryScriptGenerator.generated.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>
#include <World/WorldTypes.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::EnvQueryManager)

// World의 EQS 질의 관리자다(UE UEnvQueryManager — Docs/Design/AiRuntime 11.9절).
namespace rocks {

namespace {

// 초 → 밀리초다(로그).
constexpr double EqsLogMillisecondsPerSecond = 1000.0;

} // namespace

EnvQueryManager::EnvQueryManager(Allocator& allocator) noexcept
    : allocator_(allocator), timeSource_(&EnvQueryMonotonicSeconds), running_(allocator),
      external_(allocator), templates_(allocator), contexts_(allocator),
      scriptGenerators_(allocator), records_(allocator) {
}

EnvQueryManager::~EnvQueryManager() noexcept = default;

WorldSubsystemType EnvQueryManager::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<EnvQueryManager>();
    type.name = "EnvQueryManager";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<EnvQueryManager>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    // AiSystem과 같은 World에 있다. 편집 World에서는 Tick하지 않는다(Docs/Design/AiRuntime 16.1절).
    type.shouldCreate = &WorldSubsystemWithPreview;
    return type;
}

Result<void> EnvQueryManager::Initialize(World& world) noexcept {
    world_ = &world;
    // 설정(11.9절): 설정 문맥이 없으면 기본 상수다.
    if (const AiSettings* settings = AiSettings::Find(world)) {
        config_.maxAllowedTestingTime = settings->eqsMaxAllowedTestingTime;
        config_.testQueriesUsingBreadth = settings->eqsTestQueriesUsingBreadth;
        config_.queryCountWarningThreshold = settings->eqsQueryCountWarningThreshold;
        config_.queryCountWarningInterval = settings->eqsQueryCountWarningInterval;
        config_.executionTimeWarningSeconds = settings->eqsExecutionTimeWarningSeconds;
        config_.handlingResultTimeWarningSeconds = settings->eqsHandlingResultTimeWarningSeconds;
        config_.generationTimeWarningSeconds = settings->eqsGenerationTimeWarningSeconds;
        config_.allowControllersAsEqsQuerier = settings->allowControllersAsEqsQuerier;
    }

    return Result<void>::Success();
}

void EnvQueryManager::Deinitialize(World& world) noexcept {
    (void)world;
    shuttingDown_ = true;
    // 목록을 옮겨 비운 뒤 delegate를 부른다(UE OnWorldCleanup — delegate 안 변경과 섞이지 않는다).
    Array<RunningQuery> remaining = Move(running_);
    running_ = Array<RunningQuery>(allocator_);
    for (RunningQuery& query : remaining) {
        if (query.instance && !query.instance->IsFinished()) {
            query.instance->MarkAsFailed();
            const SharedPtr<EnvQueryResult> result(query.instance);
            query.finished.ExecuteIfBound(result);
        }
    }

    external_.Clear();
    ClearTemplateCache();
    const auto contexts = Move(contexts_);
    contexts_.Clear();
}

// --- 실행 ---

SharedPtr<EnvQueryInstance> EnvQueryManager::PrepareQueryInstance(const EnvQueryRequest& request,
                                                                  EnvQueryRunMode mode) noexcept {
    if (world_ == nullptr || shuttingDown_) {
        Log::Error(LogEqs, "EQS manager is not running; the query is not started");
        return {};
    }

    if (!IsAiSystemEnabled(*world_)) {
        // 맵이 고른 상태다. 되풀이해 내는 쪽이 있어도 World마다 한 번만 알린다.
        if (!disabledLogged_) {
            disabledLogged_ = true;
            Log::Info(LogEqs, "Environment queries are not run: the AI system is disabled in World "
                              "Settings");
        }

        return {};
    }

    if (!request.Query()) {
        String owner(allocator_);
        (void)world_->Objects().GetName(world_->Access(), request.Owner(), owner);
        Log::Warning(LogEqs,
                     "Error creating query instance for QueryTemplate: NONE - Owner: {Owner}",
                     owner.View());
        return {};
    }

    auto made = SharedPtr<EnvQueryInstance>::TryMake(allocator_, allocator_, request.Query(), mode,
                                                     *world_, this, timeSource_);
    if (!made) {
        Log::Warning(LogEqs, "Error creating query instance for QueryTemplate: {Query}: {Error}",
                     request.Query()->Name(), ErrorCodeName(made.Error()));
        return {};
    }

    EnvQueryInstance& instance = *made.Value();
    instance.owner = request.Owner();
    for (const EnvQueryRequest::NamedParam& param : request.Params()) {
        if (auto set = instance.SetNamedParam(param.name, param.value); !set) {
            Log::Warning(LogEqs,
                         "Error creating query instance for QueryTemplate: {Query}: {Error}",
                         request.Query()->Name(), ErrorCodeName(set.Error()));
            return {};
        }
    }

    instance.queryId = nextQueryId_;
    nextQueryId_ = NextEnvQueryId(nextQueryId_);
    return made.Value();
}

int32 EnvQueryManager::RunQuery(const EnvQueryRequest& request, EnvQueryRunMode mode,
                                EnvQueryFinishedDelegate finished) noexcept {
    const SharedPtr<EnvQueryInstance> instance = PrepareQueryInstance(request, mode);
    return RunQuery(instance, Move(finished));
}

int32 EnvQueryManager::RunQuery(const SharedPtr<EnvQueryInstance>& instance,
                                EnvQueryFinishedDelegate finished) noexcept {
    if (!instance) {
        return EnvQueryInvalidId;
    }

    if (shuttingDown_) {
        Log::Error(LogEqs, "EQS manager is not running; the query is not started");
        return EnvQueryInvalidId;
    }

    if (auto pushed = running_.TryPushBack(RunningQuery{instance, Move(finished)}); !pushed) {
        Log::Error(LogEqs, "Query [{Query}] can't be queued: {Error}", instance->QueryName(),
                   ErrorCodeName(pushed.Error()));
        return EnvQueryInvalidId;
    }

    return instance->queryId;
}

SharedPtr<EnvQueryResult> EnvQueryManager::RunInstantQuery(const EnvQueryRequest& request,
                                                           EnvQueryRunMode mode) noexcept {
    const SharedPtr<EnvQueryInstance> instance = PrepareQueryInstance(request, mode);
    if (!instance) {
        return {};
    }

    RunInstantQuery(instance);
    return SharedPtr<EnvQueryResult>(instance);
}

void EnvQueryManager::RunInstantQuery(const SharedPtr<EnvQueryInstance>& instance) noexcept {
    if (!instance) {
        Log::Error(LogEqs, "RunInstantQuery called without a query instance");
        return;
    }

    if (auto registered = RegisterExternalQuery(instance); !registered) {
        Log::Warning(LogEqs, "Query [{Query}] runs without data provider access: {Error}",
                     instance->QueryName(), ErrorCodeName(registered.Error()));
    }

    while (!instance->IsFinished()) {
        instance->ExecuteOneStep(EnvQueryUnlimitedStepTime);
    }

    StoreRecord(*instance);
    UnregisterExternalQuery(instance);
}

bool EnvQueryManager::AbortQuery(int32 queryId) noexcept {
    for (usize index = 0; index < running_.Size(); ++index) {
        const SharedPtr<EnvQueryInstance> instance = running_[index].instance;
        if (instance && instance->queryId == queryId && !instance->IsFinished()) {
            instance->MarkAsAborted();
            // delegate가 목록을 늘릴 수 있으므로 꺼내서 부른다. 빼기는 다음 Tick이다(UE).
            EnvQueryFinishedDelegate finished = Move(running_[index].finished);
            ++abortedSinceLastUpdate_;
            finished.ExecuteIfBound(SharedPtr<EnvQueryResult>(instance));
            return true;
        }
    }

    return false;
}

void EnvQueryManager::RemoveAllQueriesByQuerier(ObjectHandle querier,
                                                bool executeFinishDelegate) noexcept {
    for (usize index = running_.Size(); index-- > 0;) {
        const SharedPtr<EnvQueryInstance> instance = running_[index].instance;
        if (!instance || instance->IsFinished()) {
            continue;
        }

        const bool ownerLost = instance->owner.IsNull() || world_ == nullptr ||
                               !world_->Resolve<Object>(instance->owner) ||
                               world_->IsPendingDestroy(instance->owner);
        if (!ownerLost && !(instance->owner == querier)) {
            continue;
        }

        instance->MarkAsAborted();
        ++abortedSinceLastUpdate_;
        EnvQueryFinishedDelegate finished = Move(running_[index].finished);
        if (executeFinishDelegate) {
            finished.ExecuteIfBound(SharedPtr<EnvQueryResult>(instance));
        }
    }
}

EnvQueryInstance* EnvQueryManager::FindQuery(int32 queryId) const noexcept {
    if (queryId == EnvQueryInvalidId) {
        return nullptr;
    }

    for (const SharedPtr<EnvQueryInstance>& instance : external_) {
        if (instance && instance->queryId == queryId) {
            return instance.Get();
        }
    }

    for (usize index = running_.Size(); index-- > 0;) {
        const SharedPtr<EnvQueryInstance>& instance = running_[index].instance;
        if (instance && instance->queryId == queryId) {
            return instance.Get();
        }
    }

    return nullptr;
}

EnvQueryParamValue EnvQueryManager::FindNamedParam(int32 queryId, Name name) const noexcept {
    const EnvQueryInstance* instance = FindQuery(queryId);
    if (instance == nullptr) {
        return EnvQueryParamValue();
    }

    const Optional<EnvQueryParamValue> found = instance->FindNamedParam(name);
    return found.HasValue() ? found.Value() : EnvQueryParamValue();
}

Result<void>
EnvQueryManager::RegisterExternalQuery(const SharedPtr<EnvQueryInstance>& instance) noexcept {
    if (!instance) {
        return Result<void>::Success();
    }

    return external_.TryPushBack(instance);
}

void EnvQueryManager::UnregisterExternalQuery(
    const SharedPtr<EnvQueryInstance>& instance) noexcept {
    for (usize index = 0; index < external_.Size(); ++index) {
        if (external_[index].Get() == instance.Get()) {
            (void)external_.TryRemoveAt(index);
            return;
        }
    }
}

// --- template·context ---

Result<SharedPtr<const EnvQueryTemplate>>
EnvQueryManager::AcquireTemplate(ObjectRegistry& assets, const ObjectAccessContext& access,
                                 ObjectHandle query) noexcept {
    for (const CachedTemplate& cached : templates_) {
        if (cached.assets == &assets && cached.asset == query) {
            return Result<SharedPtr<const EnvQueryTemplate>>::Success(cached.query);
        }
    }

    auto built = BuildEnvQueryTemplate(assets, access, query, allocator_);
    if (!built) {
        return built;
    }

    if (auto cached = templates_.TryPushBack(CachedTemplate{&assets, query, built.Value()});
        !cached) {
        Log::Warning(LogEqs, "Query [{Query}] template is not cached: {Error}",
                     built.Value()->Name(), ErrorCodeName(cached.Error()));
    }

    return built;
}

Result<const EnvQueryRuntimeContext*> EnvQueryManager::LocalContext(const Guid& context) noexcept {
    using Found = Result<const EnvQueryRuntimeContext*>;
    if (shuttingDown_) {
        return Found::Failure(ErrorCode::ShuttingDown);
    }

    for (const LocalContextEntry& entry : contexts_) {
        if (entry.type == context) {
            return Found::Success(entry.context.Get());
        }
    }

    if (world_ == nullptr) {
        return Found::Failure(ErrorCode::NotReady);
    }

    const EnvQueryContextFactory factory = FindEnvQueryContext(context);
    auto made = factory != nullptr
                    ? factory(allocator_)
                    : EnvQueryScriptContextRuntime::Make(*world_, allocator_, context);
    if (!made) {
        return Found::Failure(made.Error());
    }

    if (!made.Value()) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    const EnvQueryRuntimeContext* created = made.Value().Get();
    if (auto pushed = contexts_.TryPushBack(LocalContextEntry{context, Move(made.Value())});
        !pushed) {
        return Found::Failure(pushed.Error());
    }

    return Found::Success(created);
}

void EnvQueryManager::ClearTemplateCache() noexcept {
    // 스크립트 객체의 끝내기는 스크립트를 부를 수 있다 — 목록에서 뺀 뒤에 없앤다.
    const Array<ScriptGeneratorEntry> removed = Move(scriptGenerators_);
    scriptGenerators_.Clear();
    records_.Clear();
    templates_.Clear();
}

void EnvQueryManager::RemoveExpiredScriptGenerators() noexcept {
    usize index = 0;
    while (index < scriptGenerators_.Size()) {
        if (!scriptGenerators_[index].owner.IsExpired()) {
            ++index;
            continue;
        }

        // 없애는 동안 목록이 바뀔 수 있으므로 처음부터 다시 본다.
        const ScriptGeneratorEntry removed = Move(scriptGenerators_[index]);
        static_cast<void>(scriptGenerators_.TryRemoveAt(index));
        index = 0;
    }
}

Result<EnvQueryScriptInstance*>
EnvQueryManager::ScriptGenerator(const EnvQueryInstance& query,
                                 const EnvQueryScriptGeneratorRuntime& generator) noexcept {
    using Found = Result<EnvQueryScriptInstance*>;
    if (shuttingDown_ || world_ == nullptr) {
        return Found::Failure(ErrorCode::ShuttingDown);
    }

    for (const ScriptGeneratorEntry& entry : scriptGenerators_) {
        if (entry.generator == &generator && !entry.owner.IsExpired()) {
            return Found::Success(entry.instance.Get());
        }
    }

    RemoveExpiredScriptGenerators();
    auto made = EnvQueryScriptInstance::Make(*world_, allocator_, generator.ScriptClass(),
                                             TypeIdOf<EnvQueryScriptGenerator>(),
                                             &generator.ScriptValues(), generator.NodeName());
    if (!made) {
        return Found::Failure(made.Error());
    }

    EnvQueryScriptInstance* const created = made.Value().Get();
    if (auto added = scriptGenerators_.TryPushBack(
            ScriptGeneratorEntry{query.template_, &generator, Move(made.Value())});
        !added) {
        return Found::Failure(added.Error());
    }

    return Found::Success(created);
}

// --- 기록 ---

bool EnvQueryManager::RecordsQueries() const noexcept {
    return ai_variables::RecordedQueriesVar.GetOrDefault() > 0;
}

Result<void>
EnvQueryManager::RecordsOf(ObjectHandle owner,
                           Array<SharedPtr<const EnvQueryRecord>>& out) const noexcept {
    const usize before = out.Size();
    for (usize index = records_.Size(); index-- > 0;) {
        if (!(records_[index]->owner == owner)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(records_[index]); !pushed) {
            (void)out.TryResize(before);
            return pushed;
        }
    }

    return Result<void>::Success();
}

void EnvQueryManager::StoreRecord(EnvQueryInstance& instance) noexcept {
    const SharedPtr<const EnvQueryRecord> record = Move(instance.record_);
    if (!record || instance.storageFailed_) {
        return;
    }

    const EnvQueryRecord::Key key = record->QueryKey();
    for (usize index = 0; index < records_.Size(); ++index) {
        if (records_[index]->QueryKey() == key) {
            (void)records_.TryRemoveAt(index);
            break;
        }
    }

    if (auto stored = records_.TryPushBack(record); !stored) {
        instance.StopRecording(stored.Error());
        return;
    }

    recordsChanged_ = true;
    TrimRecords();
}

void EnvQueryManager::RemoveOrphanRecords() noexcept {
    if (!recordsChanged_) {
        return;
    }

    recordsChanged_ = false;
    usize kept = 0;
    for (usize index = 0; index < records_.Size(); ++index) {
        if (!world_->Resolve<Object>(records_[index]->owner)) {
            continue;
        }

        if (kept != index) {
            records_[kept] = Move(records_[index]);
        }

        ++kept;
    }

    (void)records_.TryRemoveAt(kept, records_.Size() - kept);
}

void EnvQueryManager::TrimRecords() noexcept {
    const auto limit = static_cast<usize>(ai_variables::RecordedQueriesVar.GetOrDefault());
    if (records_.Size() > limit) {
        (void)records_.TryRemoveAt(0, records_.Size() - limit);
    }
}

// --- 설정 ---

void EnvQueryManager::Configure(const EnvQueryManagerConfig& config) noexcept {
    Log::Info(LogEqs,
              "Applying new EnvQueryManagerConfig: MaxAllowedTestingTime={Time} "
              "TestQueriesUsingBreadth={Breadth} QueryCountWarningThreshold={Threshold} "
              "QueryCountWarningInterval={Interval}",
              config.maxAllowedTestingTime, config.testQueriesUsingBreadth,
              config.queryCountWarningThreshold, config.queryCountWarningInterval);
    config_ = config;
}

void EnvQueryManager::SetTimeSource(EnvQueryTimeSource source) noexcept {
    timeSource_ = source != nullptr ? source : &EnvQueryMonotonicSeconds;
}

void EnvQueryManager::SetAllowTimeSlicing(bool allow) noexcept {
    allowTimeSlicing_ = allow;
    Log::Info(LogEqs, "Set allow time slicing to {Allow}.", allow);
}

// --- Tick ---

void EnvQueryManager::OnTick(World& world, const TickContext& context) noexcept {
    (void)world;
    (void)context;
    Tick();
}

void EnvQueryManager::FinishQuery(usize index, double& handlingSeconds) noexcept {
    const SharedPtr<EnvQueryInstance> instance = running_[index].instance;
    const double handlingStart = timeSource_();
    // delegate가 목록을 늘릴 수 있으므로 꺼내서 부른다.
    EnvQueryFinishedDelegate finished = Move(running_[index].finished);
    finished.ExecuteIfBound(SharedPtr<EnvQueryResult>(instance));
    handlingSeconds = timeSource_() - handlingStart;
    if (handlingSeconds > config_.handlingResultTimeWarningSeconds) {
        Log::Warning(LogEqs,
                     "FinishDelegate for EQS query {Query} took {Seconds} seconds and is over "
                     "handling time limit warning of {Limit}.",
                     instance->QueryName(), handlingSeconds,
                     config_.handlingResultTimeWarningSeconds);
    }
}

void EnvQueryManager::Tick() noexcept {
    CheckQueryCount();
    TrimRecords();
    RemoveOrphanRecords();
    double timeLeft = config_.maxAllowedTestingTime;
    int32 finishedDuringUpdate = 0;
    // 시작 때 수만큼만 돈다 — delegate가 더한 질의는 다음 Tick부터다(UE).
    const auto runningCount = static_cast<int32>(running_.Size());
    int32 index = 0;
    while (timeLeft > 0.0 && index < runningCount &&
           finishedDuringUpdate + abortedSinceLastUpdate_ < runningCount) {
        const double stepStart = timeSource_();
        double handlingSeconds = 0.0;
        const SharedPtr<EnvQueryInstance> instance = running_[static_cast<usize>(index)].instance;
        if (!instance || instance->IsFinished()) {
            ++index;
        } else {
            instance->ExecuteOneStep(timeLeft);
            if (instance->IsFinished()) {
                if (instance->TotalExecutionTime() > config_.executionTimeWarningSeconds) {
                    String description(allocator_);
                    (void)instance->AppendExecutionTimeDescription(description);
                    Log::Warning(LogEqs,
                                 "Query {Query} has finished in {Milliseconds} ms, exceeding the "
                                 "configured limit of {Limit} ms. Execution details: {Details}",
                                 instance->QueryName(),
                                 instance->TotalExecutionTime() * EqsLogMillisecondsPerSecond,
                                 config_.executionTimeWarningSeconds * EqsLogMillisecondsPerSecond,
                                 description.View());
                    instance->hasLoggedTimeLimitWarning_ = true;
                }

                StoreRecord(*instance);
                FinishQuery(static_cast<usize>(index), handlingSeconds);
                ++finishedDuringUpdate;
                ++index;
            } else if (config_.testQueriesUsingBreadth) {
                ++index;
            }

            if (instance->TotalExecutionTime() > config_.executionTimeWarningSeconds &&
                !instance->hasLoggedTimeLimitWarning_) {
                String description(allocator_);
                (void)instance->AppendExecutionTimeDescription(description);
                Log::Warning(LogEqs,
                             "Query {Query} has taken {Milliseconds} ms so far, exceeding the "
                             "configured limit of {Limit} ms. Execution details: {Details}",
                             instance->QueryName(),
                             instance->TotalExecutionTime() * EqsLogMillisecondsPerSecond,
                             config_.executionTimeWarningSeconds * EqsLogMillisecondsPerSecond,
                             description.View());
                instance->hasLoggedTimeLimitWarning_ = true;
            }
        }

        // breadth면 끝에서 처음으로 되감는다(UE).
        if (config_.testQueriesUsingBreadth && index == runningCount) {
            index = 0;
        }

        // 결과 처리 시간은 EQS 일이 아니므로 시간 조각에서 뺀다(UE).
        if (allowTimeSlicing_) {
            timeLeft -= (timeSource_() - stepStart) - handlingSeconds;
        }
    }

    // 끝난 질의를 순서를 지켜 뺀다(이번 Tick에 끝난 것과 지난 Tick 뒤 중단된 것).
    if (finishedDuringUpdate + abortedSinceLastUpdate_ > 0) {
        for (usize at = running_.Size(); at-- > 0;) {
            const SharedPtr<EnvQueryInstance>& instance = running_[at].instance;
            if (!instance || instance->IsFinished()) {
                (void)running_.TryRemoveAt(at);
            }
        }
    }

    abortedSinceLastUpdate_ = 0;
}

void EnvQueryManager::CheckQueryCount() noexcept {
    if (config_.queryCountWarningThreshold <= 0 ||
        running_.Size() < static_cast<usize>(config_.queryCountWarningThreshold)) {
        return;
    }

    const double now = timeSource_();
    if (lastQueryCountWarningTime_ < 0.0 ||
        lastQueryCountWarningTime_ + config_.queryCountWarningInterval < now) {
        LogQueryInfo(true);
        lastQueryCountWarningTime_ = now;
    }
}

void EnvQueryManager::LogQueryInfo(bool thresholdWarning) const noexcept {
    if (thresholdWarning) {
        Log::Warning(LogEqs,
                     "The number of EQS queries ({Count}) has reached the warning threshold "
                     "({Threshold}).  Logging queries.",
                     running_.Size(), config_.queryCountWarningThreshold);
    } else {
        Log::Warning(LogEqs, "The number of EQS queries is ({Count}).  Logging queries.",
                     running_.Size());
    }

    for (const RunningQuery& query : running_) {
        if (!query.instance) {
            Log::Warning(LogEqs, "Invalid query found in list!");
            continue;
        }

        String owner(allocator_);
        if (world_ == nullptr || query.instance->owner.IsNull() ||
            !world_->Objects().GetName(world_->Access(), query.instance->owner, owner)) {
            (void)owner.TryAssign("Invalid");
        }

        String description(allocator_);
        (void)query.instance->AppendExecutionTimeDescription(description);
        Log::Warning(LogEqs, "Query: {Query} - Owner: {Owner} - {Details}",
                     query.instance->QueryName(), owner.View(), description.View());
    }
}

void EnvQueryManager::PrintActiveQueryInfo() const noexcept {
    LogQueryInfo(false);
}

} // namespace rocks
