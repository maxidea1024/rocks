#pragma once

#include <NetBase/NetTick.h>
#include <NetPrediction/NetControlLayout.h>
#include <NetPrediction/NetInputRing.h>

namespace rocks::net {

// 예측을 바로잡는 설정이다(Docs/Design/GameNetworking 9.22절, net.predict.*).
struct NetPredictionSettings {
    // 한 번에 다시 돌리는 tick의 상한이다. NetPredictionPlan::MostResimTicks까지다.
    uint32 maxResimTicks = 60;
    // 한 번 바로잡는 데 이보다 오래 걸리면 그만큼 다음 것을 건너뛴다. 0이면 건너뛰지 않는다.
    uint32 budgetMs = 4;
    // 바로잡은 만큼 그린 것이 따라가는 시간이다. 이만큼마다 남은 거리가 반으로 준다.
    uint32 smoothHalfLifeMs = 50;
    // 이보다 멀리(cm) 바로잡으면 따라가지 않고 바로 놓는다.
    double teleportDistance = 300.0;
};

// 지금까지 센 것이다.
struct NetPredictionCounts {
    uint64 matched = 0;     // 서버와 같았다
    uint64 corrections = 0; // 달라서 서버의 값을 놓았다
    uint64 resimTicks = 0;  // 그때 다시 돌린 tick
    uint64 snaps = 0;       // 다시 돌릴 것이 너무 많거나 없어 그대로 둔 것
    uint64 skipped = 0;     // 예산을 넘겨 견주지 않은 것
    uint64 incomplete = 0;  // 묶음의 상태가 다 오지 않아 견주지 못한 것
    uint64 filledTicks = 0; // 시계가 건너뛴 tick 가운데 앞의 입력으로 돌린 것
};

// 서버의 값을 놓은 뒤에 할 일이다.
enum class NetPredictionRepair : uint8 {
    Place, // 이쪽이 아직 돌지 않은 tick이다. 놓기만 한다
    Rerun, // 그 뒤의 tick을 다시 돌린다
    Snap,  // 다시 돌리지 않고 서버의 값에서 이어 간다
};

// 어느 tick을 견주고 무엇을 할지 정한다(Docs/Design/GameNetworking 9.22·9.24절). 객체를 모른다.
//
// 사용 예:
//   for (uint32 missing = plan.Begin(tick); missing != 0; --missing) { ... } // 스텝마다
//   ...
//   if (plan.ShouldCompare(report, version, predictedTick)) {                // 받은 뒤마다
//       if (isSame) {
//           plan.NoteMatched(report.tick);
//       } else {
//           const NetPredictionRepair repair = plan.RepairFor(report.tick);
//           ...
//           plan.NoteRepaired(report.tick, repair, ranTicks);
//           plan.NoteCost(elapsedNs);
//       }
//   }
class ROCKS_NETPREDICTION_API NetPredictionPlan {
public:
    // 이력에 남아 있어야 다시 돌릴 수 있다.
    static constexpr uint32 MostResimTicks = NetInputHistoryTicks - 8;
    static constexpr uint32 MostSkips = 4;

    void SetSettings(const NetPredictionSettings& settings) noexcept;

    // 이제 tick을 돌린다. 결과는 그 앞에 이어 돌려야 할 빠진 tick의 수다. 너무 많으면 0이고, 다음에
    // 서버의 값에서 이어 간다.
    uint32 Begin(NetTick tick) noexcept;

    // 가장 나중에 돌린 tick이다.
    NetTick Newest() const noexcept {
        return newest_;
    }

    // 받은 상태를 이쪽이 그 tick에 예측한 것과 견줄지다. version은 이쪽이 지금 돌리는 구성의
    // 번호이고, predictedTick은 저장소의 예측 값이 마지막으로 바뀐 tick이다. 참이면 이어서
    // NoteMatched나 NoteRepaired를 부른다. 부르지 않으면 다음에 다시 참이다.
    bool ShouldCompare(const NetControlReport& report, uint8 version,
                       NetTick predictedTick) noexcept;
    NetPredictionRepair RepairFor(NetTick tick) const noexcept;
    void NoteMatched(NetTick tick) noexcept;
    void NoteRepaired(NetTick tick, NetPredictionRepair repair, uint32 ranTicks) noexcept;
    // 바로잡는 데 걸린 시간이다.
    void NoteCost(uint64 elapsedNs) noexcept;

    const NetPredictionCounts& Counts() const noexcept {
        return counts_;
    }

private:
    NetPredictionSettings settings_;
    NetPredictionCounts counts_;
    NetTick newest_;
    NetTick floor_;    // 이보다 앞의 tick은 견줄 수 없다
    NetTick compared_; // 여기까지 견주었거나 건너뛰었다
    uint32 skips_ = 0;
};

} // namespace rocks::net
