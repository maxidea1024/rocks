#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <LevelAssets/LevelStreamingDriver.h>
#include <World/Streaming/StreamingSource.h>
#include <World/World.h>
#include <WorldStreaming/StreamingCellIndex.h>
#include <WorldStreaming/StreamingCellInfo.h>
#include <WorldStreaming/StreamingCellSelection.h>
#include <WorldStreaming/StreamingCellSource.h>
#include <WorldStreaming/StreamingCellState.h>
#include <WorldStreaming/StreamingCellTarget.h>
#include <WorldStreaming/WorldStreamingState.h>
#include <WorldStreaming/WorldStreamingStats.h>

namespace rocks {

class LevelLoader;
struct WorldLayerEntry;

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
                                                               private LevelStreamingDriver {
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

    const WorldStreamingStats& Stats() const noexcept {
        return stats_;
    }

private:
    void BeforeAdvance(World& world, const TickContext& context) noexcept override;
    void AfterAdvance(World& world, const TickContext& context) noexcept override;
    static void OnLevelChanged(void* owner, World& world, ObjectHandle level,
                               LevelChange change) noexcept;
    // 스크립트 재생성은 World 밖 객체를 다루지 못한다. 준비한 셀을 놓고 다음 판정에서 다시 읽는다.
    static bool OnRegenerationPrepare(void* owner, World& world) noexcept;

    // 주 Level의 설정과 셀 표로 판정을 시작한다. 스트리밍 레벨이 아니면 Idle로 남는다.
    void Start(World& world) noexcept;
    Result<void> Begin(World& world, ObjectHandle settings) noexcept;
    Result<void> ReadLayers(Span<const WorldLayerEntry> layers,
                            WorldLayerOperator layerOperator) noexcept;
    // 셀과 판정 결과를 비운다. 편입한 셀은 table_이 먼저 내린다.
    void Clear() noexcept;
    void SelectCells(World& world) noexcept;
    Result<void> CollectSources(World& world) noexcept;
    // 준비와 편입이 나눠 쓰는 프레임 시간에서 준비 몫을 공급자에 준다.
    void SplitFrameTime(World& world) noexcept;

    Allocator* allocator_ = nullptr;
    LevelLoader* loader_ = nullptr;
    WorldStreamingState state_ = WorldStreamingState::Idle;
    bool listening_ = false;
    // 주 Level이 사라져 셀을 내려야 한다. 레벨 알림 안에서는 World를 바꿀 수 없어 미룬다.
    bool stopping_ = false;
    // 셀을 한 번이라도 골랐다(selection_과 usedSources_가 뜻이 있다).
    bool selected_ = false;
    // 앞 판정이 실패했다. 되풀이되는 동안 경고는 한 번만 낸다.
    bool selectionFailed_ = false;
    // 앞 판정에서 뺀 소스 수다. 이보다 늘 때만 경고한다.
    uint32 rejectedSources_ = 0;
    // 이번 프레임에 쓸 수 있는 시간이다(0이면 한도 없음).
    uint64 frameNanoseconds_ = 0;
    uint64 (*clock_)(void* context) noexcept = nullptr;
    void* clockContext_ = nullptr;
    UniquePtr<StreamingCellSource> nextSource_;
    UniquePtr<StreamingCellSource> source_;
    StreamingCellIndex index_;
    // 셀마다 층 상태가 허락하는 상태다.
    Array<StreamingCellTarget> layerTargets_;
    StreamingCellSelection selection_;
    StreamingCellSelection nextSelection_;
    Array<StreamingSource> usedSources_;
    Array<StreamingSource> sources_;
    UniquePtr<detail::StreamingCellTable> table_;
    WorldStreamingStats stats_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::WorldStreamingSubsystem, ROCKS_WORLDSTREAMING_API)
