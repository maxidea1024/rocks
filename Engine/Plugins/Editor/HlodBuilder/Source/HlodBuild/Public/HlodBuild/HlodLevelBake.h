#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <HlodBuild/HlodBakeRefusal.h>
#include <HlodBuild/HlodCollectedSources.h>
#include <HlodBuild/HlodDataValues.h>
#include <HlodBuild/HlodJobFolder.h>
#include <HlodBuild/HlodLayerSet.h>
#include <HlodBuild/HlodLevelBakeDesc.h>
#include <HlodBuild/HlodLevelDraft.h>
#include <HlodBuild/HlodPartialPlan.h>
#include <HlodBuild/HlodPublishTarget.h>
#include <HlodBuild/HlodStandInBaker.h>
#include <HlodBuild/HlodStandInPlan.h>
#include <HlodBuild/HlodStandInRun.h>
#include <HlodBuild/HlodUndeletedAsset.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>

namespace rocks {

class AssetDatabaseLock;
struct HlodPartialChoice;

// 레벨 하나의 HLOD를 처음부터 확정까지 굽는다(Docs/Design/Hlod 3.2–3.6절). 쓰기 잠금은 Open과
// Publish에만 준다. 굽는 동안에는 다른 프로세스가 에셋을 저장할 수 있다. 같은 레벨의 굽기 둘을 막는
// 것과 레벨이 온전히 열렸는지 보는 것은 부르는 쪽의 몫이다.
//
// 사용 예:
//   HlodLevelBake bake(allocator, desc);
//   auto refusal = bake.Collect();
//   if (!refusal || refusal.Value() != HlodBakeRefusal::None) { ... }
//   refusal = bake.Open(lock, choice, discard);
//   if (!refusal || refusal.Value() != HlodBakeRefusal::None) { ... }
//   for (uint32 index = 0; index < bake.Run().Count(); ++index) { ... bake.Run().Step(...) ... }
//   if (bake.Run().IsComplete()) { auto published = bake.Publish(lock, undeleted); }
//
// 스레드: 편집 World와 패키지 집합의 게임 스레드 전용이다.
class ROCKS_HLODBUILD_API HlodLevelBake final {
public:
    HlodLevelBake(Allocator& allocator, const HlodLevelBakeDesc& desc) noexcept;

    HlodLevelBake(const HlodLevelBake&) = delete;
    HlodLevelBake& operator=(const HlodLevelBake&) = delete;

    // 소스를 모으고 구울 목록을 정한다. 파일을 쓰지 않는다. 먼저 한 번 부른다. None이 아니면 굽지
    // 않는다. 오류: 안쪽 레벨을 열 수 없음, 저장된 셀과 World가 다름(다시 저장해야 한다),
    // PlanHlodStandIns의 오류, 할당 실패.
    Result<HlodBakeRefusal> Collect() noexcept;

    // 자료의 자리를 만들고 일을 연다. Collect가 None을 준 뒤에 부른다. 잠금이 Busy면 다시 부를 수
    // 있다. 이때 레벨 파일의 연결 한 칸이 바뀔 수 있다. discard면 하던 일을 버린다.
    // choice가 일부만 고르면 나머지는 앞 결과를 잇는다(3.7.1절). 오류: 저장과
    // 파일의 오류, 할당 실패.
    Result<HlodBakeRefusal> Open(const AssetDatabaseLock& lock, const HlodJobChoice& choice,
                                 bool discard) noexcept;

    // Open 대신 부르면 굽지 않고 지금 구우면 달라질 것을 본다(3.7절 --check). 파일을 쓰지 않고
    // 하던 일도 보지 않는다. Run의 Step은 Reused, Stale, MayBeStale이나 실패를 준다. 오류: 파일을
    // 읽는 오류, 할당 실패.
    Result<HlodBakeRefusal> OpenCheck() noexcept;

    // OpenCheck 뒤에 모두 Step했을 때, 지금 구워 게시해도 레벨의 연결과 자료가 그대로인지다.
    bool IsUpToDate() const noexcept;

    // 대신을 하나씩 굽는 것이다. Open이나 OpenCheck가 None을 준 뒤에 쓴다.
    HlodStandInRun& Run() noexcept {
        return *run_;
    }

    // HLOD 레벨을 저장하고 자료를 확정한 뒤 옛 에셋을 지운다. Run().IsComplete()일 때만 부른다.
    // 지우지 못한 것은 undeleted에 담고 성공이다. 오류면 게시된 것은 그대로다. 굽는 동안 다른
    // 곳에서 자료를 바꿨으면 AlreadyExists다. Busy면 다시 부를 수
    // 있다.
    Result<void> Publish(const AssetDatabaseLock& lock,
                         Array<HlodUndeletedAsset>& undeleted) noexcept;

    const HlodCollectedSources& Collected() const noexcept {
        return collected_;
    }

    const HlodLayerSet& Layers() const noexcept {
        return layers_;
    }

    const HlodStandInPlan& Plan() const noexcept {
        return plan_;
    }

    // 일부만 구울 때 대신마다 한 일과 구울 수 없는 까닭이다.
    const HlodPartialPlan& Partial() const noexcept {
        return partial_;
    }

    const HlodPublishTarget& Target() const noexcept {
        return target_;
    }

    const HlodJobFolder& Job() const noexcept {
        return job_;
    }

private:
    // 대신을 정해 plan_에 둔다. partial이 null이면 모두 굽는 것이다.
    Result<HlodBakeRefusal> PlanStandIns(const HlodPartialChoice* partial) noexcept;
    // 고른 것과 이을 것을 가른다.
    Result<HlodBakeRefusal> PlanPartial(const HlodJobChoice& choice) noexcept;
    // 게시된 결과를 읽는다.
    Result<HlodBakeRefusal> ReadPublished() noexcept;
    // 게시된 결과가 Open 때 읽은 것 그대로인지 본다.
    Result<void> CheckPublished() noexcept;
    // draft_와 run_을 만든다. job이 null이면 확인만 한다.
    Result<void> StartRun(HlodJobFolder* job) noexcept;
    Result<void> DeleteStale(const AssetDatabaseLock& lock, Span<const AssetId> kept,
                             Array<HlodUndeletedAsset>& undeleted) noexcept;

    Allocator& allocator_;
    HlodLevelBakeDesc desc_;
    LevelStreamingOwners owners_;
    HlodCollectedSources collected_;
    HlodLayerSet layers_;
    HlodStandInPlan plan_;
    HlodPartialPlan partial_;
    HlodPublishTarget target_;
    HlodDataValues previous_;
    HlodJobFolder job_;
    HlodStandInBaker baker_;
    // 아래 둘은 Open이 만든다.
    UniquePtr<HlodLevelDraft> draft_;
    UniquePtr<HlodStandInRun> run_;
    // Publish가 저장한 HLOD 레벨이다. 확정만 Busy였으면 다시 저장하지 않는다.
    AssetId savedLevel_;
};

} // namespace rocks
