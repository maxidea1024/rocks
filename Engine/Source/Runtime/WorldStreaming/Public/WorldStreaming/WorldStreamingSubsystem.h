#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <LevelAssets/LevelStreamingDriver.h>
#include <Object/AssetId.h>
#include <World/Streaming/IStreamingCellLocator.h>
#include <World/Streaming/StreamingBlockScope.h>
#include <World/Streaming/StreamingSource.h>
#include <World/Streaming/WorldLayerOperator.h>
#include <World/Streaming/WorldLayerState.h>
#include <World/Streaming/WorldStreamingMode.h>
#include <World/World.h>
#include <WorldStreaming/IStreamingCellHold.h>
#include <WorldStreaming/StreamingCellIndex.h>
#include <WorldStreaming/StreamingCellInfo.h>
#include <WorldStreaming/StreamingCellSelection.h>
#include <WorldStreaming/StreamingCellSource.h>
#include <WorldStreaming/StreamingCellState.h>
#include <WorldStreaming/StreamingCellTarget.h>
#include <WorldStreaming/StreamingPerformance.h>
#include <WorldStreaming/StreamingReadiness.h>
#include <WorldStreaming/WorldLayerChange.h>
#include <WorldStreaming/WorldLayerStates.h>
#include <WorldStreaming/WorldStreamingState.h>
#include <WorldStreaming/WorldStreamingStats.h>

namespace rocks {

class LevelLoader;
class StringBuilderBase;

namespace detail {
class StreamingCellTable;
} // namespace detail

// 게임 World의 주 Level이 스트리밍 레벨이면 스트리밍 소스 둘레의 셀을 읽어 편입하고, 벗어난 셀을
// 내린다(UE UWorldPartitionSubsystem·UWorldPartitionStreamingPolicy — Docs/Design/WorldStreaming
// 4장). 소스는 World::AddStreamingSourceProvider로 등록한 것을 쓴다(PlayerController는 스스로
// 등록한다). 주 Level이 스트리밍 레벨이 아니면 아무 일도 하지 않는다.
//
// 판정과 편입은 World Tick의 EngineStage::LevelStreaming에서 한다. 그래서 같은 프레임에 움직인
// 플레이어의 자리를 본다. 일시정지 중에는 새로 고르거나 내리지 않고, 걸린 준비와 편입만 끝낸다.
//
// WorldStreaming 모듈이 시작하면 World Subsystem catalog에 올라간다. 직접 만드는 World는
// LevelLoader와 함께 넣는다:
//   config.worldSubsystems.TryPushBack(LevelLoader::Type());
//   config.worldSubsystems.TryPushBack(WorldStreamingSubsystem::Type());
//
// 사용 예(셀 상태 보기):
//   auto* streaming = world.GetSubsystem<WorldStreamingSubsystem>();
//   for (uint32 cell = 0; cell < streaming->Cells().Size(); ++cell) {
//       if (streaming->CellState(cell) == StreamingCellState::Failed) {
//           const ErrorCode error = streaming->CellError(cell);
//       }
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_WORLDSTREAMING_API WorldStreamingSubsystem final : public WorldSubsystem,
                                                               private LevelStreamingDriver,
                                                               private IStreamingCellLocator {
public:
    explicit WorldStreamingSubsystem(Allocator& allocator) noexcept;
    ~WorldStreamingSubsystem() override;
    WorldStreamingSubsystem(const WorldStreamingSubsystem&) = delete;
    WorldStreamingSubsystem& operator=(const WorldStreamingSubsystem&) = delete;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "WorldStreaming", 게임·Tryout World 전용,
    // LevelLoader에 의존).
    static WorldSubsystemType Type() noexcept;

    // LevelLoader에 자기를 단다. 오류: 다른 스트리밍 정책이 이미 있으면 AlreadyExists, 할당 실패.
    Result<void> Initialize(World& world) noexcept override;
    // 걸린 준비를 거두고 준비한 셀을 놓는다. 편입한 셀은 World 종료가 정리한다.
    void Deinitialize(World& world) noexcept override;
    // 편입해 둔 맵의 셀 표와 층을 Actor의 BeginPlay보다 먼저 연다. 그래서 Actor는 시작할 때 층을
    // 바꿀 수 있다. 셀은 첫 판정부터 읽는다.
    void OnWorldBeginPlay(World& world) noexcept override;
    // 편입해 둔 맵의 셀 표와 층을 지금 연다. 이미 열었거나 스트리밍을 시작할 맵이 없으면 아무 일도
    // 없다. 앞 맵의 셀을 아직 내리는 중이면 다음 판정이 연다. Subsystem의 BeginPlay 순서는 정해져
    // 있지 않으므로, 자기 OnWorldBeginPlay에서 층을 쓰는 Subsystem이 먼저 부른다.
    //
    // 사용 예:
    //   streaming->OpenMap(world);
    //   auto set = streaming->SetLayerState(nightLayer, WorldLayerState::Activated);
    void OpenMap(World& world) noexcept;

    // 다음에 시작하는 맵 하나의 셀을 source에서 읽는다(쿠킹한 맵이 아닌 것을 스트리밍하는
    // Tryout·시험). 주 Level을 편입하기 전에 준다. 다시 부르면 앞의 것을 바꾼다. 오류: 빈 source
    // InvalidArgument.
    //
    // 사용 예:
    //   (void)streaming->UseCellSource(Move(source));
    //   auto adopted = AdoptPreparedLevel(world, Move(map));   // options.main
    Result<void> UseCellSource(UniquePtr<StreamingCellSource> source) noexcept;

    // 편입 시간을 재는 시계(ns, 단조)다. null이면 platform::MonotonicNanoseconds다. context는 다시
    // 바꾸거나 World가 끝날 때까지 산다.
    void SetClock(uint64 (*clock)(void* context) noexcept, void* context) noexcept;

    WorldStreamingState State() const noexcept {
        return state_;
    }

    // 스트리밍하는 맵의 셀 표다. 시작하기 전이거나 Failed면 비어 있다. 셀 번호는 이 표의 원소
    // 번호다.
    Span<const StreamingCellInfo> Cells() const noexcept {
        return index_.Cells();
    }

    // cell의 지금 상태와 마지막 판정이 바란 상태다. 표 밖의 번호면 Unloaded다.
    StreamingCellState CellState(uint32 cell) const noexcept;
    StreamingCellTarget CellTarget(uint32 cell) const noexcept;
    // cell이 Failed면 그 오류, 아니면 None이다.
    ErrorCode CellError(uint32 cell) const noexcept;
    // cell이 Activated면 편입한 Level, 아니면 null이다.
    ObjectHandle CellLevel(uint32 cell) const noexcept;

    // cell에 층 상태, 스트리밍 방식, SetHlodCellsEnabled가 허락하는 가장 높은 상태다. 소스는 보지
    // 않는다. 표 밖의 번호면 Unloaded다.
    StreamingCellTarget CellLayerTarget(uint32 cell) const noexcept;
    // cell을 더 바라지 않지만 IStreamingCellHold가 남겨 두었는지다.
    bool IsCellHeld(uint32 cell) const noexcept;

    // 편입한 셀을 내리기 전에 물어볼 쪽을 단다(Docs/Design/Hlod 6.4절). null이면 뗀다. hold는 뗄
    // 때까지 산다. 게임이 부탁한 기다리기(StreamingBlockScope::AllCells)와 스트리밍 멈춤, 다시
    // 올리기를 부탁받은 셀은 묻지 않는다. 오류: 이미 다른 것이 있으면 AlreadyExists, 스트리밍이
    // 도는 동안 달면 Busy(시작 알림을 놓친다).
    //
    // 사용 예(WorldStreaming에 의존하는 Subsystem의 Initialize):
    //   auto attached = world.GetSubsystem<WorldStreamingSubsystem>()->SetCellHold(this);
    Result<void> SetCellHold(IStreamingCellHold* hold) noexcept;

    // 거짓이면 먼 셀을 대신 그리는 셀(StreamingCellInfo::hlod)을 바라지 않는다. 기본은 참이고 맵이
    // 바뀌어도 남는다. 셀은 다음 판정부터 따른다.
    void SetHlodCellsEnabled(bool enabled) noexcept;

    // layer의 실행 상태를 정한다(UE UDataLayerManager::SetDataLayerRuntimeState). recursive면 자손
    // 층도 모두 바꾼다. 셀은 다음 판정부터 따른다. 층의 실효 상태(자기와 조상 가운데 가장 낮은
    // 상태)가 바뀌면 listener에 알린다. 오류: 스트리밍하는 맵이 없으면 Unsupported, World가
    // BeginPlay하기 전이면 NotReady(State가 Starting), 맵에 없는 층 NotFound, Editor 종류의 층이나
    // 범위 밖 상태 InvalidArgument, 할당 실패. 실패하면 상태는 그대로다.
    //
    // 사용 예(밤 층 켜기):
    //   auto* streaming = world.GetSubsystem<WorldStreamingSubsystem>();
    //   (void)streaming->SetLayerState(nightLayer, WorldLayerState::Activated, false);
    Result<void> SetLayerState(AssetId layer, WorldLayerState state, bool recursive) noexcept;
    // layer에 정한 상태와 실효 상태다. 오류는 SetLayerState와 같다.
    Result<WorldLayerState> GetLayerState(AssetId layer) const noexcept;
    Result<WorldLayerState> GetEffectiveLayerState(AssetId layer) const noexcept;

    // 층의 실효 상태가 바뀔 때 더한 순서로 부를 listener를 더한다·지운다(UE
    // OnDataLayerInstanceRuntimeStateChanged). listener 안의 SetLayerState는 되고, 그 알림은 지금
    // 알림이 끝난 뒤 나간다. 맵을 시작할 때의 상태는 알리지 않는다. owner는 뺄 때까지 산다. 오류:
    // null listener InvalidArgument, 이미 있음 AlreadyExists, 없음 NotFound, listener 안 Busy, 할당
    // 실패.
    //
    // 사용 예:
    //   static void OnLayer(void* owner, WorldStreamingSubsystem&,
    //                       const WorldLayerChange& change) noexcept {
    //       static_cast<Weather*>(owner)->LayerChanged(change.layer, change.current);
    //   }
    //   (void)streaming->AddLayerListener(&OnLayer, &weather);
    Result<void> AddLayerListener(WorldLayerListener listener, void* owner) noexcept;
    Result<void> RemoveLayerListener(WorldLayerListener listener, void* owner) noexcept;

    // sources가 고르는 셀이 모두 바라는 상태에 이르렀는지다(UE IsStreamingCompleted). Loaded를
    // 바라면 Activated인 셀도 이른 것이다. 위치와 무관한 셀은 층 상태만큼 늘 본다. 등록된 제공자의
    // 소스는 보지 않고, 셀을 읽기 시작하지도 않는다. Failed인 셀이 있으면 거짓이다(CellError로
    // 원인을 본다). 읽지 못한 HLOD 셀은 먼 그림일 뿐이라 없는 것으로 본다. 스트리밍하는 맵이 없으면
    // 참, 첫 판정 전이거나 맵이 Failed면 거짓이다. 오류: 위치·회전·속도가 잘못된 소스
    // InvalidArgument, 할당 실패.
    //
    // 사용 예(순간 이동 전 목적지 확인. 목적지를 읽게 하는 것은 등록한 제공자다):
    //   StreamingSource target(allocator);
    //   target.location = destination;
    //   auto ready = streaming->IsStreamingCompleted(Span<const StreamingSource>(&target, 1));
    //   if (ready && ready.Value()) { ... }
    Result<bool> IsStreamingCompleted(Span<const StreamingSource> sources) const noexcept;
    // IsStreamingCompleted와 같은 것을 셀 수로 준다: 진행률을 보이거나, 실패한 셀 때문에 더
    // 기다려도 소용없는지 가른다. 오류는 IsStreamingCompleted와 같다.
    //
    // 사용 예:
    //   auto ready = streaming->QueryStreaming(Span<const StreamingSource>(&target, 1));
    //   if (ready && ready.Value().failedCells != 0) { ... 목적지를 포기한다 ... }
    Result<StreamingReadiness> QueryStreaming(Span<const StreamingSource> sources) const noexcept;
    // layer에 든 셀이 지금 바라는 상태에 이르렀는지다. 소스가 고르지 않은 셀은 다 내려갔는지만
    // 본다. 층이나 스트리밍 방식을 바꾼 뒤 다음 판정까지는 기다리는 것으로 답한다. 실패한 셀은
    // 위치와 무관한 셀도 failedCells에 센다. IStreamingCellHold가 남겨 둔 셀은 다 내려간 것으로,
    // 읽지 못한 HLOD 셀은 없는 것으로 본다. 오류는 SetLayerState와 같다(할당 없음).
    //
    // 사용 예(밤 층이 다 들어온 뒤 화면을 밝힌다):
    //   auto night = streaming->QueryLayer(nightLayer);
    //   if (night && night.Value().IsCompleted()) { ... }
    Result<StreamingReadiness> QueryLayer(AssetId layer) const noexcept;
    // 지금 스트리밍 방식(World::StreamingMode)과 등록된 제공자의 소스로 같은 것을 본다(UE
    // IsAllStreamingCompleted). 잘못된 소스는 판정과 같이 뺀다. 방식을 바꾼 뒤
    // 다음 판정까지는 거짓이다. 소스를 보지 않는 방식에서는 제공자를 부르지 않는다. 오류: 소스를
    // 모으는 중이면 Busy, 제공자의 오류, 할당 실패.
    Result<bool> IsAllStreamingCompleted() const noexcept;

    // 마지막 판정에서 셀이 소스를 얼마나 따라갔는지다. 바뀔 때마다 로그도 남긴다. 기다릴 수 있는
    // 소스와 격자(blockOnSlowStreaming)의 셀이 Critical 이상이면 그 프레임 끝에 셀을 기다린다(CVar
    // world_streaming.block_on_slow로 끈다).
    StreamingPerformance Performance() const noexcept {
        return performance_;
    }

    // 지금 상태를 사람이 읽을 여러 줄로 out 뒤에 붙인다: 상태별 셀 수, 소스, 층, 바라거나 읽은 셀.
    // 콘솔 명령 world_streaming.dump가 가장 나중에 만든 스트리밍 World의 것을 쓴다. 오류: World에
    // 달리기 전 NotReady, 할당 실패.
    Result<void> Describe(StringBuilderBase& out) const noexcept;

    const WorldStreamingStats& Stats() const noexcept {
        return stats_;
    }

private:
    void BeforeAdvance(World& world, const TickContext& context) noexcept override;
    void AfterAdvance(World& world, const TickContext& context) noexcept override;
    // World::AppendStreamingCellLevels의 답이다.
    Result<void> AppendCellLevelsAt(const Vec3d& place,
                                    Array<ObjectHandle>& out) const noexcept override;
    static void OnLevelChanged(void* owner, World& world, ObjectHandle level,
                               LevelChange change) noexcept;
    // 스크립트 재생성은 World 밖 객체를 다루지 못한다. 준비한 셀을 놓고 다음 판정에서 다시 읽는다.
    static bool OnRegenerationPrepare(void* owner, World& world) noexcept;
    // World::RequestLevelReload의 부탁이다. 셀 Level이면 다음 판정이 내렸다 다시 올린다.
    static bool OnReload(void* owner, World& world, ObjectHandle level) noexcept;

    // World::IsLoadSettled의 답이다.
    static bool IsLoadSettled(void* owner, World& world, StringBuilderBase* waiting) noexcept;
    // 지금 소스로 새로 고른 셀이 모두 바라는 상태에 이르렀거나 실패했는지다. 아니면
    // waiting에(null이 아니면) 남은 셀의 이름을 셋까지 적는다.
    Result<bool> HasSettled(StringBuilderBase* waiting) const noexcept;
    // 지금 스트리밍 방식과 등록된 제공자의 소스로 셀을 새로 고른다. 잘못된 소스는 뺀다.
    Result<void> ChooseNow(StreamingCellSelection& selection) const noexcept;

    // 주 Level이 셀로 나눠 스트리밍하는 레벨인지다. 오류: 설정을 읽지 못함.
    Result<bool> StreamsMainLevel(World& world) const noexcept;
    // World::BlockTillStreamed의 처리다.
    static void OnBlock(void* owner, World& world, StreamingBlockScope scope) noexcept;
    void Block(World& world, StreamingBlockScope scope) noexcept;
    // 미뤄 둔 멈춤과 시작을 처리한다.
    void UpdateState(World& world) noexcept;
    void RatePerformance(World& world) noexcept;
    // 설정 문맥이 없는 World면 아무것도 하지 않는다.
    Result<void> AddDumpCommand(World& world) noexcept;
    void RemoveDumpCommand(World& world) noexcept;
    Result<void> DescribeLayers(StringBuilderBase& out) const noexcept;
    Result<void> DescribeCell(uint32 cell, StringBuilderBase& out) const noexcept;
    // CVar world_streaming.draw가 켜졌으면 이번 프레임의 셀과 소스를 그린다.
    void DrawDebug(World& world) const noexcept;
    // Initialize가 단 것을 모두 뗀다.
    void Detach(World& world) noexcept;

    // 주 Level의 설정과 셀 표로 판정을 시작한다. 스트리밍 레벨이 아니면 Idle로 남는다.
    void Start(World& world) noexcept;
    Result<void> Begin(World& world, ObjectHandle settings) noexcept;
    // 셀마다 층 상태와 스트리밍 방식이 허락하는 상태를 다시 정한다.
    void RefreshLayerTargets() noexcept;
    // 층 상태를 보고 바꿀 수 있는지다.
    Result<void> CheckLayers() const noexcept;
    void NotifyLayerChanges() noexcept;
    // selection이 바라는 셀이 모두 그 상태인지다.
    bool HasReached(const StreamingCellSelection& selection) const noexcept;
    // 읽지 못한 HLOD 셀인지다. 완료 질의는 이런 셀을 세지 않는다.
    bool IsLostHlodCell(uint32 cell) const noexcept;
    // selection이 바라는 셀 하나가 그 상태인지다.
    bool HasReached(const StreamingCellSelection& selection, uint32 cell) const noexcept;
    Result<void> Choose(StreamingCellSelection& selection,
                        Span<const StreamingSource> sources) const noexcept;
    // 셀과 판정 결과를 비운다. 편입한 셀은 table_이 먼저 내린다.
    void Clear() noexcept;
    // selection이 바라는 셀 가운데 그 상태에 이르지 못한 것이 있는지다(Failed는 끝난 것이다).
    bool HasUnfinishedCells(const StreamingCellSelection& selection) const noexcept;
    bool IsUnfinished(const StreamingCellSelection& selection, uint32 cell) const noexcept;
    void AppendUnfinishedCells(const StreamingCellSelection& selection,
                               StringBuilderBase& out) const noexcept;
    // mayReuse면 바뀐 것과 덜 끝난 셀이 없을 때 앞 판정을 그대로 쓴다.
    void SelectCells(World& world, bool mayReuse) noexcept;
    Result<void> CollectSources(World& world) noexcept;
    // 준비와 편입이 나눠 쓰는 프레임 시간에서 준비 몫을 공급자에 준다.
    void SplitFrameTime(World& world) noexcept;

    Allocator* allocator_ = nullptr;
    LevelLoader* loader_ = nullptr;
    World* world_ = nullptr;
    WorldStreamingState state_ = WorldStreamingState::Idle;
    bool blocking_ = false;
    bool locating_ = false;
    bool hlodEnabled_ = true;
    IStreamingCellHold* hold_ = nullptr;
    StreamingPerformance performance_ = StreamingPerformance::Good;
    // 주 Level이 사라져 셀을 내려야 한다. 레벨 알림 안에서는 World를 바꿀 수 없어 미룬다.
    bool stopping_ = false;
    // 셀을 한 번이라도 골랐다(selection_과 usedSources_가 뜻이 있다).
    bool selected_ = false;
    // 앞 판정이 실패했다. 되풀이되는 동안 경고는 한 번만 낸다.
    bool selectionFailed_ = false;
    // IsLoadSettled가 판정하지 못했다. 되풀이되는 동안 경고는 한 번만 낸다.
    bool settleFailed_ = false;
    // 앞 판정에서 뺀 소스 수다. 이보다 늘 때만 경고한다.
    uint32 rejectedSources_ = 0;
    // 이번 프레임에 쓸 수 있는 시간이다(0이면 한도 없음).
    uint64 frameNanoseconds_ = 0;
    uint64 (*clock_)(void* context) noexcept = nullptr;
    void* clockContext_ = nullptr;
    UniquePtr<StreamingCellSource> nextSource_;
    UniquePtr<StreamingCellSource> source_;
    StreamingCellIndex index_;
    WorldLayerStates layers_;
    WorldLayerOperator layerOperator_ = WorldLayerOperator::Or;
    struct LayerListenerEntry {
        WorldLayerListener listener = nullptr;
        void* owner = nullptr;
    };
    Array<LayerListenerEntry> layerListeners_;
    // listener를 부르는 중이다.
    bool notifyingLayers_ = false;
    // 셀마다 층 상태와 스트리밍 방식이 허락하는 상태다.
    Array<StreamingCellTarget> layerTargets_;
    // layerTargets_가 앞 판정 뒤에 바뀌었다.
    bool layerTargetsChanged_ = false;
    // 앞 판정의 스트리밍 방식이다.
    WorldStreamingMode mode_ = WorldStreamingMode::BySources;
    StreamingCellSelection selection_;
    StreamingCellSelection nextSelection_;
    Array<StreamingSource> usedSources_;
    Array<StreamingSource> sources_;
    UniquePtr<detail::StreamingCellTable> table_;
    WorldStreamingStats stats_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::WorldStreamingSubsystem, ROCKS_WORLDSTREAMING_API)
