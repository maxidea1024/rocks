#pragma once

#include "../Extract/Cache/BakeExtractCache.h"
#include "BakeOutputWriter.h"
#include "BakeSessionFolder.h"
#include "BakeSessionProgress.h"
#include "Follow/BakeAttempt.h"
#include "Follow/BakeCandidate.h"
#include "Follow/BakeCandidateState.h"
#include "Follow/BakeEdits.h"
#include "Follow/BakeFollowStep.h"
#include "Follow/BakedMeshWatch.h"

#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Ignis/BakePublisher.h>
#include <Ignis/LightBakeSession.h>

namespace rocks {

namespace bake_extract {

struct BakeLevel;

} // namespace bake_extract

// 돌고 있는 굽기 하나다. 상태마다 할 일은 LightBakeSession.h의 그림을 따른다. 함수가 성공했더라도
// 굽기가 끝났을 수 있으므로 부른 쪽은 state를 다시 본다.
//
// 소스는 셋이다: 시작·끝(LightBakeRun.cpp), 저장을 시작하기 전까지(LightBakeRunFollow.cpp),
// 저장(LightBakeRunPublish.cpp).
struct LightBakeSession::Run {
    explicit Run(LightBakeOutcome& report) noexcept;
    ~Run();
    Run(const Run&) = delete;
    Run& operator=(const Run&) = delete;

    Result<void> Start(World& world, const LightBakeRequest& desc) noexcept;
    Result<void> Update(World* world) noexcept;
    bool NeedsLock() const noexcept;
    Result<void> SetLock(const AssetDatabaseLock& held) noexcept;
    void Cancel() noexcept {
        cancelSource.Cancel();
    }

    bool IsCancelRequested() const noexcept {
        return cancel.IsCancellationRequested();
    }

    void NoteEdited() noexcept;
    void SetEditing(bool isEditing) noexcept;
    Result<void> FlushEdits(World& world) noexcept;
    void SetFollowingEdits(bool isFollowing) noexcept;

    void SetPreviewHidden(bool isHidden) noexcept;
    void SetPreviewBars(bool areShown) noexcept;
    // 도는 시도의 미리보기다. 없으면 null이다.
    bake_preview::BakePreviewFeed* Preview() const noexcept {
        return attempt.Get() != nullptr ? &attempt->preview : nullptr;
    }

    // 오류로 끝낸다. Cancelled면 취소로 끝나고 성공을 돌려준다. 아니면 error를 돌려준다.
    Result<void> Fail(ErrorCode error) noexcept;

    LightBakeState state = LightBakeState::Extracting;
    LightBakeEditStatus editStatus;
    Array<BakeDiagnostic> editDiagnostics;

private:
    Result<void> CopyRequest(const LightBakeRequest& desc) noexcept;
    // 요청의 Level이 모두 있는 동안 그 에셋을 적는다.
    Result<void> ListBuildLevelAssets(const World& world) noexcept;
    // 추출하기 전의 검사다. 굽지 못하는 까닭이 있으면 checks에 Error를 더한다.
    Result<void> Check(World& world, Array<BakeDiagnostic>& checks) noexcept;
    Result<void> LockLevels(Span<const bake_extract::BakeLevel> levels,
                            Array<BakeDiagnostic>& checks) noexcept;
    BakeExtractOptions ExtractOptions() const noexcept;
    // 후보가 미리보기를 준비하게 한다.
    void RequestPreview(bake_session::BakeCandidateDesc& desc) const noexcept;
    // 도는 시도의 미리보기가 구운 메시를 지켜본다.
    void WatchMeshes(World& world) noexcept;
    // 굽는 동안 UV가 바뀐 메시를 미리보기에 알린다.
    void CheckBakedMeshes(World* world) noexcept;
    // 게임 스레드에서 장면을 추출한다.
    Result<void> ExtractNow(World& world, bake_session::BakeCandidateScene& scene) noexcept;
    // 처음 추출한 장면으로 시작한다. 구울 것이 없으면 끝낸다.
    Result<void> Begin(World* world, bake_session::BakeCandidateScene& scene) noexcept;
    // scene의 worker를 띄운다. 앞의 시도는 끝났어야 하고, 이것이 대신한다.
    Result<void> Launch(World* world, bake_session::BakeCandidateScene& scene) noexcept;
    // scene을 쥔 시도를 만든다. worker는 띄우지 않는다.
    Result<UniquePtr<bake_session::BakeAttempt>>
    MakeAttempt(bake_session::BakeCandidateScene& scene) noexcept;
    // 이번에 굽지 않지만 다시 구워야 할 Level을 보고에 적는다.
    Result<void> ListStaleLevels(const BakeExtractResult& extracted) noexcept;

    // 저장을 시작하기 전까지의 일이다. 고친 것을 따라가지 않아도 이 길로 온다.
    bool IsFollowPhase() const noexcept {
        return !isBuildAllowed &&
               (state == LightBakeState::Extracting || state == LightBakeState::Baking);
    }

    // 지금 고친 것을 따라가는지다.
    bool IsFollowing() const noexcept;
    bake_session::BakeAttemptState AttemptState() const noexcept;
    bake_session::BakeFollowInput FollowInput() noexcept;
    Result<void> UpdateFollowing(World* world) noexcept;
    Result<void> RunStep(bake_session::BakeFollowStep step, World* world) noexcept;
    Result<void> UpdateCancelling() noexcept;
    void NoteWorld(const World* world) noexcept;
    // 끝난 추출의 결과를 받아 candidateState를 정한다.
    Result<void> TakeCandidate(World* world) noexcept;
    void LookForAssetChanges() noexcept;
    // 장면을 뒤에서 다시 읽기 시작한다. 읽지 못하면 candidateState가 Blocked가 된다.
    Result<void> StartCandidate(World& world) noexcept;
    // 검사하고 추출 스레드를 띄운다. 굽지 못하는 까닭이 checks에 있으면 거짓이다.
    Result<bool> CheckAndExtract(World& world, Array<BakeDiagnostic>& checks) noexcept;
    // 요청의 Level을 지금 World에서 다시 찾는다. 남은 것이 없으면 거짓이다.
    Result<bool> FindBuildLevels(World& world) noexcept;
    Result<bake_session::BakeCandidateDesc> MakeCandidateDesc() noexcept;
    void Block(Array<BakeDiagnostic>&& diagnostics, ErrorCode error) noexcept;
    void Unblock() noexcept;
    void RetireAttempt(World* world) noexcept;
    void AdoptCandidate(World* world) noexcept;
    // 이미 멈춘 시도를 보고에서 뺀다.
    void DropAttempt(World* world) noexcept;
    Result<void> AllowBuild() noexcept;
    void NoteJob(StringView name, uint64 nanoseconds, uint64 openNanoseconds) noexcept;
    void UpdateStatus() noexcept;
    // 진행 작업에서 누른 취소를 세션의 취소로 옮긴다.
    void TakeProgressCancel() noexcept;

    // 구운 조명을 쓰지 않는 레벨에서 전에 구운 자료를 비운다.
    Result<void> StartDisabled() noexcept;
    Result<void> UpdateState(World* world) noexcept;
    Result<void> UpdateBaking() noexcept;
    Result<void> UpdateAssembling() noexcept;
    Result<void> SaveNextAtlas() noexcept;
    Result<void> StartPublishing() noexcept;
    Result<void> UpdatePublishing(World* world) noexcept;
    // 처음 저장하기 전에 게시를 연다. 잠금을 기다려야 하면 거짓이다.
    Result<bool> OpenPublisher() noexcept;

    // worker나 atlas 만들기가 실패로 끝났다.
    Result<void> EndWithThread() noexcept;
    Result<void> Finish(LightBakeResult result, ErrorCode error = ErrorCode::None) noexcept;
    Result<void> CollectOutcome() noexcept;
    bool IsWritingOnly() const noexcept {
        return !outputDirectory.IsEmpty();
    }

    // 지난번에 부른 때부터의 시간이다.
    uint64 TakeStageTime() noexcept;

    LightBakeOutcome& outcome;
    CancelSource cancelSource;
    // 이 세션의 모든 미리보기를 놓는다. cancelSource에 이어진다. worker만 멈춰도 화면의 것은
    // 남는다.
    CancelSource previewCancel;
    // 요청의 사본이다. 글자와 배열은 아래의 사본을 가리킨다.
    LightBakeRequest request;
    Array<ObjectHandle> buildLevels;
    // buildLevels의 에셋이다. 뺐다가 되돌린 Level은 handle이 다르다.
    Array<AssetId> buildLevelAssets;
    String outputDirectory;
    String intermediateDirectory;
    String workerPath;
    Array<String> workerArguments;
    Array<StringView> workerArgumentViews;
    // 요청에 없으면 저장할 때 SetLock으로 받는다.
    const AssetDatabaseLock* lock = nullptr;
    bool isPublisherOpen = false;
    // 진행 창의 취소까지 함께 본다.
    CancelToken cancel;
    // IgnisWorker가 답한 판과, 물을 때의 설정이다.
    String workerVersion;
    LightBakeDenoiseMode askedDenoise = LightBakeDenoiseMode::OnCompletion;
    LightBakeDenoiser askedDenoiser = LightBakeDenoiser::Oidn;
    uint32 memoryBudgetMiB = 0;
    uint64 stageStart = 0;
    bool isPreviewHidden = false;
    bool areBarsShown = false;

    // 굽던 World다. 없어졌을 수 있으므로 NoteWorld가 확인한 뒤에만 쓴다.
    const World* bakedWorld = nullptr;
    ObjectHandle persistentLevel{};
    bool hasWorld = true;
    bool isFollowRequested = false;
    // Start가 끝났다. 그 뒤에는 요청의 Level을 에셋으로 다시 찾는다.
    bool isStarted = false;
    // worker를 한 번이라도 띄웠다.
    bool hasLaunched = false;
    // 저장을 시작했다. 이 뒤에 고친 것은 따라가지 않는다.
    bool isBuildAllowed = false;
    // 고친 장면을 구울 수 없다. 다음에 구울 수 있는 장면을 읽을 때까지 참이다.
    bool isBlocked = false;
    // 계산이 끝난 뒤의 에셋 견주기를 시작했다.
    bool isRoundStarted = false;
    // outcome.staleLevels가 저장할 장면의 것이다.
    bool isStaleListed = false;
    // 고친 장면을 한 번에 읽는다(FlushEdits).
    bool isFlushing = false;
    ErrorCode serveError = ErrorCode::None;
    bake_session::BakeEdits edits;
    bake_session::BakedMeshWatch meshWatch;
    bake_session::BakeCandidateState candidateState = bake_session::BakeCandidateState::None;
    // 초벌까지 끝난 마지막 장면이다. 되돌리면 이어 구울 수 있게 폴더를 남긴다.
    Optional<ContentHash> previewedRevision;

    // 아래에 놓은 것이 위의 것을 가리킨다.
    UniquePtr<BakeExtractCache> cache;
    bake_session::BakeSessionFolder folder;
    bake_session::BakeSessionProgress progress;
    UniquePtr<bake_session::BakeAttempt> attempt;
    bake_session::BakeCandidate candidate;
    BakePublisher publisher;
    bake_session::BakeOutputWriter writer;

    // 스레드에서 가져온 atlas와 다음에 저장할 것의 번호다.
    Array<BakedLightmapImages> images;
    usize nextImage = 0;
    uint32 savedAtlases = 0;
    uint32 nextLevel = 0;
    // 저장했지만 World가 바빠서 적용하지 못한 Level이 있다(nextLevel의 앞 것).
    bool isApplyPending = false;
};

} // namespace rocks
