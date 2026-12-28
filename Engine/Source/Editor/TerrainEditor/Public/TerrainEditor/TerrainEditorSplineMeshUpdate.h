#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineMeshIssue.h>

namespace rocks {

class TerrainSplineMeshBoxes;
class TerrainWorldSubsystem;
class World;
struct TerrainSplineMeshOutcome;

namespace editor {
class TransactionHistory;
} // namespace editor

// 편집 World 하나의 spline 메시를 지금 spline에 맞춰 둔다(Docs/Design/Terrain 8.13.6절). 요청은
// 지형 색인에 있다(TerrainWorldSubsystem::RequestSplineMeshUpdate). 지형의 자리나 region 격자처럼
// 요청 없이 메시를 낡게 하는 값은 Tick마다 스스로 살핀다.
//
// 메시는 spline에서 다시 구할 수 있어 되돌리기에 남기지 않는다. 그래서 열린 Transaction이나 끌기
// 안에서는 돌지 않고, 그것이 끝난 다음 Tick이 한다. 바뀐 Actor의 패키지는 저장할 것이 된다.
//
// 실패한 지형은 요청이 남는다. 같은 요청은 저장 전까지 다시 하지 않는다. 읽는 중인 메시가 있던
// 지형은 다 읽으면 다시 한다.
//
// 사용 예(편집 World 서비스):
//   merge->Tick();                       // spline layer가 먼저다
//   splineMeshes->Tick();
//   ...
//   merge->ProcessBeforeSave();
//   splineMeshes->ProcessBeforeSave(true);
//
// 수명: world, history, boxes를 빌린다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorSplineMeshUpdate final {
public:
    TerrainEditorSplineMeshUpdate(World& world, editor::TransactionHistory& history,
                                  TerrainSplineMeshBoxes& boxes) noexcept;

    TerrainEditorSplineMeshUpdate(const TerrainEditorSplineMeshUpdate&) = delete;
    TerrainEditorSplineMeshUpdate& operator=(const TerrainEditorSplineMeshUpdate&) = delete;

    // 낡은 메시를 맞추고 주인 없는 것을 없앤다. 할 일이 없으면 지형마다 해시 하나를 견주고 끝난다.
    // 지금 편집할 수 없으면 다음 Tick에 한다.
    void Tick() noexcept;

    // 저장 전에 남은 것을 끝낸다. 실패했던 것도 다시 한다. waitsForMeshes면 읽는 중인 메시를
    // 기다린다. 자동 저장의 사본은 사용자를 멈추지 않으므로 끈다. 남은 것이 있으면 Warning을 남기고
    // 옛 메시가 저장된다.
    void ProcessBeforeSave(bool waitsForMeshes) noexcept;

    // 에셋 패키지가 바뀌었다(비면 모두). 그 상자를 쓴 적이 있으면 모든 지형을 다시 맞춘다.
    void PackagesChanged(Span<const AssetId> packages) noexcept;

    // 지형의 마지막 갱신에서 나온 문제다. 다음 갱신까지 유효하다.
    Span<const TerrainSplineMeshIssue> Issues(const Guid& terrainGuid) const noexcept;

    // 지형의 마지막 갱신이 실패해 메시가 spline과 다른지다.
    bool HasFailed(const Guid& terrainGuid) const noexcept;

    // 읽는 중인 메시를 기다리는지다.
    bool IsWaiting(const Guid& terrainGuid) const noexcept;

private:
    // 지형 하나의 마지막 갱신이다.
    struct State {
        Guid terrainGuid;
        // 마지막으로 본 TerrainSplineMeshUpdate::OwnerKey다. 비어 있으면 아직 보지 못했다.
        Optional<ContentHash> ownerKey;
        // 다시 하지 않을 요청 번호다. 0이면 없다.
        uint64 attempted = 0;
        bool hasFailed = false;
        bool isWaiting = false;
        Array<TerrainSplineMeshIssue> issues{TerrainAllocator()};
    };

    const State* FindState(const Guid& terrainGuid) const noexcept;
    Result<State*> FindOrAddState(const Guid& terrainGuid) noexcept;

    // 색인에 없는 지형의 기억을 버리고, 주인의 값이 바뀐 지형의 갱신을 요청한다.
    void WatchOwners(TerrainWorldSubsystem& subsystem) noexcept;

    // 할 일이 있는지다. 메시를 가질 수 없는 지형의 요청은 여기서 지운다.
    bool Check(TerrainWorldSubsystem& subsystem) noexcept;

    // 주인 없는 것을 없앨 차례인지다. 없애지 못한 것은 그 수가 바뀔 때까지 다시 하지 않는다.
    bool HasOrphans(const TerrainWorldSubsystem& subsystem) const noexcept;

    bool IsDue(const TerrainWorldSubsystem& subsystem, const Guid& terrainGuid) const noexcept;

    // 지금 World를 편집할 수 있는지다.
    bool CanProcess() const noexcept;

    // 기록 없는 구간을 열고 남은 것을 모두 한다. where는 로그에 쓴다.
    void Process(TerrainWorldSubsystem& subsystem, const char* where) noexcept;
    void RemoveOrphans(const TerrainWorldSubsystem& subsystem) noexcept;
    void Update(TerrainWorldSubsystem& subsystem, const Guid& terrainGuid) noexcept;

    // 새로 생긴 문제를 로그에 남기고 기억한다.
    static void Report(State& state, TerrainSplineMeshOutcome& outcome) noexcept;

    World& world_;
    editor::TransactionHistory& history_;
    TerrainSplineMeshBoxes& boxes_;
    Array<State> states_{TerrainAllocator()};
    uint64 seenReady_ = 0;
    // 주인 없는 것을 없애지 못했을 때의 Actor 수다. 0이면 실패한 적이 없다.
    usize failedOrphans_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
