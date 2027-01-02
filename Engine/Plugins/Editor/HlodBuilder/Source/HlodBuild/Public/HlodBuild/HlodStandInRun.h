#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <HlodBuild/HlodPartialProblem.h>
#include <HlodBuild/HlodStandInFailure.h>
#include <HlodBuild/HlodStandInOutcome.h>
#include <HlodBuild/HlodStandInResult.h>
#include <HlodBuild/HlodStandInRunInputs.h>
#include <HlodBuild/HlodStandInScope.h>
#include <HlodBuildInterface/HlodSource.h>
#include <Object/AssetId.h>

namespace rocks {

struct HlodActorRecord;
struct HlodPreparedStandIn;

// 계획한 대신을 차례로 이어 쓰거나 굽는다(Docs/Design/Hlod 3.5·3.6절). 대신마다 draft에 Actor를
// 두고 plan의 기록에 key와 content를 적는다. 한 번에 하나씩 나아가므로 취소와 진행 보고는 부르는
// 쪽이 그 사이에 한다. 언제 그만둬도 끝난 것은 일의 폴더에 남는다.
//
// 사용 예:
//   HlodStandInRun run(allocator, inputs);
//   if (auto begun = run.Begin(); !begun) { return begun; }
//   for (uint32 index = 0; index < run.Count(); ++index) {
//       HlodStandInFailure failure(allocator);
//       auto outcome = run.Step(index, failure);
//       if (!outcome) { return Result<void>::Failure(outcome.Error()); }
//   }
//   if (run.IsComplete()) { ... draft.Save, CommitHlodData ... }
//
// 스레드: 패키지 집합의 게임 스레드 전용이다.
class ROCKS_HLODBUILD_API HlodStandInRun final {
public:
    HlodStandInRun(Allocator& allocator, const HlodStandInRunInputs& inputs) noexcept;

    HlodStandInRun(const HlodStandInRun&) = delete;
    HlodStandInRun& operator=(const HlodStandInRun&) = delete;

    // 일의 결과 파일을 읽는다. 더는 계획에 없는 것은 지운다. 오류: HlodJobFolder의 오류, 할당 실패.
    Result<void> Begin() noexcept;

    // 이을 대신을 앞 HLOD 레벨에서 찾고 그것이 쓰는 에셋을 읽어 본다. Begin 뒤, Step 앞에 한 번
    // 부른다. None이 아니면 일부만 구울 수 없다. 오류: 할당 실패.
    Result<HlodPartialProblem> CheckKept() noexcept;

    uint32 Count() const noexcept;

    // 결과 파일이 적은 에셋을 out 뒤에 더한다. 지우는 규칙이 남겨야 하는 것이다. Begin 뒤에 쓴다.
    Result<void> ListKeptAssets(Array<AssetId>& out) const noexcept;

    // index번째 대신을 마친다. 0부터 차례로 한 번씩 부른다. 앞 단계가 먼저 끝나야 하기 때문이다.
    // Failed면 까닭이 failure에 있고 나머지는 계속 구울 수 있다. 오류는 굽기 전체를 그만둘 것이다:
    // 차례가 아님 InvalidArgument, 일의 파일 오류, World의 오류, 할당 실패.
    Result<HlodStandInOutcome> Step(uint32 index, HlodStandInFailure& failure) noexcept;

    // 모두 구웠거나 이어 쓰기로 했고, 읽지 못한 소스가 없는지다. 참일 때만 게시한다. 확인만 할 때는
    // 모두 그대로 맞는지다.
    bool IsComplete() const noexcept {
        return outcomes_.Size() == Count() && !isIncomplete_;
    }

    // 마지막 Step이 새로 굽거나 일에서 이어 쓴 결과가 비었는지다. 소스가 모두 걸러진 것이라 그 셀은
    // 멀리서 보이지 않는다(HlodEmptyResult).
    bool IsLastEmpty() const noexcept {
        return isLastEmpty_;
    }

private:
    Result<HlodStandInOutcome> Run(uint32 index, HlodStandInFailure& failure) noexcept;
    // 소스인 앞 단계의 결과를 쓸 수 없으면 Blocked나 MayBeStale이고, 쓸 수 있으면 Reused다.
    Result<HlodStandInOutcome> CheckSources(uint32 index) const noexcept;
    Result<bool> CollectSources(uint32 index, Array<HlodSource>& sources,
                                Array<ContentHash>& contents, HlodStandInFailure& failure) noexcept;
    Result<bool> TryReuse(HlodActorRecord& record) noexcept;
    Result<bool> TryResume(HlodActorRecord& record) noexcept;
    Result<bool> Bake(HlodPreparedStandIn& prepared, HlodActorRecord& record,
                      HlodStandInFailure& failure) noexcept;
    Result<void> Put(const HlodActorRecord& record, bool castShadow,
                     const Array<HlodOutputComponent>& components) noexcept;
    Result<bool> WriteContent(HlodActorRecord& record, HlodStandInFailure& failure) noexcept;
    HlodStandInScope ScopeOf(uint32 index) const noexcept;
    // 소스를 이번에 다시 구웠는지다.
    bool HasNewSource(uint32 index) const noexcept;
    // 앞 결과의 기록을 그대로 옮긴다.
    Result<HlodStandInOutcome> Keep(uint32 index) noexcept;
    bool HasAsset(const AssetId& asset) const noexcept;

    Allocator& allocator_;
    HlodStandInRunInputs inputs_;
    // 앞 결과의 번호다(HlodDataValues::actors).
    HashMap<Guid, uint32> previous_;
    Array<HlodStandInResult> resumed_;
    // 대신의 entity에서 resumed_의 번호다.
    HashMap<Guid, uint32> resumedByEntity_;
    Array<HlodStandInOutcome> outcomes_;
    // 대신마다 지금 내용의 해시다. 이은 대신은 기록의 content가 옛 값일 수 있어 따로 둔다.
    Array<ContentHash> contents_;
    bool castShadow_ = true;
    bool isIncomplete_ = false;
    bool isLastEmpty_ = false;
};

} // namespace rocks
