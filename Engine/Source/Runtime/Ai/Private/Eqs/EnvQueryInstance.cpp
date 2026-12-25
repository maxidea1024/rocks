#include "../AiLog.h"
#include "EnvQueryDescription.h"

#include <Ai/AiEqsDefaults.h>
#include <Ai/AiSystem.h>
#include <Ai/AiTypes.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EnvQueryRecord.h>
#include <Ai/Eqs/EnvQueryRuntimeTest.h>
#include <Ai/Eqs/Contexts/EnvQueryContextItem.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextItem.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActorBase.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// 질의 하나의 실행이다(UE FEnvQueryInstance — Docs/Design/AiRuntime 11.8절).
namespace rocks {

namespace {

// 나노초 → 초다.
constexpr double EqsNanosecondsPerSecond = 1.0e9;
// RandomBest 고르기의 점수 범위 비율이다(UE 0.95·0.75).
constexpr float EqsRandomBest5PctRange = 0.95f;
constexpr float EqsRandomBest25PctRange = 0.75f;
// 실행 시간 설명의 글자 수 상한이다.
constexpr usize EqsTimeDescriptionBytes = 64;
// 초 → 밀리초다.
constexpr double EqsMillisecondsPerSecond = 1000.0;

} // namespace

double EnvQueryMonotonicSeconds() noexcept {
    return static_cast<double>(platform::MonotonicNanoseconds()) / EqsNanosecondsPerSecond;
}

EnvQueryInstance::EnvQueryInstance(Allocator& allocator, SharedPtr<const EnvQueryTemplate> query,
                                   EnvQueryRunMode mode, World& world, EnvQueryManager* manager,
                                   EnvQueryTimeSource timeSource) noexcept
    : EnvQueryResult(allocator), template_(Move(query)), world_(&world), manager_(manager),
      timeSource_(timeSource != nullptr ? timeSource : &EnvQueryMonotonicSeconds), mode_(mode),
      namedParams_(allocator), warnedMissingParams_(allocator), contextCache_(allocator),
      preparingContexts_(allocator), testResults_(allocator),
      recording_(manager != nullptr && manager->RecordsQueries()), weightedScores_(allocator),
      failures_(allocator) {
    startTime_ = timeSource_();
}

EnvQueryInstance::~EnvQueryInstance() noexcept = default;

// --- 매개변수 ---

Result<void> EnvQueryInstance::SetNamedParam(Name name, EnvQueryParamValue value) noexcept {
    for (NamedParam& param : namedParams_) {
        if (param.name == name) {
            param.value = value;
            return Result<void>::Success();
        }
    }

    return namedParams_.TryPushBack(NamedParam{name, value});
}

Optional<EnvQueryParamValue> EnvQueryInstance::FindNamedParam(Name name) const noexcept {
    for (const NamedParam& param : namedParams_) {
        if (param.name == name) {
            return Optional<EnvQueryParamValue>(param.value);
        }
    }

    return {};
}

bool EnvQueryInstance::MarkMissingParamWarned(Name name) noexcept {
    if (warnedMissingParams_.Contains(name)) {
        return false;
    }

    // 기억하지 못해도(할당 실패) 경고는 낸다 — 다음에 다시 낼 뿐이다.
    (void)warnedMissingParams_.TryPushBack(name);
    return true;
}

// --- item 자료 ---

const EnvQueryRuntimeTest& EnvQueryInstance::OptionTest(int32 testIndex) const noexcept {
    const EnvQueryTemplate::Option& option = CurrentOption();
    return *option.tests[option.Order(mode_)[static_cast<usize>(testIndex)]];
}

void EnvQueryInstance::FailStorage(ErrorCode error) noexcept {
    if (!storageFailed_) {
        Log::Error(LogEqs, "Query {Query} failed to store items: {Error}", QueryName(),
                   ErrorCodeName(error));
    }

    storageFailed_ = true;
    MarkAsFailed();
}

bool EnvQueryInstance::ReserveItemData(usize additionalItems) noexcept {
    if (storageFailed_) {
        return false;
    }

    auto raw = rawData.TryReserve(rawData.Size() + additionalItems * valueSize_);
    if (raw) {
        raw = items.TryReserve(items.Size() + additionalItems);
    }

    if (!raw) {
        FailStorage(raw.Error());
        return false;
    }

    return true;
}

uint8* EnvQueryInstance::AddItemSlot(const EnvQueryItemType& type) noexcept {
    // 값은 질의 값 칸에 맞아야 한다(UE check — 계약 위반).
    if (type.ValueSize() == 0 || type.ValueSize() > valueSize_) {
        platform::Fatal("EnvQueryInstance::AddItemData value does not fit the query item size");
    }

    if (storageFailed_) {
        return nullptr;
    }

    const usize offset = rawData.Size();
    if (offset + valueSize_ > static_cast<usize>(NumericLimits<int32>::Max())) {
        FailStorage(ErrorCode::CapacityExceeded);
        return nullptr;
    }

    auto sized = rawData.TryResize(offset + valueSize_);
    if (sized) {
        sized = items.TryPushBack(EnvQueryItem(static_cast<int32>(offset)));
    }

    if (!sized) {
        FailStorage(sized.Error());
        return nullptr;
    }

    return rawData.Data() + offset;
}

float& EnvQueryInstance::TestResult(usize index, usize test) noexcept {
    const usize tests = CurrentOption().Order(mode_).Size();
    return testResults_[index * tests + test];
}

float EnvQueryInstance::ItemTestResult(usize index, usize test) const noexcept {
    if (optionIndex < 0 || static_cast<usize>(optionIndex) >= template_->Options().Size()) {
        return 0.0f;
    }

    const usize tests = CurrentOption().Order(mode_).Size();
    const usize at = index * tests + test;
    return test < tests && at < testResults_.Size() ? testResults_[at] : 0.0f;
}

// --- 실행 ---

void EnvQueryInstance::ExecuteOneStep(double timeLimit) noexcept {
    if (owner.IsNull() || !world_->Resolve<Object>(owner) || world_->IsPendingDestroy(owner)) {
        MarkAsOwnerLost();
        return;
    }

    if (IsFinished()) {
        Log::Error(LogEqs, "Query [{Query}] stepped after it finished", QueryName());
        return;
    }

    const Span<const EnvQueryTemplate::Option> options = template_->Options();
    if (optionIndex < 0 || static_cast<usize>(optionIndex) >= options.Size()) {
        numValidItems_ = 0;
        FinalizeQuery();
        return;
    }

    const EnvQueryTemplate::Option& option = options[static_cast<usize>(optionIndex)];
    const int32 testCount = static_cast<int32>(option.Order(mode_).Size());
    const double stepStart = Now();
    testsRun_ = static_cast<usize>(currentTest_ + 1);
    if (recordsSteps_) {
        record_.Reset();
    }

    const bool doingLastTest = currentTest_ >= testCount - 1;
    bool stepDone = true;
    currentStepTimeLimit_ = timeLimit;
    if (currentTest_ < 0) {
        rawData.Clear();
        items.Clear();
        itemType = option.generator->ItemType();
        passOnSingleResult_ = false;
        valueSize_ = itemType->ValueSize();
        const double generationStart = Now();
        option.generator->GenerateItems(*this);
        const double generationSeconds = Now() - generationStart;
        const double warningSeconds = manager_ != nullptr
                                          ? manager_->Config().generationTimeWarningSeconds
                                          : AiEqsDefaults::GenerationTimeWarningSeconds;
        if (generationSeconds >= warningSeconds) {
            Log::Warning(LogEqs,
                         "Query {Query} is over generation time warning. {Seconds} second (limit "
                         "is {Limit} second)",
                         QueryName(), generationSeconds, warningSeconds);
        }

        if (!storageFailed_) {
            FinalizeGeneration();
        }
    } else if (currentTest_ < testCount) {
        const EnvQueryRuntimeTest& test = OptionTest(currentTest_);
        // item 생성기가 점수 매기기를 바꾸는 표지다(UE bPassOnSingleResult).
        passOnSingleResult_ = doingLastTest && mode_ == EnvQueryRunMode::SingleResult &&
                              test.CanRunAsFinalCondition();
        if (passOnSingleResult_ && currentTestStartingItem_ == 0) {
            // 앞에서 점수를 매겼으면 마지막 거름 전에 정렬한다(UE).
            for (int32 earlier = 0; earlier < testCount - 1; ++earlier) {
                if (OptionTest(earlier).Purpose() != EnvTestPurpose::Filter) {
                    SortScores();
                    break;
                }
            }
        }

        const int32 alreadyProcessed = currentTestStartingItem_;
        test.RunTest(*this);
        // 처리한 item이 없어도 끝이다(UE — 시간이 item 하나에도 못 미치면 남은 item을 건너뛴다).
        stepDone = currentTestStartingItem_ >= static_cast<int32>(items.Size()) ||
                   foundSingleResult_ || alreadyProcessed == currentTestStartingItem_;
        if (stepDone && !IsFinished()) {
            FinalizeTest();
        }
    } else {
        Log::Warning(LogEqs,
                     "Query [{Query}] is trying to execute non existing test! [option:{Option} "
                     "test:{Test}]",
                     QueryName(), optionIndex, currentTest_);
    }

    totalExecutionTime_ += Now() - stepStart;
    if (stepDone) {
        ++currentTest_;
        currentTestStartingItem_ = 0;
    }

    if (!IsFinished() && (currentTest_ == testCount || numValidItems_ <= 0)) {
        if (numValidItems_ > 0) {
            FinalizeQuery();
        } else if (static_cast<usize>(optionIndex) + 1 >= options.Size()) {
            FinalizeQuery();
        } else {
            // 다음 option이 item을 지우기 전에 남긴다.
            CaptureStepRecord();
            ++optionIndex;
            currentTest_ = -1;
        }
    } else if (!IsFinished() && stepDone) {
        CaptureStepRecord();
    }
}

void EnvQueryInstance::FinalizeGeneration() noexcept {
    const usize tests = CurrentOption().Order(mode_).Size();
    numValidItems_ = static_cast<int32>(items.Size());
    foundSingleResult_ = false;
    testResults_.Clear();
    if (auto sized = testResults_.TryResize(items.Size() * tests); !sized) {
        FailStorage(sized.Error());
        return;
    }

    for (float& value : testResults_) {
        value = 0.0f;
    }

    if (!recording_) {
        return;
    }

    weightedScores_.Clear();
    failures_.Clear();
    auto recorded = weightedScores_.TryResize(testResults_.Size());
    if (recorded) {
        recorded = failures_.TryResize(items.Size());
    }

    if (!recorded) {
        StopRecording(recorded.Error());
        return;
    }

    for (float& score : weightedScores_) {
        score = 0.0f;
    }
}

void EnvQueryInstance::FinalizeTest() noexcept {
    // 마지막 거름 탐색이 아니면 보통 정규화다(UE FinalizeTest).
    if (!IsInSingleItemFinalSearch()) {
        OptionTest(currentTest_).NormalizeItemScores(*this);
    }
}

void EnvQueryInstance::FinalizeQuery() noexcept {
    if (numValidItems_ <= 0) {
        CaptureRecord(0);
        items.Clear();
        MarkAsFailed();
        return;
    }

    const EnvQueryResultNormalization normalization = CurrentOption().generator->Normalization();
    if (mode_ == EnvQueryRunMode::SingleResult) {
        // 마지막 시험이 순수 조건이 아니었으면 정렬하고 가장 좋은 것을 고른다(UE).
        if (!foundSingleResult_ && !passOnSingleResult_) {
            SortScores();
            if (normalization == EnvQueryResultNormalization::Normalized) {
                NormalizeScores();
            }

            PickSingleItem(0);
        } else if (!foundSingleResult_) {
            // 시간이 모자라 마지막 거름이 끝까지 보지 못했다. 결과는 있는 그대로 돌려준다(UE).
            CaptureRecord(0);
        }
    } else if (mode_ == EnvQueryRunMode::RandomBest5Pct ||
               mode_ == EnvQueryRunMode::RandomBest25Pct) {
        SortScores();
        if (normalization == EnvQueryResultNormalization::Normalized) {
            NormalizeScores();
        }

        const float range = mode_ == EnvQueryRunMode::RandomBest5Pct ? EqsRandomBest5PctRange
                                                                     : EqsRandomBest25PctRange;
        PickRandomItemOfScoreAtLeast(items[0].score * range);
    } else {
        SortScores();
        if (normalization != EnvQueryResultNormalization::Unaltered) {
            NormalizeScores();
        }

        CaptureRecord(0);
        // 버린 item을 뺀다(정렬로 유효한 것이 앞에 있다).
        (void)items.TryResize(static_cast<usize>(numValidItems_));
    }

    if (!IsFinished()) {
        MarkAsFinishedWithoutIssues();
    }
}

void EnvQueryInstance::NormalizeScores() noexcept {
    // 정렬 뒤 앞 numValidItems_개가 유효하다(UE NormalizeScores).
    float minScore = 0.0f;
    float maxScore = -EnvQueryBigNumber;
    const usize count = static_cast<usize>(numValidItems_);
    for (usize index = 0; index < count; ++index) {
        minScore = math::Min(minScore, items[index].score);
        maxScore = math::Max(maxScore, items[index].score);
    }

    if (minScore == maxScore) {
        const float score = minScore == 0.0f ? 0.0f : 1.0f;
        for (usize index = 0; index < count; ++index) {
            items[index].score = score;
        }

        return;
    }

    const float range = maxScore - minScore;
    for (usize index = 0; index < count; ++index) {
        items[index].score = (items[index].score - minScore) / range;
    }
}

void EnvQueryInstance::SortScores() noexcept {
    // item과 시험 값을 함께 큰 것부터 정렬한다(UE TGreater — 디버거 경로처럼 세부도).
    const usize count = items.Size();
    if (count < 2) {
        return;
    }

    Array<uint32> order(rawData.GetAllocator());
    Array<EnvQueryItem> sortedItems(rawData.GetAllocator());
    Array<float> sortedResults(rawData.GetAllocator());
    const usize tests = testResults_.Size() / count;
    auto made = order.TryResize(count);
    if (made) {
        made = sortedItems.TryReserve(count);
    }

    if (made) {
        made = sortedResults.TryReserve(testResults_.Size());
    }

    if (!made) {
        FailStorage(made.Error());
        return;
    }

    for (usize index = 0; index < count; ++index) {
        order[index] = static_cast<uint32>(index);
    }

    order.Sort([this](uint32 a, uint32 b) noexcept { return items[b] < items[a]; });
    for (const uint32 index : order) {
        (void)sortedItems.TryPushBack(items[index]);
        for (usize test = 0; test < tests; ++test) {
            (void)sortedResults.TryPushBack(testResults_[index * tests + test]);
        }
    }

    items = Move(sortedItems);
    testResults_ = Move(sortedResults);
    if (!recording_) {
        return;
    }

    Array<float> sortedScores(rawData.GetAllocator());
    Array<ItemFailure> sortedFailures(rawData.GetAllocator());
    made = sortedScores.TryReserve(weightedScores_.Size());
    if (made) {
        made = sortedFailures.TryReserve(count);
    }

    if (!made) {
        StopRecording(made.Error());
        return;
    }

    for (const uint32 index : order) {
        (void)sortedFailures.TryPushBack(failures_[index]);
        for (usize test = 0; test < tests; ++test) {
            (void)sortedScores.TryPushBack(weightedScores_[index * tests + test]);
        }
    }

    weightedScores_ = Move(sortedScores);
    failures_ = Move(sortedFailures);
}

void EnvQueryInstance::PickRandomItemOfScoreAtLeast(float minScore) noexcept {
    // 점수가 범위보다 나쁜 첫 유효 item 번호가 개수다(UE — 1번부터).
    usize best = static_cast<usize>(numValidItems_);
    for (usize index = 1; index < static_cast<usize>(numValidItems_); ++index) {
        if (items[index].score < minScore) {
            best = index;
            break;
        }
    }

    auto* system = world_->GetSubsystem<AiSystem>();
    if (system == nullptr) {
        Log::Error(LogEqs, "Query [{Query}] needs AiSystem for random picks", QueryName());
        items.Clear();
        MarkAsFailed();
        return;
    }

    PickSingleItem(system->Random().NextUInt32Below(static_cast<uint32>(best)));
}

void EnvQueryInstance::PickSingleItem(usize index) noexcept {
    if (index >= items.Size()) {
        Log::Warning(LogEqs,
                     "Query [{Query}] tried to pick item {Index} as best item, but this index is "
                     "out of scope (num items: {Count}). Falling back to item 0.",
                     QueryName(), index, items.Size());
        index = 0;
    }

    CaptureRecord(index);
    // 고른 item의 점수를 그대로 쓴다(UE — 건너뛴 마지막 거름은 1이 아니다).
    const usize tests = items.IsEmpty() ? 0 : testResults_.Size() / items.Size();
    EnvQueryItem best;
    best.score = items[index].score;
    best.dataOffset = items[index].dataOffset;
    for (usize test = 0; test < tests; ++test) {
        testResults_[test] = testResults_[index * tests + test];
    }

    (void)testResults_.TryResize(tests);
    items.Clear();
    (void)items.TryPushBack(best);
    numValidItems_ = 1;
}

// --- 기록 ---

void EnvQueryInstance::NoteFailure(usize item, Optional<float> value) noexcept {
    if (item < failures_.Size()) {
        failures_[item] = ItemFailure{currentTest_, value};
    }
}

void EnvQueryInstance::NoteScore(usize item, usize test, float score) noexcept {
    const usize at = item * CurrentOption().Order(mode_).Size() + test;
    if (at < weightedScores_.Size()) {
        weightedScores_[at] = score;
    }
}

void EnvQueryInstance::StopRecording(ErrorCode error) noexcept {
    Log::Warning(LogEqs, "Query [{Query}] is not recorded for the debugger: {Error}", QueryName(),
                 ErrorCodeName(error));
    recording_ = false;
    weightedScores_.Clear();
    failures_.Clear();
}

void EnvQueryInstance::RecordSteps() noexcept {
    recording_ = true;
    recordsSteps_ = true;
}

SharedPtr<const EnvQueryRecord> EnvQueryInstance::TakeRecord() noexcept {
    return Move(record_);
}

void EnvQueryInstance::CaptureRecord(usize chosen) noexcept {
    BuildRecord(chosen, mode_ != EnvQueryRunMode::AllMatching);
}

void EnvQueryInstance::CaptureStepRecord() noexcept {
    if (recordsSteps_) {
        // 아직 고른 item이 없다.
        BuildRecord(items.Size(), false);
    }
}

void EnvQueryInstance::BuildRecord(usize chosen, bool singleResult) noexcept {
    // option이 하나도 없는 질의는 남길 것이 없다.
    if (!recording_ || storageFailed_ || optionIndex < 0 ||
        static_cast<usize>(optionIndex) >= template_->Options().Size()) {
        return;
    }

    Allocator& allocator = manager_ != nullptr ? manager_->GetAllocator() : rawData.GetAllocator();
    auto made = SharedPtr<EnvQueryRecord>::TryMake(allocator, allocator, template_);
    if (!made) {
        StopRecording(made.Error());
        return;
    }

    EnvQueryRecord& record = *made.Value();
    const usize count = items.Size();
    const usize tests = CurrentOption().Order(mode_).Size();
    auto sized = record.items.TryReserve(count);
    if (sized) {
        sized = record.values.TryReserve(count * tests);
    }

    if (sized) {
        sized = record.scores.TryReserve(count * tests);
    }

    if (sized) {
        sized = record.rawData.TryAppend(rawData.View());
    }

    if (!sized) {
        StopRecording(sized.Error());
        return;
    }

    record.owner = owner;
    record.queryId = queryId;
    record.mode = mode_;
    record.time = world_->Clock().GameTimeSeconds();
    record.option = static_cast<usize>(optionIndex);
    record.testsRun = testsRun_;
    record.singleResult = singleResult;
    record.itemType = itemType;
    const auto add = [&](usize index) noexcept {
        const EnvQueryItem& item = items[index];
        const ItemFailure& failure = failures_[index];
        (void)record.items.TryPushBack(EnvQueryRecord::Item{.dataOffset = item.dataOffset,
                                                            .score = item.score,
                                                            .failedTest = failure.test,
                                                            .failedValue = failure.value});
        for (usize test = 0; test < tests; ++test) {
            (void)record.values.TryPushBack(testResults_[index * tests + test]);
            (void)record.scores.TryPushBack(weightedScores_[index * tests + test]);
        }
    };

    if (chosen < count && items[chosen].IsValid()) {
        add(chosen);
    }

    for (usize index = 0; index < count; ++index) {
        if (index != chosen && items[index].IsValid()) {
            add(index);
        }
    }

    record.validCount = record.items.Size();
    for (usize index = 0; index < count; ++index) {
        if (!items[index].IsValid()) {
            add(index);
        }
    }

    record_ = Move(made.Value());
}

// --- context ---

bool EnvQueryInstance::IsContextPerItem(const Guid& context) noexcept {
    return context == GeneratedType<EnvQueryContextItem>::Id();
}

const EnvQueryContextData* EnvQueryInstance::CachedContextData(const Guid& context) noexcept {
    for (const CachedContext& cached : contextCache_) {
        if (cached.type == context) {
            return cached.failed ? nullptr : &cached.data;
        }
    }

    StringBuilder<> name(rawData.GetAllocator());
    if (manager_ == nullptr) {
        eqs_text::AppendTypeName(*world_, context, name);
        Log::Error(LogEqs, "Query [{Query}] can't use context {Context}: no EQS manager",
                   QueryName(), name.View());
        RememberFailedContext(context);
        return nullptr;
    }

    auto local = manager_->LocalContext(context);
    if (!local) {
        eqs_text::AppendTypeName(*world_, context, name);
        Log::Error(LogEqs, "Query [{Query}] can't use context {Context}: {Reason}", QueryName(),
                   name.View(), ErrorCodeName(local.Error()));
        RememberFailedContext(context);
        return nullptr;
    }

    // 값을 내는 동안 같은 형식을 다시 준비하면 끝없이 돈다(사용자 context 실수 — UE도 같다).
    if (preparingContexts_.Contains(context)) {
        eqs_text::AppendTypeName(*world_, context, name);
        Log::Error(LogEqs, "Query [{Query}] context {Context} prepares itself", QueryName(),
                   name.View());
        return nullptr;
    }

    if (auto marked = preparingContexts_.TryPushBack(context); !marked) {
        FailStorage(marked.Error());
        return nullptr;
    }

    // 지역 자료에 먼저 계산한 뒤 넣는다(UE 순서 — context가 안에서 다른 context를 준비해 캐시가
    // 다시 할당돼도 쓰는 자리가 옮겨지지 않는다).
    EnvQueryContextData provided(rawData.GetAllocator());
    local.Value()->ProvideContext(*this, provided);
    (void)preparingContexts_.TryPopBack();
    auto added = contextCache_.TryEmplaceBack(rawData.GetAllocator());
    if (!added) {
        FailStorage(added.Error());
        return nullptr;
    }

    CachedContext& entry = *added.Value();
    entry.type = context;
    entry.data.valueType = provided.valueType;
    entry.data.numValues = provided.numValues;
    entry.data.navigationData = provided.navigationData;
    entry.data.rawData = Move(provided.rawData);
    return &entry.data;
}

void EnvQueryInstance::RememberFailedContext(const Guid& context) noexcept {
    auto added = contextCache_.TryEmplaceBack(rawData.GetAllocator());
    if (added) {
        added.Value()->type = context;
        added.Value()->failed = true;
    }
}

bool EnvQueryInstance::PrepareContext(const Guid& context, EnvQueryContextData& out) noexcept {
    if (context == Guid{}) {
        return false;
    }

    if (!IsContextPerItem(context)) {
        const EnvQueryContextData* cached = CachedContextData(context);
        if (cached == nullptr) {
            return false;
        }

        out.valueType = cached->valueType;
        out.numValues = cached->numValues;
        out.navigationData = cached->navigationData;
        out.rawData.Clear();
        if (auto copied = out.rawData.TryAppend(cached->rawData.View()); !copied) {
            FailStorage(copied.Error());
            out.numValues = 0;
            return false;
        }
    }

    // NavigationData context는 값 없이 고르기 값만 낸다(12.3절).
    if (out.numValues == 0 && !out.navigationData.HasValue()) {
        StringBuilder<> name(rawData.GetAllocator());
        eqs_text::AppendTypeName(*world_, context, name);
        const StringView testName =
            currentTest_ >= 0 ? OptionTest(currentTest_).NodeName() : StringView("Generator");
        Log::Info(LogEqs,
                  "Query [{Query}] is missing values for context [{Context}], skipping test "
                  "{Option}:{Test} [{TestName}]",
                  QueryName(), name.View(), optionIndex, currentTest_, testName);
        return false;
    }

    return true;
}

bool EnvQueryInstance::PrepareContext(const Guid& context,
                                      Array<EnvQuerySpatialData>& out) noexcept {
    EnvQueryContextData data(rawData.GetAllocator());
    const bool prepared = PrepareContext(context, data);
    if (prepared && data.valueType != nullptr &&
        data.valueType->IsChildOf(EnvQueryItemTypeVectorBase::Get())) {
        const auto& vectors = static_cast<const EnvQueryItemTypeVectorBase&>(*data.valueType);
        const uint8* raw = data.rawData.Data();
        for (int32 index = 0; index < data.numValues; ++index) {
            const EnvQuerySpatialData spatial{vectors.ItemLocation(*world_, raw),
                                              vectors.ItemRotation(*world_, raw)};
            if (auto pushed = out.TryPushBack(spatial); !pushed) {
                FailStorage(pushed.Error());
                return false;
            }

            raw += vectors.ValueSize();
        }
    }

    return prepared;
}

bool EnvQueryInstance::PrepareContext(const Guid& context, Array<Vec3d>& out) noexcept {
    EnvQueryContextData data(rawData.GetAllocator());
    const bool prepared = PrepareContext(context, data);
    const usize before = out.Size();
    if (prepared && data.valueType != nullptr &&
        data.valueType->IsChildOf(EnvQueryItemTypeVectorBase::Get())) {
        const auto& vectors = static_cast<const EnvQueryItemTypeVectorBase&>(*data.valueType);
        const uint8* raw = data.rawData.Data();
        for (int32 index = 0; index < data.numValues; ++index) {
            const Vec3d location = vectors.ItemLocation(*world_, raw);
            if (IsValidAiLocation(location)) {
                if (auto pushed = out.TryPushBack(location); !pushed) {
                    FailStorage(pushed.Error());
                    return false;
                }
            }

            raw += vectors.ValueSize();
        }

        const usize kept = out.Size() - before;
        if (kept != static_cast<usize>(data.numValues)) {
            StringBuilder<> name(rawData.GetAllocator());
            eqs_text::AppendTypeName(*world_, context, name);
            Log::Warning(LogEqs,
                         "PrepareContext found {Count} invalid vectors from context {Context}",
                         static_cast<usize>(data.numValues) - kept, name.View());
        }
    }

    return out.Size() > before;
}

bool EnvQueryInstance::PrepareContext(const Guid& context, Array<Rotator<double>>& out) noexcept {
    EnvQueryContextData data(rawData.GetAllocator());
    const bool prepared = PrepareContext(context, data);
    const usize before = out.Size();
    if (prepared && data.valueType != nullptr &&
        data.valueType->IsChildOf(EnvQueryItemTypeVectorBase::Get())) {
        const auto& vectors = static_cast<const EnvQueryItemTypeVectorBase&>(*data.valueType);
        const uint8* raw = data.rawData.Data();
        for (int32 index = 0; index < data.numValues; ++index) {
            const Rotator<double> rotation = vectors.ItemRotation(*world_, raw);
            if (IsValidAiRotation(rotation)) {
                if (auto pushed = out.TryPushBack(rotation); !pushed) {
                    FailStorage(pushed.Error());
                    return false;
                }
            }

            raw += vectors.ValueSize();
        }

        const usize kept = out.Size() - before;
        if (kept != static_cast<usize>(data.numValues)) {
            StringBuilder<> name(rawData.GetAllocator());
            eqs_text::AppendTypeName(*world_, context, name);
            Log::Warning(LogEqs,
                         "PrepareContext found {Count} invalid rotators from context {Context}",
                         static_cast<usize>(data.numValues) - kept, name.View());
        }
    }

    return out.Size() > before;
}

bool EnvQueryInstance::PrepareContext(const Guid& context, Array<ObjectHandle>& out) noexcept {
    EnvQueryContextData data(rawData.GetAllocator());
    const bool prepared = PrepareContext(context, data);
    const usize before = out.Size();
    if (prepared && data.valueType != nullptr &&
        data.valueType->IsChildOf(EnvQueryItemTypeActorBase::Get())) {
        const auto& actors = static_cast<const EnvQueryItemTypeActorBase&>(*data.valueType);
        const uint8* raw = data.rawData.Data();
        for (int32 index = 0; index < data.numValues; ++index) {
            const ObjectHandle actor = actors.ItemActor(raw);
            if (!actor.IsNull() && world_->Resolve<Actor>(actor)) {
                if (auto pushed = out.TryPushBack(actor); !pushed) {
                    FailStorage(pushed.Error());
                    return false;
                }
            }

            raw += actors.ValueSize();
        }
    }

    return out.Size() > before;
}

Result<void> EnvQueryInstance::AppendExecutionTimeDescription(String& out) const noexcept {
    char storage[EqsTimeDescriptionBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat("Total Execution Time: {:.2f} ms",
                                              totalExecutionTime_ * EqsMillisecondsPerSecond);
        !formatted) {
        return formatted;
    }

    return out.TryAppend(text.View());
}

} // namespace rocks
