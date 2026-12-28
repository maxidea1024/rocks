#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 연결 하나의 막힘 경고를 IntervalNs마다 하나로 줄인다.
class NetRpcStallLimit {
public:
    static constexpr uint64 IntervalNs = 10'000'000'000;

    // 지금 경고를 써도 되면 참이고, quiet는 그 앞에 쓰지 않은 수다. 거짓이면 이것도 센다.
    bool TryTake(uint64 nowNs, uint64& quiet) noexcept {
        if (nowNs < nextNs_) {
            ++quiet_;
            return false;
        }

        quiet = quiet_;
        quiet_ = 0;
        nextNs_ = nowNs + IntervalNs;
        return true;
    }

    // 쓰지 않은 수가 남았고 이제 써도 되면 참이다. 뒤에 막히는 것이 없어도 그 수를 알린다.
    bool TryFlush(uint64 nowNs, uint64& quiet) noexcept {
        return quiet_ != 0 && nowNs >= nextNs_ && TryTake(nowNs, quiet);
    }

private:
    uint64 nextNs_ = 0;
    uint64 quiet_ = 0;
};

} // namespace rocks::net
