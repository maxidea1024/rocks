#pragma once

#include "HlodStandInState.h"
#include "HlodTransitionSettings.h"
#include "HlodTransitionStats.h"
#include "IHlodTransitionHost.h"

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <WorldStreaming/StreamingCellInfo.h>

namespace rocks::detail {

// 셀이 오르내릴 때 어느 대신을 보일지, 내려갈 셀을 언제까지 남길지 정한다(Docs/Design/Hlod
// 6.1–6.6절).
//
// 셀은 편입해 그릴 것이 준비됐거나, 든 대신의 소스 셀이 모두 덮였으면 덮인 것이다. 대신은 소스 셀이
// 덮였을 때만 숨는다. 바뀐 셀에서 시작해 달라지는 대신만 고친다.
//
// 대신의 번호는 셀 번호 순, 그 안에서 StreamingCellInfo::hlodSources 순이다. 시각(now)은 줄지 않는
// 실제 시간(ns)이다. host는 이것보다 오래 산다. 스레드: 게임 스레드 전용이다.
class ROCKS_HLOD_API HlodTransition {
public:
    static constexpr uint32 NoStandIn = NumericLimits<uint32>::Max();

    HlodTransition(Allocator& allocator, IHlodTransitionHost& host) noexcept;

    // 셀 표로 대신의 표를 만든다. 편입한 셀은 없다. 뒤의 함수가 할당에 실패하지 않게 자리를 모두
    // 확보한다. 오류: 소스 셀이 자기 셀보다 앞이 아니면 CorruptData, 할당 실패. 실패하면 비어 있다.
    Result<void> Start(Span<const StreamingCellInfo> cells) noexcept;
    // 표를 버린다. 대신의 상태는 알리지 않는다.
    void Clear() noexcept;

    // enabled가 바뀌면 편입된 대신의 상태를 바로 바꾼다.
    void SetSettings(const HlodTransitionSettings& settings, uint64 now) noexcept;

    uint32 StandInCount() const noexcept {
        return static_cast<uint32>(standIns_.Size());
    }

    // cell에 든 actor의 대신 번호다. 없으면 NoStandIn이다.
    uint32 FindStandIn(uint32 cell, const Guid& actor) const noexcept;
    HlodStandInState State(uint32 standIn) const noexcept;
    // cell을 대신하는 것이 있는지다. 없으면 셀의 준비를 물을 까닭이 없다.
    bool HasStandIns(uint32 cell) const noexcept;
    bool IsCovered(uint32 cell) const noexcept;

    // 편입하는 셀에 대신의 Actor가 있다. 보일지를 바로 정해 알린다. 그 셀의 FinishAdoption보다 먼저
    // 부른다.
    void AttachStandIn(uint32 standIn, uint64 now) noexcept;
    // 대신의 Actor가 World에서 사라졌다. 알리지 않는다.
    void DetachStandIn(uint32 standIn) noexcept;
    // cell을 편입했다. components는 준비를 기다릴 렌더 Component다(HLOD 셀이면 Shown인 대신의 것).
    void FinishAdoption(uint32 cell, Array<ObjectHandle>&& components, uint64 now) noexcept;
    // 편입했던 cell이 내려간다. 그 셀의 대신을 모두 떼고, 그 셀을 대신하는 것을 보인다. 편입을
    // 알리지 않은 셀이면 아무 일도 없다.
    void RemoveCell(uint32 cell, uint64 now) noexcept;

    // 더 바라지 않는 편입된 cell을 이번에는 남겨 둘지다. 이어받을 대신의 준비를 시작한다.
    bool ShouldHold(uint32 cell) noexcept;
    // 프레임의 내리기와 편입이 끝났다. 끝난 준비를 반영하고, 아무 셀도 기다리지 않는 준비를
    // 그만둔다.
    void Advance(uint64 now, bool paused) noexcept;

    // 보이기로 한 대신이 모두 준비됐거나 상한이 지났는지다.
    bool IsSettled(uint64 now) const noexcept;

    // 이어받을 대신을 기다리며 남겨 둔 셀 수다.
    uint32 HeldCells() const noexcept {
        return static_cast<uint32>(holds_.Size());
    }

    const HlodTransitionStats& Stats() const noexcept {
        return stats_;
    }

private:
    struct StandIn {
        Guid actor;
        // 든 HLOD 셀과 대신하는 셀이다.
        uint32 cell = 0;
        uint32 source = 0;
        HlodStandInState state = HlodStandInState::Hidden;
        bool attached = false;
        // 이 프레임에 ShouldHold가 준비를 물었다.
        bool asked = false;
        // prepared_에 있는지다.
        bool listed = false;
        // Shown이 된 시각이다.
        uint64 shownAt = 0;
    };

    struct Cell {
        // standIns_에서 이 셀에 든 대신의 구간이다.
        uint32 firstStandIn = 0;
        uint32 standInCount = 0;
        // replacements_에서 이 셀을 대신하는 것의 구간이다.
        uint32 firstReplacement = 0;
        uint32 replacementCount = 0;
        // 든 대신 가운데 소스 셀이 덮이지 않은 것이다.
        uint32 uncoveredSources = 0;
        bool adopted = false;
        // 편입했고 그릴 것이 준비됐거나 상한이 지났다. 내려갈 때까지 그대로다.
        bool settled = false;
        bool covered = false;
        // 이 프레임에 ShouldHold가 물었다.
        bool asked = false;
        // holds_에 있는지다.
        bool held = false;
    };

    // 준비를 기다리는 올라온 셀이다.
    struct Arrival {
        explicit Arrival(Allocator& allocator) noexcept : components(allocator) {
        }

        uint32 cell = 0;
        uint64 startedAt = 0;
        // components에서 아직 준비되지 않은 첫 원소다.
        usize next = 0;
        Array<ObjectHandle> components;
    };

    // 남겨 둔 셀과 기다린 시간이다.
    struct Hold {
        uint32 cell = 0;
        // 처음 물은 프레임이다. 그 앞의 시간은 기다린 것이 아니다.
        bool fresh = true;
        uint64 waited = 0;
    };

    bool CoversAfterRemoval(const Cell& cell) const noexcept;
    // cell을 대신하는 것이 모두 이어받을 수 있는지다. 아닌 것을 만나도 나머지의 준비를 시작한다.
    bool CanHandOver(uint32 cell) noexcept;
    bool CanTakeOver(uint32 standIn) noexcept;
    // cell이 덮였는지를 다시 정하고, 달라졌으면 그 셀을 대신하는 것과 더 먼 단계까지 고친다.
    void UpdateCovered(uint32 cell, uint64 now) noexcept;
    void UpdateStandIn(uint32 standIn, uint64 now) noexcept;
    void SetState(uint32 standIn, HlodStandInState state) noexcept;
    void Settle(uint32 cell, uint64 now) noexcept;
    void AdvanceArrivals(uint64 now) noexcept;
    void AdvanceHolds(uint64 elapsed) noexcept;

    Allocator* allocator_;
    IHlodTransitionHost& host_;
    HlodTransitionSettings settings_;
    Array<StandIn> standIns_;
    Array<Cell> cells_;
    Array<uint32> replacements_;
    Array<Arrival> arrivals_;
    Array<Hold> holds_;
    // ShouldHold가 준비를 물은 대신이다. 묻지 않은 것은 다음 Advance가 뺀다.
    Array<uint32> prepared_;
    uint64 advancedAt_ = 0;
    HlodTransitionStats stats_;
};

} // namespace rocks::detail
