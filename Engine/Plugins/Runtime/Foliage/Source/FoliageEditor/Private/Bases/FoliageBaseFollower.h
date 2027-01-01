#pragma once

#include "../Selection/FoliageSelectionState.h"
#include "FoliageBaseCopies.h"
#include "FoliageBaseIndex.h"
#include "FoliageBasePlan.h"
#include "FoliageFollowHooks.h"
#include "FoliageGroundChanges.h"
#include "FoliageVolumeStarts.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/TransactionClosingListener.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>
#include <Terrain/World/TerrainHeightsChange.h>
#include <Terrain/World/TerrainReplacement.h>

namespace rocks {

class FoliageBaseEdit;
class TerrainWorldSubsystem;
class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 바닥이 움직이거나 복제되거나 지워지거나 지형의 높이가 바뀌면 그 위의 식생이 따라가게 한다
// (Docs/Design/Foliage 12장). Transaction을 닫기 직전에, 그 Transaction이 건드린 바닥만 본다. 고친
// 식생은 같은 Transaction에 들어가 되돌리기 한 번으로 함께 돌아온다. 식생 모드가 꺼져 있어도 한다.
//
// 식생 볼륨을 지우면 그것이 심은 식생도 같은 Transaction에서 지운다(13.9절).
//
// 기록 없이 움직인 바닥, 되돌리기와 다시 하기, 열 때 이미 어긋나 있던 바닥은 따라가지 않는다. 기록
// 없이 바뀐 땅은 다음 Tick에 기록 없이 따라간다.
//
// 수명: world와 history를 빌리고 둘보다 먼저 없앤다. 스레드: 게임 스레드 전용이다.
class FoliageBaseFollower final : public editor::TransactionListener,
                                  public editor::TransactionClosingListener {
public:
    // selection은 비어 있지 않다. hooks의 canWrite와 followsTerrain은 비어 있지 않다.
    FoliageBaseFollower(World& world, editor::TransactionHistory& history,
                        SharedPtr<FoliageSelectionState> selection,
                        FoliageFollowHooks&& hooks) noexcept;
    ~FoliageBaseFollower();

    FoliageBaseFollower(const FoliageBaseFollower&) = delete;
    FoliageBaseFollower& operator=(const FoliageBaseFollower&) = delete;

    // 기록부와 지형에 단다. 한 번만 부른다. 오류(달지 않는다): 할당 실패.
    Result<void> Attach() noexcept;

    // 편집 World의 프레임마다 부른다. 기록 없이 바뀐 땅에 식생을 붙인다. 누가 Transaction을 열고
    // 있으면 다음에 한다.
    void Tick() noexcept;

    void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override;
    void OnTransactionClosing(editor::TransactionHistory& history, uint64 id) noexcept override;

private:
    // 이 Transaction이 건드린 객체와 그 바깥 객체를 모두 out에 담는다.
    Result<void> CollectTouched(HashSet<ObjectHandle>& out) const noexcept;
    Result<void> Plan(const HashSet<ObjectHandle>& touched, FoliageBasePlan& out) noexcept;
    Result<void> PlanBase(const FoliageBaseCell& cell, const FoliageBaseStart& base,
                          bool hasCellMoved, const HashSet<ObjectHandle>& touched,
                          FoliageBasePlan& out) noexcept;
    // base의 사본마다 복사할 것을 더한다.
    Result<void> PlanCopies(const FoliageBaseCell& cell, const FoliageBaseStart& base,
                            const FoliageBaseCopies& copies, FoliageBasePlan& out) const noexcept;
    // component나 그것이 붙은 부모, 그 Actor 가운데 touched에 든 것이 있는지다.
    bool IsTouched(ObjectHandle component, const HashSet<ObjectHandle>& touched) const noexcept;
    // 지워진 지형 컴포넌트의 줄이다.
    Result<void> PlanTerrain(const FoliageRowKey& row, const Guid& terrain,
                             FoliageBasePlan& out) const noexcept;
    Result<void> Run(const FoliageBasePlan& plan) noexcept;
    // 식생을 고칠 수 없을 때 볼륨을 지웠으면, 심은 식생이 남았다고 로그에 적는다.
    void WarnAboutKeptPlants() const noexcept;

    TerrainWorldSubsystem* Terrains() const noexcept;
    void OnHeightsChanged(const TerrainHeightsChange& change) noexcept;
    void OnTerrainReplaced(const TerrainReplacement& change) noexcept;
    // 식생이 바뀐 땅을 changes대로 다시 붙인다. 바닥의 표는 지금 것으로 맞춘다.
    Result<void> SnapGrounds(FoliageBaseEdit& edit, const FoliageGroundChanges& changes,
                             bool removesOverHoles) noexcept;
    Result<void> SnapUnrecorded() noexcept;
    // 모든 칸의 식생이 마지막으로 바뀐 수다(FoliageCellComponent::BlockRevision). 지운 칸은 세지
    // 않는다.
    uint64 PlantRevision() const noexcept;
    // Transaction 하나 동안 모은 것을 버린다.
    void DropEdited() noexcept;

    World& world_;
    editor::TransactionHistory& history_;
    SharedPtr<FoliageSelectionState> selection_;
    FoliageFollowHooks hooks_;
    FoliageBaseIndex index_;
    FoliageVolumeStarts volumes_;
    // index_와 volumes_가 지금 열린 Transaction을 열 때의 것인지다.
    bool isReady_ = false;
    // 지금 열린 Transaction이 바꾼 땅과 바꿔 놓은 지형이다. 뒤의 것은 온 차례다.
    FoliageGroundChanges edited_;
    Array<TerrainReplacement> replacements_{FoliageAllocator()};
    // 레벨을 연 뒤로 기록 없이 바뀐 땅 모두다. 되돌리기가 식생을 그 전의 높이로 돌려놓으면 다시
    // 붙인다.
    FoliageGroundChanges unrecorded_;
    // unrecorded_를 다음 Tick에 붙인다.
    bool needsSnap_ = false;
    // 마지막으로 붙인 뒤에 되돌리기나 다시 하기가 있었다.
    bool wasReplayed_ = false;
    // 마지막으로 붙였을 때의 PlantRevision이다.
    uint64 snappedRevision_ = 0;
    DelegateHandle heightsHandle_;
    DelegateHandle replacedHandle_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
