#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Transactions/FoliageEditorSink.h"
#include "FoliageSpawnAssets.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <FoliageTools/Search/FoliageInstanceSearch.h>
#include <FoliageTools/Spawn/FoliageSpawnJob.h>
#include <FoliageTools/Stroke/FoliagePaintSettings.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class FoliageSpawnWatcher;
class FoliageTypeOpener;
class WorkerScheduler;
class World;
struct FoliageSpawnReport;

namespace editor {

class TransactionHistory;

} // namespace editor

// 다시 뿌리기와 지우기의 되돌리기 이름이다(UE와 같다).
inline constexpr StringView FoliageSpawnTitle = "Procedural Foliage Simulation";

// 편집 World 하나에서 식생 볼륨을 다시 뿌리고 지운다(Docs/Design/Foliage 13.8절, 13.9절). 한 번에
// 하나만 돈다. 뿌리는 동안에도 편집기는 움직인다. 마지막에 되돌리기 하나로 심고, 그 전에 그만두면
// 레벨은 그대로다.
//
// 사용 예:
//   if (spawner.CanStart()) { spawner.Respawn(volumes, gridSize); }
//   spawner.Tick(); // 프레임마다
//
// 수명: 생성자의 인자를 모두 빌리고 그것들보다 먼저 없앤다. 스레드: World의 게임 스레드 전용이다.
class FoliageVolumeSpawner final : public editor::TransactionListener {
public:
    // 한 프레임에 일하는 시간(ns)이다.
    static constexpr uint64 TickBudget = 8'000'000;

    struct Parts {
        World& world;
        editor::TransactionHistory& history;
        FoliageTypeOpener& opener;
        FoliageSpawnWatcher& watcher;
        // 지금 레벨을 고칠 수 있는지다. 비어 있지 않다.
        Delegate<bool()> canEditLevel;
        // 숲을 계산할 worker다. 처음 쓸 때 묻는다. 비거나 null이면 게임 스레드가 계산한다.
        Delegate<WorkerScheduler*()> workers;
    };

    explicit FoliageVolumeSpawner(Parts&& parts) noexcept;
    ~FoliageVolumeSpawner();

    FoliageVolumeSpawner(const FoliageVolumeSpawner&) = delete;
    FoliageVolumeSpawner& operator=(const FoliageVolumeSpawner&) = delete;

    // 기록부에 단다. 한 번만 부른다. 오류: 할당 실패.
    Result<void> Attach() noexcept;

    bool IsRunning() const noexcept {
        return job_.HasValue();
    }

    // 다시 뿌리거나 지우기를 시작할 수 있는지다. 도는 것이 있거나, 레벨을 고칠 수 없거나, 다른
    // 편집이 열려 있으면 거짓이다.
    bool CanStart() const noexcept;

    // volumes를 다시 뿌리기 시작한다. gridSize는 새 칸의 크기(cm)다. 시작하지 못한 까닭도
    // watcher에게 간다. CanStart가 거짓이면 아무것도 하지 않는다.
    void Respawn(Span<const ObjectHandle> volumes, int32 gridSize) noexcept;

    // volumes가 심은 식생을 되돌리기 하나로 지운다. CanStart가 거짓이면 아무것도 하지 않는다.
    void Clear(Span<const ObjectHandle> volumes) noexcept;

    // 도는 일을 그만둔다. 도는 것이 없으면 아무것도 하지 않는다.
    void Cancel() noexcept;

    // OnSpawnQuestion에 그러겠다고 답한다. 다음 Tick이 심는다. 묻지 않았으면 아무것도 하지 않는다.
    void Continue() noexcept;

    // 편집 World의 프레임마다 부른다. 레벨을 고칠 수 없게 되었으면 그만둔다. 다른 편집이 열려
    // 있으면 땅을 보지 않고 기다린다.
    void Tick() noexcept;

    void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override;

private:
    enum class Consent : uint8 {
        // 아직 묻지 않았다.
        NotAsked,
        Asked,
        Given
    };

    // 차이를 구해 심는다. 먼저 물어야 하면 묻고 돌아온다.
    void Plant() noexcept;
    // change가 낸 결과를 되돌리기 하나로 남긴다. 바꿀 것이 없으면 기록하지 않는다.
    template <class Change>
    Result<FoliageStrokeOutcome> Record(Change&& change) noexcept;
    void End(FoliageSpawnReport& report) noexcept;
    void Fail(ErrorCode error) noexcept;

    World& world_;
    editor::TransactionHistory& history_;
    FoliageTypeOpener& opener_;
    FoliageSpawnWatcher& watcher_;
    Delegate<bool()> canEditLevel_;
    Delegate<WorkerScheduler*()> workers_;
    FoliageEditorSink sink_;
    FoliageInstanceSearch search_;
    // job_이 빌린다.
    UniquePtr<FoliageSpawnAssets> assets_;
    Optional<FoliageSpawnJob> job_;
    Consent consent_ = Consent::NotAsked;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
