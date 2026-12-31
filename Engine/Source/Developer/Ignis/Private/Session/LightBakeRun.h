#pragma once

#include "../Preview/BakePreviewFeed.h"
#include "BakeOutputWriter.h"
#include "BakeSessionFolder.h"
#include "BakeSessionProgress.h"
#include "BakeSessionThread.h"

#include <Core/Text/String.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakePublisher.h>
#include <Ignis/LightBakeSession.h>

namespace rocks {

namespace bake_extract {

struct BakeLevel;

} // namespace bake_extract

// 돌고 있는 굽기 하나다. 상태마다 할 일은 LightBakeSession.h의 그림을 따른다. 함수가 성공했더라도
// 굽기가 끝났을 수 있으므로 부른 쪽은 state를 다시 본다.
struct LightBakeSession::Run {
    explicit Run(LightBakeOutcome& report) noexcept;
    ~Run();
    Run(const Run&) = delete;
    Run& operator=(const Run&) = delete;

    Result<void> Start(World& world, const LightBakeRequest& request) noexcept;
    Result<void> Update(World* world) noexcept;
    bool NeedsLock() const noexcept;
    Result<void> SetLock(const AssetDatabaseLock& held) noexcept;
    bool IsCancelRequested() const noexcept {
        return cancel.IsCancellationRequested();
    }

    // 오류로 끝낸다. Cancelled면 취소로 끝나고 성공을 돌려준다. 아니면 error를 돌려준다.
    Result<void> Fail(ErrorCode error) noexcept;

    LightBakeState state = LightBakeState::Extracting;
    CancelSource cancelSource;
    // 아래의 thread가 끝날 때까지 산다.
    bake_preview::BakePreviewFeed preview;

private:
    Result<void> CopyRequest(const LightBakeRequest& request) noexcept;
    // 추출하기 전의 검사다. 굽지 못하는 까닭이 있으면 checks에 Error를 더한다.
    Result<void> Check(World& world, const LightBakeRequest& request,
                       Array<BakeDiagnostic>& checks) noexcept;
    Result<void> LockLevels(const LightBakeRequest& request,
                            Span<const bake_extract::BakeLevel> levels,
                            Array<BakeDiagnostic>& checks) noexcept;
    // 장면을 extracted에 담는다. 이미 최신이라 굽지 않아도 되면 참이다.
    Result<bool> Extract(World& world, const LightBakeRequest& request) noexcept;
    // 구운 조명을 쓰지 않는 레벨에서 전에 구운 자료를 비운다.
    Result<void> StartDisabled() noexcept;
    Result<void> StartBaking(World& world, const LightBakeRequest& request) noexcept;

    void UpdateProgressMessage() noexcept;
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
    AssetService* assets = nullptr;
    // 요청에 없으면 저장할 때 SetLock으로 받는다.
    const AssetDatabaseLock* lock = nullptr;
    bool isPublisherOpen = false;
    bool isKeepingIntermediate = false;
    String outputDirectory;
    String intermediateDirectory;
    String workerPath;
    Array<String> workerArguments;
    Array<StringView> workerArgumentViews;
    // 진행 창의 취소까지 함께 본다.
    CancelToken cancel;
    // IgnisWorker가 답한 판이다.
    String workerVersion;
    uint32 memoryBudgetMiB = 0;
    uint64 stageStart = 0;

    // 아래에 놓은 것이 위의 것을 가리킨다.
    bake_session::BakeSessionFolder folder;
    bake_session::BakeSessionProgress progress;
    BakeExtractResult extracted;
    bake_session::BakeSessionThread thread;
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
