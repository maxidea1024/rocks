#pragma once

#include <Ai/DataProviders/AiDataProviderBindContext.h>
#include <Ai/Eqs/EnvQueryContextData.h>
#include <Ai/Eqs/EnvQueryParamValue.h>
#include <Ai/Eqs/EnvQueryResult.h>
#include <Ai/Eqs/EnvQuerySpatialData.h>
#include <Ai/Eqs/EnvQueryTemplate.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EnvQueryItemIterator;
class EnvQueryManager;
class EnvQueryRecord;
class EnvQueryRuntimeTest;
class World;

// 시간 원천 함수다(초 — Docs/Design/AiRuntime 11.9절, AID69). 기본은 플랫폼 단조 시계다.
using EnvQueryTimeSource = double (*)() noexcept;

// 기본 시간 원천이다(플랫폼 단조 시계의 초).
ROCKS_AI_API double EnvQueryMonotonicSeconds() noexcept;

// 질의 하나의 실행 상태다(UE FEnvQueryInstance — Docs/Design/AiRuntime 11.8절).
// 결과(EnvQueryResult)를 잇는다. EnvQueryManager가 만들고 SharedPtr로 산다(manager 목록과 완료
// delegate가 나눈다). 생성기·시험은 이 객체로 context를 준비하고 item을 더하고 반복자로 점수를
// 매긴다.
//
// 사용 예(생성기 몸):
//   Array<Vec3d> centers(query.ScratchAllocator());
//   if (!query.PrepareContext(center_, centers)) { return; }
//   for (const Vec3d& at : centers) {
//       query.AddItemData<EnvQueryItemTypePoint>(NavLocation{at, InvalidNavPolyRef});
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API EnvQueryInstance final : public EnvQueryResult {
public:
    EnvQueryInstance(Allocator& allocator, SharedPtr<const EnvQueryTemplate> query,
                     EnvQueryRunMode mode, World& world, EnvQueryManager* manager,
                     EnvQueryTimeSource timeSource) noexcept;
    ~EnvQueryInstance() noexcept;

    // 질의 이름(에셋 이름)이다.
    StringView QueryName() const noexcept {
        return template_->Name();
    }

    const EnvQueryTemplate& Template() const noexcept {
        return *template_;
    }

    EnvQueryRunMode Mode() const noexcept {
        return mode_;
    }

    World& GetWorld() const noexcept {
        return *world_;
    }

    // 질의를 가진 manager다(없으면 null — 시험용 직접 실행).
    EnvQueryManager* Manager() const noexcept {
        return manager_;
    }

    // 임시 배열에 쓰는 allocator다(질의 allocator).
    Allocator& ScratchAllocator() const noexcept {
        return rawData.GetAllocator();
    }

    // data provider 문맥이다(World·주인·질의 id).
    AiDataProviderBindContext BindContext() const noexcept {
        return AiDataProviderBindContext{world_, owner, queryId};
    }

    // 이름 있는 매개변수를 넣는다(같은 이름은 덮는다). 오류: 할당 실패.
    Result<void> SetNamedParam(Name name, EnvQueryParamValue value) noexcept;

    // 이름 있는 매개변수다(없으면 빈 값).
    Optional<EnvQueryParamValue> FindNamedParam(Name name) const noexcept;

    // 없는 매개변수 경고를 이 질의에서 name마다 한 번만 내도록 표지한다. 처음이면 참이다.
    bool MarkMissingParamWarned(Name name) noexcept;

    // 생성기와 시험이 끝날 때마다 기록을 남기게 한다(Docs/Design/AiRuntime 16.2.3절). 첫 단계 전에
    // 부른다. CVar ai.eqs.recorded_queries와 관계없다. manager의 기록에는 들어가지 않으므로
    // 단계마다 TakeRecord로 가져간다.
    //
    // 사용 예:
    //   query->RecordSteps();
    //   while (!query->IsFinished()) {
    //       query->ExecuteOneStep(EnvQueryUnlimitedStepTime);
    //       if (auto record = query->TakeRecord()) { steps.TryPushBack(Move(record)); }
    //   }
    void RecordSteps() noexcept;

    // 마지막 ExecuteOneStep이 끝낸 단계의 기록이다. 시간이 모자라 단계가 끝나지 않았거나, 이미
    // 가져갔거나, 기록할 메모리가 없었으면 null이다.
    SharedPtr<const EnvQueryRecord> TakeRecord() noexcept;

    // 한 단계를 돌린다(UE ExecuteOneStep — 11.8절). timeLimit(초)이 0 이하면 시간 제한 없음.
    void ExecuteOneStep(double timeLimit) noexcept;

    // context 값을 준비한다(UE PrepareContext — 11.5절). context는 형식 id다. 값이 없거나 준비
    // 못하면 거짓이다(원인 로그).
    bool PrepareContext(const Guid& context, EnvQueryContextData& out) noexcept;
    // VectorBase 값의 위치·회전이다.
    bool PrepareContext(const Guid& context, Array<EnvQuerySpatialData>& out) noexcept;
    // VectorBase 값의 위치다(무효 위치는 뺀다 — 뺀 수만큼 Warning). 하나라도 있으면 참이다.
    bool PrepareContext(const Guid& context, Array<Vec3d>& out) noexcept;
    // VectorBase 값의 회전이다(무효 회전은 뺀다). 하나라도 있으면 참이다.
    bool PrepareContext(const Guid& context, Array<Rotator<double>>& out) noexcept;
    // ActorBase 값의 Actor다(null은 뺀다). 하나라도 있으면 참이다.
    bool PrepareContext(const Guid& context, Array<ObjectHandle>& out) noexcept;

    // context가 Item 표지인지다(UE IsContextPerItem).
    static bool IsContextPerItem(const Guid& context) noexcept;

    // 생성기 단계에서 item 하나를 더한다(UE AddItemData). T는 item 형식 클래스이고 T::ValueType
    // 값이 질의 값 칸(ValueSize)에 맞아야 한다(아니면 계약 위반 Fatal). 할당 실패는 질의를 Failed로
    // 끝낸다(Error 로그).
    template <class T>
    void AddItemData(const typename T::ValueType& value) noexcept {
        uint8* slot = AddItemSlot(T::Get());
        if (slot != nullptr) {
            T::SetValue(slot, value);
        }
    }

    // 생성기 단계에서 item 여럿을 더한다.
    template <class T>
    void AddItemData(Span<const typename T::ValueType> values) noexcept {
        if (!ReserveItemData(values.Size())) {
            return;
        }

        for (const typename T::ValueType& value : values) {
            AddItemData<T>(value);
        }
    }

    // item 칸을 미리 잡는다(UE ReserveItemData). 실패하면 질의를 Failed로 끝내고 거짓이다.
    bool ReserveItemData(usize additionalItems) noexcept;

    // 지금 시험 번호다(-1이면 생성기 — UE CurrentTest).
    int32 CurrentTest() const noexcept {
        return currentTest_;
    }

    // 마지막 거름 탐색 중인지다(UE IsInSingleItemFinalSearch).
    bool IsInSingleItemFinalSearch() const noexcept {
        return passOnSingleResult_;
    }

    // 유효 item 수다(UE NumValidItems).
    int32 NumValidItems() const noexcept {
        return numValidItems_;
    }

    // item index의 test 시험 값이다(UE ItemDetails[index].TestResults[test] — 시험·진단).
    float ItemTestResult(usize index, usize test) const noexcept;

    // 지금까지 쓴 실행 시간(초)이다(UE TotalExecutionTime).
    double TotalExecutionTime() const noexcept {
        return totalExecutionTime_;
    }

    // 시작 시각(시간 원천 초)이다.
    double StartTime() const noexcept {
        return startTime_;
    }

    // 실행 시간 설명이다(UE GetExecutionTimeDescription — 단계별 세부는 AI9). 오류: 할당 실패.
    Result<void> AppendExecutionTimeDescription(String& out) const noexcept;

    // item·임시 자료 저장 실패를 알리고 질의를 Failed로 끝낸다(Error 한 번). 생성기·시험이 임시
    // 배열 할당에 실패했을 때 부른다(조용히 일부 점만 쓰지 않는다).
    void FailStorage(ErrorCode error) noexcept;

    // 지금 시각(시간 원천)이다.
    double Now() const noexcept {
        return timeSource_();
    }

private:
    friend class EnvQueryItemIterator;
    friend class EnvQueryManager;
    friend class EnvQueryRuntimeTest;

    struct NamedParam {
        Name name;
        EnvQueryParamValue value;
    };

    struct CachedContext {
        explicit CachedContext(Allocator& allocator) noexcept : data(allocator) {
        }

        Guid type;
        EnvQueryContextData data;
        // 준비하지 못한 형식이다(원인을 한 번만 알린다).
        bool failed = false;
    };

    // 걸러진 item이 떨어진 시험과 그때의 값이다(기록할 때만 채운다).
    struct ItemFailure {
        int32 test = -1;
        Optional<float> value;
    };

    const EnvQueryTemplate::Option& CurrentOption() const noexcept {
        return template_->Options()[static_cast<usize>(optionIndex)];
    }

    const EnvQueryRuntimeTest& OptionTest(int32 testIndex) const noexcept;
    uint8* AddItemSlot(const EnvQueryItemType& type) noexcept;
    float& TestResult(usize index, usize test) noexcept;

    void FinalizeGeneration() noexcept;
    void FinalizeTest() noexcept;
    void FinalizeQuery() noexcept;
    void NormalizeScores() noexcept;
    void SortScores() noexcept;
    void PickRandomItemOfScoreAtLeast(float minScore) noexcept;
    void PickSingleItem(usize index) noexcept;
    const EnvQueryContextData* CachedContextData(const Guid& context) noexcept;
    void RememberFailedContext(const Guid& context) noexcept;

    // 디버거에 남길 기록이다(15.7.1절). 기록하지 않는 질의에서는 아무 일도 하지 않는다.
    void NoteFailure(usize item, Optional<float> value) noexcept;
    void NoteScore(usize item, usize test, float score) noexcept;
    // 끝난 질의의 기록이다. item을 버리기 전에 부른다. chosen은 고른 item이다.
    void CaptureRecord(usize chosen) noexcept;
    // 끝나지 않은 질의의 단계 기록이다.
    void CaptureStepRecord() noexcept;
    // 지금 상태를 record_에 옮긴다. chosen이 유효한 item이면 맨 앞에 둔다.
    void BuildRecord(usize chosen, bool singleResult) noexcept;
    // 메모리가 모자라 기록을 그만둔다. 질의는 그대로 돈다.
    void StopRecording(ErrorCode error) noexcept;

    SharedPtr<const EnvQueryTemplate> template_;
    World* world_ = nullptr;
    EnvQueryManager* manager_ = nullptr;
    EnvQueryTimeSource timeSource_ = nullptr;
    EnvQueryRunMode mode_ = EnvQueryRunMode::SingleResult;
    Array<NamedParam> namedParams_;
    Array<Name> warnedMissingParams_;
    Array<CachedContext> contextCache_;
    // 지금 값을 내는 중인 context 형식이다(자기 준비 재귀를 막는다).
    Array<Guid> preparingContexts_;
    // item × 시험 수의 시험 값이다(UE ItemDetails.TestResults — item 번호와 같은 순서).
    Array<float> testResults_;
    int32 currentTest_ = -1;
    int32 currentTestStartingItem_ = 0;
    int32 numValidItems_ = 0;
    uint16 valueSize_ = 0;
    bool foundSingleResult_ = false;
    bool passOnSingleResult_ = false;
    bool hasLoggedTimeLimitWarning_ = false;
    bool storageFailed_ = false;
    double startTime_ = 0.0;
    double totalExecutionTime_ = 0.0;
    double currentStepTimeLimit_ = 0.0;
    bool recording_ = false;
    bool recordsSteps_ = false;
    // 지금 option에서 끝났거나 도는 시험의 수다.
    usize testsRun_ = 0;
    // testResults_와 같은 자리의 점수(가중치 뒤)다. 기록할 때만 채운다.
    Array<float> weightedScores_;
    Array<ItemFailure> failures_;
    // manager나 TakeRecord가 가져간다.
    SharedPtr<EnvQueryRecord> record_;
};

} // namespace rocks
