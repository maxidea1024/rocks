#pragma once

#include <Core/Containers/Array.h>
#include <NetReplication/NetSchema.h>

namespace rocks::net {

// 예측하는 부분 하나의 Predicted 값을 어느 tick에 담은 것이다(NetClientReplication::
// CapturePredicted). 받은 값과 같은 정밀도라 그대로 견준다. schema보다 먼저 비우거나 없앤다. 비워도
// 메모리는 쥐고 있어, 스텝마다 다시 써도 할당하지 않는다. 옮기면 원래 것은 빈다.
class NetPredictedState {
public:
    ROCKS_NETREPLICATION_API NetPredictedState() noexcept;
    ROCKS_NETREPLICATION_API ~NetPredictedState();
    ROCKS_NETREPLICATION_API NetPredictedState(NetPredictedState&& other) noexcept;
    ROCKS_NETREPLICATION_API NetPredictedState& operator=(NetPredictedState&& other) noexcept;
    NetPredictedState(const NetPredictedState&) = delete;
    NetPredictedState& operator=(const NetPredictedState&) = delete;

    bool IsEmpty() const noexcept {
        return schema_ == nullptr;
    }

    ROCKS_NETREPLICATION_API void Reset() noexcept;

private:
    friend class NetClientReplication;

    // 모든 필드를 기본값으로 둔다. 오류: OutOfMemory(그때 비어 있다).
    Result<void> TryBegin(const NetSchema& schema) noexcept;

    Span<uint8> State() noexcept {
        return Span<uint8>(reinterpret_cast<uint8*>(cells_.Data()), schema_->StateSize());
    }

    Span<const uint8> State() const noexcept {
        return Span<const uint8>(reinterpret_cast<const uint8*>(cells_.Data()),
                                 schema_->StateSize());
    }

    const NetSchema* schema_ = nullptr;
    Array<uint64> cells_;
    // 보낼 수 없는 값이라 담지 못한 필드다. 무엇과도 같지 않다.
    NetFieldMask refused_{};
};

} // namespace rocks::net
