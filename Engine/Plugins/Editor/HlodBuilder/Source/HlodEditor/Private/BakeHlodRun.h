#pragma once

#include "BakeHlodOptions.h"

#include <Core/CancelToken.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <LevelAssetsEditor/LevelBakeLock.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetDatabaseLock;
class HlodLevelBake;
struct BakeHlodInputs;
struct HlodJobChoice;
struct HlodStandInFailure;
struct HlodUndeletedAsset;

// bake-hlod 한 번이다(Docs/Design/Hlod 3.2–3.7절). 쓰기 잠금은 저장하는 동안만 잡는다. 그래서 굽는
// 동안 에디터가 다른 에셋을 저장할 수 있다.
class BakeHlodRun final {
public:
    // 넘긴 것은 모두 이 객체보다 오래 산다.
    BakeHlodRun(const BakeHlodInputs& inputs, editor::ShellCommandletContext& context,
                const BakeHlodOptions& options) noexcept;

    BakeHlodRun(const BakeHlodRun&) = delete;
    BakeHlodRun& operator=(const BakeHlodRun&) = delete;

    // 종료 코드를 돌려준다. 오류: 할당 실패, 출력 실패.
    Result<int32> Run() noexcept;

private:
    // 굽지 못할 레벨이면 까닭을 쓰고 BakeHlodRefused다. 구울 수 있으면 0이다.
    Result<int32> CheckLevel() noexcept;
    // 결과를 지운다. 레벨을 World에 열지 않는다.
    Result<int32> Delete() noexcept;
    // 레벨의 id를 level_에 적는다. 찾지 못하면 까닭을 쓰고 BakeHlodRefused다.
    Result<int32> FindLevel() noexcept;
    Result<int32> RefuseEngineLevel() noexcept;
    Result<int32> LockLevel() noexcept;
    // 편집 서비스가 저장 전에 할 일을 마친다. Actor가 바뀌면 저장된 레벨과 다르므로 굽지 않는다.
    Result<int32> FinishPendingEdits() noexcept;
    Result<int32> Bake() noexcept;
    Result<int32> Open(HlodLevelBake& bake) noexcept;
    // 인자가 고른 것을 읽는다. 없는 층이면 까닭을 쓰고 BakeHlodRefused다.
    Result<int32> ReadChoice(HlodJobChoice& choice) noexcept;
    Result<int32> BakeStandIns(HlodLevelBake& bake) noexcept;
    // 달라질 것을 적는다. 없으면 0, 있으면 BakeHlodOutOfDate다.
    Result<int32> CheckStandIns(HlodLevelBake& bake) noexcept;
    Result<int32> Publish(HlodLevelBake& bake) noexcept;

    Result<void> ReportUndeleted(Span<const HlodUndeletedAsset> undeleted) noexcept;
    Result<void> ReportSkipped(const HlodLevelBake& bake) noexcept;
    Result<void> ReportFailure(const HlodLevelBake& bake, uint32 index,
                               const HlodStandInFailure& failure) noexcept;
    // index번째 대신이 대신하는 셀의 이름이다.
    static StringView CellOf(const HlodLevelBake& bake, uint32 index) noexcept;
    Result<int32> RefuseSetup(const HlodLevelBake& bake) noexcept;

    Result<void> ListActors(Array<Guid>& out) noexcept;
    // 에셋의 경로다. 색인에 없으면 빈 글이다.
    StringView PathOf(const AssetId& asset) const noexcept;
    bool IsStopped() const noexcept;

    // 쓰기 잠금을 잡고 work(lock)를 부른다. 어느 쪽이든 Busy면 --wait만큼 다시 해 본다.
    template <class Work>
    auto WithWriteLock(Work&& work) noexcept;
    // 잠깐 기다린다. 기다릴 시간이 남지 않았거나 멈추라고 했으면 거짓이다.
    bool WaitForLock(uint64 startNanoseconds) const noexcept;

    // 결과와 알림이 나가는 곳이다. 진행을 JSONL로 내면 표준 출력은 그것의 자리다.
    CommandletStream Notes() const noexcept;

    template <typename... Args>
    Result<void> Line(CommandletStream stream, StringView format,
                      const Args&... args) const noexcept;
    // 까닭 한 줄을 쓰고 code로 끝낸다.
    template <typename... Args>
    Result<int32> End(int32 code, StringView format, const Args&... args) const noexcept;

    const BakeHlodInputs& inputs_;
    editor::ShellCommandletContext& context_;
    const BakeHlodOptions& options_;
    Allocator& allocator_;
    AssetId level_;
    LevelBakeLock levelLock_;
    CancelToken cancel_;
};

} // namespace rocks
