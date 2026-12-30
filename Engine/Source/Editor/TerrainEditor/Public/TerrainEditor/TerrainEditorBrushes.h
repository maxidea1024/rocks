#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <RenderBase/RenderNotices.h>
#include <Terrain/Brushes/TerrainBrushArea.h>
#include <Terrain/Brushes/TerrainBrushTarget.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainEditor/TerrainBrushFailure.h>
#include <TerrainEditor/TerrainBrushRunTimes.h>
#include <TerrainEditor/TerrainBrushStageStatus.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageRun.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageState.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStates.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks {

class TerrainBrushCodeSource;
class TerrainBrushRenderer;
class TerrainInfo;
class TerrainPaintLayerSource;
class TerrainWorldSubsystem;
class World;

namespace editor {
class TransactionHistory;
} // namespace editor

// 편집 World 하나의 스크립트 brush를 그려 그 결과를 지형에 넣는다(Docs/Design/Terrain 18.6절,
// 18.7절). 낡은 단을 아래 layer부터 하나씩 돌린다: 입력을 올리고, brush를 부르고, 결과를 읽어
// component에 적고, 병합을 예약한다. TerrainEditorMerge가 쥐고 부른다.
//
// 사용 예(TerrainEditorMerge의 프레임):
//   if (brushes.Check()) { ... 예약을 처리한다 ... }
//   if (brushes.Advance()) { ... 다음 프레임에 처리한다 ... }
//
// 수명: World, 기록부, 칠 layer 소스를 빌리고 모두보다 먼저 부순다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorBrushes {
public:
    TerrainEditorBrushes(World& world, editor::TransactionHistory& history,
                         TerrainPaintLayerSource& paintLayers) noexcept;
    ~TerrainEditorBrushes() noexcept;

    TerrainEditorBrushes(const TerrainEditorBrushes&) = delete;
    TerrainEditorBrushes& operator=(const TerrainEditorBrushes&) = delete;

    // 그리는 쪽을 정한다. null이면 돌리지 않고 낡음만 적는다. 도는 단은 버린다. renderer는 다른
    // 것으로 바꾸거나 이 객체가 끝날 때까지 살아 있어야 한다.
    void SetRenderer(TerrainBrushRenderer* renderer) noexcept;

    // 스크립트 코드의 해시를 주는 쪽을 정한다. null이면 코드가 바뀐 것을 모른다. 수명은 위와 같다.
    void SetCodeSource(const TerrainBrushCodeSource* code) noexcept {
        code_ = code;
    }

    // 단과 brush의 상태를 읽어 저장된 결과와 견준다. 낡음을 적고, 단이 생기거나 없어진 component의
    // 병합을 예약한다. 예약했으면 참이다. 진행 중인 편집이 없을 때 부른다. 실패는 한 번만 Warning을
    // 남긴다.
    bool Check() noexcept;

    // 끝난 단의 결과를 넣거나 다음 단을 시작한다. 병합을 예약했으면 참이다. 열린 Transaction이나
    // 진행 중인 편집이 있으면 아무것도 하지 않는다. 할 일이 남은 동안 편집 World가 프레임을 잇게
    // 한다. 병합을 처리한 뒤에 프레임마다 부른다.
    bool Advance() noexcept;

    // 병합을 처리했다. 다음 Check나 Advance가 저장된 결과를 다시 견준다.
    void NoteMerged() noexcept {
        ++mergeCount_;
    }

    // 모든 단을 다시 그리게 한다. 실패한 단과, 상태를 읽지 못한 지형도 다시 한다. 다음 Advance부터
    // 돈다.
    void RequestAll() noexcept;

    // 단 하나를 RequestAll처럼 다시 그리게 한다. 그런 단이 없으면 아무 일도 없다.
    void RequestStage(const Guid& terrainGuid, const Guid& layer) noexcept;

    // 콘솔 명령 terrain.update_brushes를 불렀으면 RequestAll을 부른다. 프레임마다 부른다.
    void RunCommands() noexcept;

    // 실패한 단과 EditorTick, 상태를 읽지 못한 지형을 다시 해 보게 한다. 결과가 맞는 단은 그대로
    // 둔다.
    void RetryFailed() noexcept;

    // 스크립트 프로그램을 다시 불러왔다. 저장하지 않는 필드는 처음 값일 수 있으므로 모든 brush의
    // Initialize부터 다시 부르고, 실패한 것을 다시 해 본다(RetryFailed). 코드가 바뀐 단은 다음
    // Check가 상태로 찾는다.
    void NoteReloaded() noexcept;

    // 모든 brush의 CallEditorTick을 부른다. seconds는 앞 부름부터 지난 시간이다. 열린
    // Transaction이나 진행 중인 편집이 있으면 부르지 않고 지난 시간을 다음 부름에 더한다. 실패한
    // brush는 Warning을 한 번 남기고, NoteReloaded나 RetryFailed까지 부르지 않는다. Check 앞에서
    // 프레임마다 부른다.
    void TickBrushes(double seconds) noexcept;

    // 도는 단을 버리고 render target을 놓는다. 그 단은 다음 Advance가 처음부터 다시 한다. 편집
    // World가 멈출 때(Tryout) 부른다.
    void Cancel() noexcept;

    // Cancel하고 기억한 것을 모두 버린다.
    void Clear() noexcept;

    // 도는 단이 있거나 곧 돌릴 단이 있는지다.
    bool IsBusy() const noexcept;

    // 단의 지금 상태다. 지형의 상태를 읽지 못했으면 어느 layer든 Failed고 Failures에는 없다.
    TerrainBrushStageStatus StatusOf(const Guid& terrainGuid, const Guid& layer) const noexcept;

    // 지형의 brush를 읽지 못한 까닭이다. 읽었거나 아직 보지 않았으면 None이다.
    ErrorCode TerrainError(const Guid& terrainGuid) const noexcept;

    // StatusOf, TerrainError나 Failures의 답이 바뀔 때마다 오른다. 화면이 다시 읽을 때를 안다.
    // Check와 Advance를 부른 뒤에 본다.
    uint64 StatusSerial() const noexcept {
        return statusSerial_;
    }

    // 도는 단을 시작한 때(platform::MonotonicNanoseconds)다. 돌지 않으면 0이다.
    uint64 RunStartedAt() const noexcept {
        return run_.phase != Phase::Idle ? run_.startedAt : 0;
    }

    // 도는 단이 now(platform::MonotonicNanoseconds)까지 1초 넘게 걸리는지다. 화면이 알릴 때를
    // 정한다. 처음 쓰는 머티리얼의 셰이더를 컴파일하면 이렇다.
    bool IsRunSlow(uint64 now) const noexcept;

    // 마지막으로 결과를 넣은 단에 든 시간이다. 같은 값을 Debug 로그에도 적는다. 버리거나 실패한
    // 단은 들지 않는다.
    const TerrainBrushRunTimes& LastRun() const noexcept {
        return lastRun_;
    }

    // 지금 실패한 채인 단이다. 다시 그리는 동안에도 남고, 성공하거나 다시 해 보라고 하면 없어진다.
    Span<const TerrainBrushFailure> Failures() const noexcept {
        return failures_.View();
    }

private:
    static constexpr uint64 SlowRunNanoseconds = 1'000'000'000;

    // 단을 돌리지 않고 미루는 까닭이다.
    enum class Hold : uint8 {
        None,
        // 실패했다. 상태가 바뀌거나 요청이 오면 푼다.
        Failed,
        // 패치의 텍스처나 병합을 기다린다. 그것이 바뀌면 푼다.
        Input,
        // 장치를 잃었다. 연결을 새로 이으면 푼다.
        Device,
    };

    // 단 하나를 보는 상태다. 단의 순서는 상태(TerrainBrushStates)와 같다.
    struct Stage {
        Guid layer;
        // 다시 그려야 하는 종류다.
        TerrainMergeKind stale = TerrainMergeKind::None;
        bool isRequested = false;
        Hold hold = Hold::None;
        // 미룬 때의 값이다.
        TerrainBrushStageState holdState;
        uint64 holdSerial = 0;
        // 마지막으로 알린 실패다. 성공하거나 다시 해 보라고 하기 전에는 같은 것을 또 알리지 않는다.
        ObjectHandle toldBrush{};
        TerrainBrushFailureReason toldReason = TerrainBrushFailureReason::Input;
        ErrorCode toldError = ErrorCode::None;
        // StatusSerial이 마지막으로 센 상태다.
        TerrainBrushStageStatus shown = TerrainBrushStageStatus::Current;
    };

    // 지형과 병합의 번호다. 같으면 component의 행도 같다.
    struct Seen {
        uint64 serial = 0;
        uint64 components = 0;
        uint64 layers = 0;
        uint64 merges = 0;

        bool operator==(const Seen&) const noexcept = default;
    };

    // 지형 하나다.
    struct Member {
        Guid terrainGuid;
        TerrainBrushStates states;
        Array<Stage> stages{TerrainAllocator()};
        // 행을 견준 때의 값이다.
        ContentHash rowsKey;
        Seen rowsSeen;
        bool hasRows = false;
        // 상태나 행을 읽지 못한 까닭이다. None이 아니면 이 지형의 단을 돌리지 않고, 아래 값이
        // 달라질 때 다시 읽는다.
        ErrorCode failure = ErrorCode::None;
        Seen failureSeen;
        uint64 failureBrushes = 0;
        // 달라진 것이 없어도 다시 읽는다.
        bool retriesFailure = false;
        // StatusSerial이 마지막으로 센, 읽지 못한 상태다.
        bool showsFailure = false;
    };

    // brush에 Initialize를 부른 영역과, 그린 결과에 든 RequestUpdate의 횟수다.
    struct Brush {
        ObjectHandle object{};
        uint32 served = 0;
        bool isInitialized = false;
        // CallEditorTick이 실패했다.
        bool isTickFailed = false;
        TerrainBrushArea area;
    };

    // 같은 형식의 render target 한 쌍이다.
    struct Targets {
        RenderTargetRef first;
        RenderTargetRef second;
        int32 sizeX = 0;
        int32 sizeY = 0;
    };

    enum class Phase : uint8 {
        Idle,
        // 묶음이 끝나기를 기다린다.
        Drawing,
        // 묶음이 끝났다. 결과를 넣는다.
        Drawn,
    };

    struct Run {
        Phase phase = Phase::Idle;
        uint64 startedAt = 0;
        uint64 group = 0;
        bool isRequested = false;
        TerrainBrushStageRun work;
        // brush를 부른 직후의 상태다.
        TerrainBrushStageState state;
        Array<uint64> reads{TerrainAllocator()};
        // 대상의 순서다.
        Array<render::RenderBlob> images{TerrainAllocator()};
        // 부른 단의 brush다.
        Array<ObjectHandle> brushes{TerrainAllocator()};
        // brush가 하나뿐이면 그것이다.
        ObjectHandle onlyBrush{};
        ErrorCode error = ErrorCode::None;
        TerrainBrushRunTimes times;
    };

    // --- 견주기 ---
    void PruneMembers(const TerrainWorldSubsystem& subsystem) noexcept;
    void PruneBrushes(const TerrainWorldSubsystem& subsystem) noexcept;
    Member* FindMember(const Guid& terrainGuid) noexcept;
    const Member* FindMember(const Guid& terrainGuid) const noexcept;
    static Stage* FindStage(Member& member, const Guid& layer) noexcept;
    // 지형 하나의 상태를 읽고 행을 견준다. 병합을 예약했으면 참이다.
    bool CheckTerrain(const TerrainInfo& info) noexcept;
    // 단의 목록을 새 상태에 맞춘다. 남은 단의 요청과 미룸은 옮긴다.
    Result<void> SyncStages(Member& member) noexcept;
    // RequestUpdate를 부른 brush가 있는 단을 요청된 것으로 둔다.
    void NoteBrushRequests(Member& member) noexcept;
    // 행이나 병합이 달라졌으면 견준다. 병합을 예약했으면 참이다.
    bool CheckRows(Member& member) noexcept;
    // 되돌리기 등으로 더 돌릴 까닭이 없어진 단의 미룸과 실패를 거둔다.
    void ClearOldHold(Member& member, usize index) noexcept;
    void NoteFailure(Member& member, ErrorCode error) noexcept;
    Seen ReadSeen(const TerrainInfo& info) const noexcept;

    // --- 돌리기 ---
    // 돌릴 단인지다.
    bool IsRunnable(const Member& member, usize stage) const noexcept;
    uint64 HoldSerial(Hold hold) const noexcept;
    // 돌릴 가장 아래의 단이다. 없으면 거짓이다.
    bool Pick(usize& member, usize& stage) const noexcept;
    // 다음 단을 시작한다. 시작하지 못한 단은 미루고 다음 프레임에 다른 단을 고른다.
    void Start() noexcept;
    Result<void> EnsureTargets(TerrainBrushTarget kind, const TerrainBrushArea& area) noexcept;
    Targets& TargetsOf(TerrainBrushTarget kind) noexcept {
        return kind == TerrainBrushTarget::Height ? heights_ : weights_;
    }

    void ReleaseTargets() noexcept;
    // 묶음 하나를 열어 모든 대상의 요청을 넣고 닫는다. 실패하면 까닭을 failure에 적는다. 묶음은
    // 부르는 쪽이 버린다.
    bool DrawAll(TerrainBrushFailure& failure) noexcept;
    // 열린 묶음에 대상 하나의 요청을 넣는다. 실패는 위와 같다.
    bool DrawTarget(usize target, TerrainBrushFailure& failure) noexcept;
    // brush 하나를 부른다.
    ErrorCode CallBrush(ObjectHandle brush, usize target, const RenderTargetRef& input,
                        const RenderTargetRef& output) noexcept;
    void HandleDrawn(uint64 group, Result<void> result) noexcept;
    // 끝난 단의 결과를 넣는다. 병합을 예약했으면 참이다. 도는 동안 brush가 바뀌었으면 부른 때의
    // 상태로 넣고 낡은 채로 둔다. 단의 brush가 달라졌으면 버린다.
    bool Finish() noexcept;
    // 도는 단을 잊고, 요청이었으면 다시 요청해 둔다.
    void DropRun(bool keepsRequest) noexcept;
    void HoldStage(const Guid& terrainGuid, const Guid& layer, Hold hold,
                   const TerrainBrushStageState& state) noexcept;
    // 단을 실패로 두고 까닭을 한 번 알린다. hold가 다시 해 볼 때를 정한다. 다시 해 보아 같은
    // 까닭으로 또 실패하면 알리지 않는다. 스스로 바뀌는 brush는 프레임마다 다시 실패할 수 있다.
    void Fail(const TerrainBrushFailure& failure, const TerrainBrushStageState& state,
              Hold hold = Hold::Failed) noexcept;
    // brush들의 지금 RequestUpdate 횟수를 그린 것으로 적는다.
    void MarkServed(Span<const ObjectHandle> brushes) noexcept;
    const TerrainBrushFailure* FindFailure(const Guid& terrainGuid,
                                           const Guid& layer) const noexcept;
    void ClearFailure(const Guid& terrainGuid, const Guid& layer) noexcept;
    Brush* FindBrush(ObjectHandle object) noexcept;
    Result<Brush*> FindOrAddBrush(ObjectHandle object) noexcept;
    TerrainBrushStageStatus StageStatus(const Member& member, const Stage& stage) const noexcept;
    // 상태가 바뀐 단이 있으면 StatusSerial을 올린다.
    void NoteStatus() noexcept;
    void SetPending(bool isPending) noexcept;
    // 할 일이 생겼으면 화면이 가만히 있어도 편집 World가 프레임을 잇게 한다.
    void WakeForRequest() noexcept;
    void TickBrush(ObjectHandle object, double seconds) noexcept;

    World& world_;
    editor::TransactionHistory& history_;
    TerrainPaintLayerSource& paintLayers_;
    TerrainBrushRenderer* renderer_ = nullptr;
    const TerrainBrushCodeSource* code_ = nullptr;
    Array<Member> members_{TerrainAllocator()};
    Array<Brush> brushes_{TerrainAllocator()};
    Array<TerrainBrushFailure> failures_{TerrainAllocator()};
    Run run_;
    TerrainBrushRunTimes lastRun_;
    Targets heights_;
    Targets weights_;
    // 다음에 먼저 볼 지형이다.
    usize next_ = 0;
    uint64 mergeCount_ = 0;
    uint64 brushSerial_ = 0;
    uint64 statusSerial_ = 0;
    // 장치를 잃어 잇달아 버린 묶음의 수다.
    uint32 lostGroups_ = 0;
    // brush에 아직 알리지 않은 시간이다.
    double tickSeconds_ = 0.0;
    // 마지막으로 본 terrain.update_brushes의 횟수다.
    uint32 updateSerial_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
