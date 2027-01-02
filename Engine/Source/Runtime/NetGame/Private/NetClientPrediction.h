#pragma once

#include "NetClientControl.h"

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <NetBase/NetMemory.h>
#include <NetPrediction/NetInputRing.h>
#include <NetPrediction/NetPredictionPlan.h>
#include <NetReplication/NetClientReplication.h>

namespace rocks::net {

class NetWorldReceiver;

// 예측이 틀린 필드 하나다(Docs/Design/GameNetworking 9.28절). 진단에 쓴다.
struct NetPredictionMiss {
    NetTick tick{};
    NetObjectReference object{};
    uint32 field = 0; // schema 번호다
    // 그 tick에 모든 구성원이 그 tick의 입력을 썼다. 거짓이면 입력을 잃어 틀린 것일 수 있다.
    bool usedInput = false;
    uint32 ranTicks = 0; // 이것을 고치느라 다시 돌린 tick이다
    String name{NetAllocator()};
    String predicted{NetAllocator()};
    String received{NetAllocator()};
};

// 이쪽이 조종하는 묶음의 예측을 적어 두고, 받은 상태와 다르면 바로잡는다(Docs/Design/
// GameNetworking 9.22절). 스텝을 도는 것은 NetClientControl이다.
//
// 사용 예:
//   prediction.RunStep(scene, ticks.Layout(), schemas, tick, inputs); // 스텝마다
//   prediction.EndStep(scene);                                        // 그 스텝의 끝
//   prediction.Reconcile(scene, ticks.Control(), inputs);             // 받은 뒤마다
class NetClientPrediction {
public:
    // 도는 데 필요한 것이다. 부르는 동안만 유효하면 된다.
    struct Scene {
        World& world;
        NetStepSubsystem& steps;
        NetClientReplication& replication;
        // 입력에 든 참조를 바꾼다.
        NetReferenceCodec& references;
        double stepSeconds = 0.0;
        NetStatBlock* stats = nullptr;
        // 이쪽이 루트를 옮기는 Actor를 알린다. null이면 알리지 않는다.
        NetWorldReceiver* receiver = nullptr;
    };

    void SetSettings(const NetPredictionSettings& settings) noexcept {
        plan_.SetSettings(settings);
    }

    // 스텝 하나를 돌리고 그 입력을 inputs에 적는다. 시계가 건너뛴 tick이 있으면 먼저 돌린다.
    void RunStep(Scene& scene, const NetControlLayout& layout, const NetSchemaTable& schemas,
                 NetTick tick, NetInputHistory& inputs) noexcept;

    // RunStep이 돌린 스텝의 결과를 적는다. 구성원의 CaptureState를 부른 뒤다.
    void EndStep(Scene& scene) noexcept;

    // 마지막으로 받은 상태가 이쪽의 예측과 다르면 그 값을 놓고 뒤의 tick을 다시 돌린다. 게임 코드가
    // 돈다. 결과는 바로잡았는지다.
    bool Reconcile(Scene& scene, const NetControlReport& report, NetInputHistory& inputs) noexcept;
    // Reconcile이 바로잡는 데 걸린 시간을 알린다.
    void NoteCost(uint64 elapsedNs) noexcept {
        plan_.NoteCost(elapsedNs);
    }

    // 이제 예측하지 않는다. 받아 둔 값은 다음 적용에서 객체에 쓴다. 게임 코드가 도는 사이에도
    // 부를 수 있고(스텝이 접속을 끊었을 때), 그 뒤로는 replication을 쓰지 않는다.
    void Stop(NetClientReplication& replication) noexcept;

    const NetClientControl& Control() const noexcept {
        return control_;
    }

    const NetPredictionCounts& Counts() const noexcept {
        return plan_.Counts();
    }

    // 최근에 틀린 것이다. 오래된 것부터 visit(const NetPredictionMiss&)에 넘긴다.
    template <class Visit>
    void ForEachMiss(Visit&& visit) const noexcept {
        for (usize at = 0; at < misses_.Size(); ++at) {
            visit(misses_[(nextMiss_ + at) % misses_.Size()]);
        }
    }

private:
    static constexpr usize MaxMisses = 64;

    struct Entry {
        NetObjectReference object{};
        NetPredictedState state;
    };

    // tick 하나에 예측한 것이다. entries는 줄이지 않고 앞의 count개만 쓴다.
    struct Cell {
        NetTick tick{};
        bool isReal = false; // 그 tick에 만든 입력으로 돌았다
        uint32 count = 0;
        Array<Entry> entries{NetAllocator()};
    };

    Cell& CellOf(NetTick tick) noexcept {
        return cells_[tick.value % NetInputHistoryTicks];
    }

    // 지금 구성원 가운데 루트를 옮기는 것을 receiver에 알린다.
    void TellSelfMoved(Scene& scene) const noexcept;
    static NetStepContext StepAt(const Scene& scene, NetTick tick, NetStepFlags flags) noexcept;
    // 구성원들의 지금 값을 tick의 것으로 적는다. 보내는 정밀도로 줄인 값을 객체에 되쓴다.
    void Record(Scene& scene, NetTick tick, bool isReal) noexcept;
    // 구성원들의 CaptureState를 부르고 적는다.
    void CaptureAndRecord(Scene& scene, NetTick tick, bool isReal) noexcept;
    // 다르다고 나온 Array<uint8> 필드를 객체가 같다고 보는지다(NetSteppable::IsSameState).
    static bool IsSameState(Scene& scene, const NetClientControl::Member& member,
                            const NetPredictedState& state, usize field) noexcept;
    // 받은 값과 다른 것이 있으면 참이다. 지금 알 수 없으면 오류다.
    Result<bool> FindMisses(Scene& scene, const NetControlReport& report) noexcept;
    void NoteMiss(Scene& scene, const NetControlReport& report, const NetObjectReference& object,
                  const NetPredictedState& state, usize field) noexcept;
    // 결과는 다시 돌린 tick의 수다. repair는 실제로 한 일로 바뀐다.
    uint32 Rerun(Scene& scene, NetTick tick, NetInputHistory& inputs,
                 NetPredictionRepair& repair) noexcept;

    NetClientControl control_;
    NetPredictionPlan plan_;
    Cell cells_[NetInputHistoryTicks];
    Array<NetPredictionMiss> misses_{NetAllocator()};
    usize nextMiss_ = 0;      // 다 찼을 때 가장 오래된 것이다. 그 전에는 0이다
    usize freshMisses_ = 0;   // 지금 바로잡는 것의 수다
    uint8 version_ = 0;       // 마지막 스텝이 맞춘 구성이다
    bool isStepping_ = false; // RunStep과 EndStep 사이다
    // BeginReconcile과 EndReconcile 사이다.
    bool isRepairing_ = false;
    bool isStopped_ = false;
};

} // namespace rocks::net
