#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/FoliageTypeOpener.h"
#include "FoliagePlantedVolumes.h"
#include "FoliageSpawnNotifier.h"
#include "FoliageVolumeBlock.h"
#include "FoliageVolumeSpawner.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class WorkerScheduler;
class World;

namespace editor {

class TransactionHistory;
struct PanelServices;

} // namespace editor

// 편집 World 하나의 식생 볼륨을 다시 뿌리고 지우는 창구다(Docs/Design/Foliage 13.9절). 할 수 없는
// 까닭을 말하고, 여럿 가운데 되는 것만 골라 하고, 진행을 알림으로 보인다. 세부 정보의 단추와
// 명령이 함께 쓴다.
//
// 사용 예:
//   if (session.RespawnBlock(volumes) == FoliageVolumeBlock::None) { session.Respawn(volumes); }
//   session.Tick(); // 프레임마다
//
// 수명: 생성자의 인자를 모두 빌리고 그것들보다 먼저 없앤다. 없앨 때 도는 일을 그만둔다. 스레드:
// World의 게임 스레드 전용이다.
class FoliageVolumeSession {
public:
    struct Parts {
        World& world;
        editor::TransactionHistory& history;
        // 에셋의 편집하는 판을 연다. 비어 있지 않다.
        Delegate<Result<FoliageOpenType>(const AssetId&)> openType;
        // 지금 레벨을 고칠 수 있는지다. 비어 있지 않다.
        Delegate<bool()> canEditLevel;
        // 셸의 재료다. 비어 있지 않고 null을 주어도 된다.
        Delegate<const editor::PanelServices*()> shell;
        // FoliageVolumeSpawner::Parts의 것이다. 비어도 된다.
        Delegate<WorkerScheduler*()> workers;
        // 새 칸의 크기(cm)다. 비어 있지 않다.
        Delegate<int32()> gridSize;
    };

    explicit FoliageVolumeSession(Parts&& parts) noexcept;
    ~FoliageVolumeSession();

    FoliageVolumeSession(const FoliageVolumeSession&) = delete;
    FoliageVolumeSession& operator=(const FoliageVolumeSession&) = delete;

    // 기록부에 단다. 한 번만 부른다. 오류: 할당 실패.
    Result<void> Attach() noexcept;

    // actors 가운데 하나라도 다시 뿌릴 수 있으면 None이다. 아니면 첫 볼륨이 안 되는 까닭이다.
    FoliageVolumeBlock RespawnBlock(Span<const ObjectHandle> actors) noexcept;
    // actors 가운데 하나라도 지울 식생이 있으면 None이다. 아니면 그 까닭이다.
    FoliageVolumeBlock ClearBlock(Span<const ObjectHandle> actors) noexcept;

    // actors 가운데 되는 볼륨을 함께 다시 뿌리기 시작한다. 되는 것이 없으면 아무것도 하지 않는다.
    void Respawn(Span<const ObjectHandle> actors) noexcept;
    // actors 가운데 볼륨이 심은 식생을 지운다. 되는 것이 없으면 아무것도 하지 않는다.
    void Clear(Span<const ObjectHandle> actors) noexcept;

    bool IsRunning() const noexcept {
        return spawner_.IsRunning();
    }

    // 도는 일을 그만둔다. 도는 것이 없으면 아무것도 하지 않는다.
    void Cancel() noexcept;
    // 알림의 물음에 그러겠다고 답한다. 묻지 않았으면 아무것도 하지 않는다.
    void Continue() noexcept;
    // 편집 World의 프레임마다 부른다.
    void Tick() noexcept;

private:
    using VolumeCheck = FoliageVolumeBlock (FoliageVolumeSession::*)(ObjectHandle) noexcept;

    // 준 함수로 에셋을 연다.
    class Opener final : public FoliageTypeOpener {
    public:
        explicit Opener(Delegate<Result<FoliageOpenType>(const AssetId&)>&& open) noexcept;
        Result<FoliageOpenType> Open(const AssetId& type) noexcept override;

    private:
        Delegate<Result<FoliageOpenType>(const AssetId&)> open_;
    };

    // 볼륨의 상자마다 타일의 경계를 보일지 맞춘다.
    void UpdateTiles() noexcept;
    // spawner의 타일의 크기(cm)다. 읽을 수 없거나 틀린 값이면 0이다.
    float TileSizeOf(const AssetId& spawner) noexcept;

    // 볼륨과 상관없이 시작할 수 없는 까닭이다.
    FoliageVolumeBlock StartBlock() const noexcept;
    FoliageVolumeBlock CheckRespawn(ObjectHandle actor) noexcept;
    FoliageVolumeBlock CheckClear(ObjectHandle actor) noexcept;
    // actors 가운데 check가 None인 것을 out(null이 아니면)에 담는다. 하나라도 있으면 None이다.
    // out에 담지 못하면 아무것도 담지 않는다.
    FoliageVolumeBlock Choose(Span<const ObjectHandle> actors, VolumeCheck check,
                              Array<ObjectHandle>* out) noexcept;

    World& world_;
    editor::TransactionHistory& history_;
    Delegate<bool()> canEditLevel_;
    Delegate<int32()> gridSize_;
    Opener opener_;
    FoliagePlantedVolumes planted_;
    FoliageSpawnNotifier notifier_;
    // 위의 둘을 빌린다.
    FoliageVolumeSpawner spawner_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
