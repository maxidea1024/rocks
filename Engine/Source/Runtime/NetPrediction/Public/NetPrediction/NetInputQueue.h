#pragma once

#include <NetPrediction/NetInputGroup.h>
#include <NetPrediction/NetInputRing.h>
#include <NetPrediction/NetInputTiming.h>

namespace rocks::net {

// 서버가 연결마다 쥐는 입력 queue다(Docs/Design/GameNetworking 9.20절). 도착한 조각을 tick별로
// 쥐었다가, 스텝마다 구성원의 입력을 정한다. 조종하는 객체가 바뀌어도 이어진다.
//
// 사용 예:
//   auto slot = queue.TryAdd(schema);                          // 조종이 시작될 때, 구성원마다
//   queue.Receive(tick, timing.Arrive(tick, now), nextTick, reader, context);
//   queue.Run(tick, context);                                  // 스텝마다
//   Use(queue.Group());
class ROCKS_NETPREDICTION_API NetInputQueue {
public:
    // 자리 번호를 정해 더한다. 번호는 연결 안에서 하나씩 오른다. 오류: NetInputGroup::TryAdd의 것.
    Result<uint8> TryAdd(SharedPtr<const NetInputSchema> schema) noexcept;

    bool Remove(uint8 slot) noexcept {
        return group_.Remove(slot);
    }

    void SetMaxRepeat(uint32 ticks) noexcept {
        group_.SetMaxRepeat(ticks);
    }

    // 입력 하나가 왔다. reader는 조각들의 처음에 있고 NetInputPieces::Skip을 지난 것이다. next는
    // 다음에 돌릴 tick이다. 메모리가 모자라면 잃은 입력과 같다.
    void Receive(NetTick tick, NetInputArrival arrival, NetTick next, NetBitReader reader,
                 const NetValueContext& context) noexcept;
    void Run(NetTick tick, const NetValueContext& context) noexcept;

    const NetInputGroup& Group() const noexcept {
        return group_;
    }

private:
    NetInputRing<NetInputTiming::QueueTicks> waiting_;
    NetInputPieces late_;
    NetInputGroup group_;
    uint8 nextSlot_ = 0;
};

} // namespace rocks::net
