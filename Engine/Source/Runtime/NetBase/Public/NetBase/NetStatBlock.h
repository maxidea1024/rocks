#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NetBase/NetHistogram.h>
#include <NetBase/NetStat.h>

namespace rocks::net {

// 히스토그램 하나가 블록에서 차지하는 칸 수다: bucket들과 합·최소·최대.
inline constexpr uint32 NetStatHistogramCells = NetHistogramBucketCount + 3;

// 범위 인스턴스 하나(수신 lane 하나, 연결 하나)의 통계 값이다(Docs/Design/GameNetworking 10.2절).
//
// 쓰는 스레드는 한 때에 하나다. 그래서 더하기에 잠금도 원자적 읽기-쓰기도 없다. 다른 스레드는
// 언제든 읽을 수 있다(칸 하나하나는 찢어지지 않는다). 소유자가 바뀔 때(lane에서 게임 스레드로)는
// 호출자가 순서를 세운다.
//
// 범위나 종류가 다른 통계를 넣으면 Fatal이다(코드 오류). 단계가 꺼진 통계, 블록을 만든 뒤에 등록한
// 통계, 초기화하지 않은 블록은 조용히 세지 않는다. 그래서 통계가 필요 없는 호출자는 빈 블록을
// 넘긴다.
//
// 사용 예:
//   NetStatBlock stats;
//   if (auto ready = stats.TryInitialize(NetStatScope::Connection); !ready) { return ready; }
//   publisher.TryAttach(stats);
//   stats.Add(StatPacketSent);
//   stats.Set(StatConnRttMs, 42.0);
//   stats.Record(StatPacketSize, 812.0);
//
// 주소가 publisher에 묶이므로 옮기지 않는다. publisher에 붙인 블록은 떼고 나서 없앤다.
class ROCKS_NETBASE_API NetStatBlock {
public:
    NetStatBlock() noexcept;
    // publisher에 붙은 채면 Fatal이다.
    ~NetStatBlock() noexcept;

    NetStatBlock(const NetStatBlock&) = delete;
    NetStatBlock& operator=(const NetStatBlock&) = delete;

    // 지금까지 등록한 통계의 칸을 만들고 0으로 지운다. 다시 부르면 새 범위로 다시 만든다. 오류:
    // OutOfMemory, publisher에 붙어 있으면 Busy. 실패하면 블록은 그대로다.
    Result<void> TryInitialize(NetStatScope scope) noexcept;

    // 모든 값을 처음 상태로 돌린다. 쓰는 스레드가 부른다. publisher에 붙어 있는 동안에는 부르지
    // 않는다 (누적값은 줄지 않아야 한다).
    void Clear() noexcept;

    // from이 센 것을 더하고 from을 비운다. from은 같은 범위의 블록이고 이 스레드만 쓴다. 함께 도는
    // 작업이 따로 센 것을 모을 때 쓴다. 단계가 꺼진 통계는 버린다. Counter만 옮기므로 from에 다른
    // 종류의 값이 있으면 Fatal이다. 초기화하지 않은 블록이면 아무것도 하지 않는다.
    void Take(NetStatBlock& from) noexcept;

    NetStatScope Scope() const noexcept {
        return scope_;
    }

    // 세는 단계다(net.stats.detail). 기본은 NetStatDetailed다. 아무 스레드에서나 바꾼다.
    void SetDetail(uint8 tier) noexcept {
        detail_.Store<platform::MemoryOrder::Relaxed>(tier);
    }

    uint8 Detail() const noexcept {
        return detail_.Load<platform::MemoryOrder::Relaxed>();
    }

    void Add(const NetStat& stat, uint64 value = 1) noexcept {
        if (uint64* cell = CellOf(stat, NetStatKind::Counter)) {
            platform::AtomicRef<uint64> shared(*cell);
            shared.Store<platform::MemoryOrder::Relaxed>(
                shared.Load<platform::MemoryOrder::Relaxed>() + value);
        }
    }

    // 유한하지 않은 값은 무시한다.
    void Set(const NetStat& stat, double value) noexcept;
    void Record(const NetStat& stat, double value) noexcept;

    // 읽기다. 세지 않는 통계는 0(빈 분포)이다.
    uint64 Total(const NetStat& stat) const noexcept;
    double Value(const NetStat& stat) const noexcept;
    NetHistogram Distribution(const NetStat& stat) const noexcept;

    // gauge에 값을 한 번이라도 넣었는지. 아직 재지 않은 연결을 분포에서 빼는 데 쓴다.
    bool HasValue(const NetStat& stat) const noexcept;

private:
    friend class NetStatPublisher;

    // stat의 첫 칸이다. 세지 않으면 null이다.
    uint64* CellOf(const NetStat& stat, NetStatKind kind) const noexcept {
        if (stat.Tier() > Detail()) {
            return nullptr;
        }

        return FindCell(stat, kind);
    }

    // 단계와 무관하게 찾는다(읽기).
    uint64* FindCell(const NetStat& stat, NetStatKind kind) const noexcept {
        if (stat.Scope() != scope_ || stat.Kind() != kind) {
            return RejectMismatch(stat);
        }

        const uint32 cell = stat.Cell();
        return cell < cellCount_ ? cells_ + cell : nullptr;
    }

    uint64* RejectMismatch(const NetStat& stat) const noexcept;

    Array<uint64> storage_;
    uint64* cells_ = nullptr; // storage_의 원소. const 읽기도 AtomicRef가 필요하다
    uint32 cellCount_ = 0;
    uint32 statCount_ = 0; // 칸을 만든 때의 등록 수
    NetStatScope scope_ = NetStatScope::Host;
    platform::Atomic<uint8> detail_{NetStatDetailed};
    bool attached_ = false; // publisher가 바꾼다
};

} // namespace rocks::net
