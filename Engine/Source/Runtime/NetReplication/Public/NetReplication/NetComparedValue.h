#pragma once

#include <Core/Containers/Array.h>
#include <Object/NetApplyContext.h>

namespace rocks::net {

class NetSchema;

// 필드 하나의 값을 견주려고 양자화한 것이다(NetSchema::QuantizeForCompare). 받은 값을 객체에 쓰기
// 전과 쓴 뒤를 견줄 때 쓴다(Docs/Design/GameNetworking 6.19절). 보내거나 저장하지 않는다.
// schema보다 먼저 없앤다. 옮기면 원래 것은 빈다.
class NetComparedValue {
public:
    ROCKS_NETREPLICATION_API NetComparedValue() noexcept;
    ROCKS_NETREPLICATION_API ~NetComparedValue();
    ROCKS_NETREPLICATION_API NetComparedValue(NetComparedValue&& other) noexcept;
    ROCKS_NETREPLICATION_API NetComparedValue& operator=(NetComparedValue&& other) noexcept;
    NetComparedValue(const NetComparedValue&) = delete;
    NetComparedValue& operator=(const NetComparedValue&) = delete;

    bool IsEmpty() const noexcept {
        return cell_ == nullptr;
    }

    // 필드의 범위를 벗어나 잘린 값이 있다. 원래 값을 알 수 없으므로 무엇과도 같지 않다.
    bool WasClamped() const noexcept {
        return clamped_;
    }

    ROCKS_NETREPLICATION_API void Reset() noexcept;

private:
    friend class NetSchema;

    const NetSchema* schema_ = nullptr;
    uint8* cell_ = nullptr;
    usize field_ = 0;
    bool clamped_ = false;
    // 원소 단위 컨테이너면 키 순서의 원소마다 컨테이너를 순회한 순서다. 두 순서가 같으면 비어 있다.
    Array<uint32> order_;
};

// 원소 단위 컨테이너의 바뀐 원소다(NetSchema::DiffElements). 자리는 저마다 작은 것부터다.
struct NetElementDiff {
    ROCKS_NETREPLICATION_API NetElementDiff() noexcept;

    Array<uint32> added;
    Array<uint32> changed;
    Array<uint32> removed;

    void Clear() noexcept {
        added.Clear();
        changed.Clear();
        removed.Clear();
    }

    NetElementIndices View() const noexcept {
        return NetElementIndices{added.View(), changed.View(), removed.View(), false};
    }
};

} // namespace rocks::net
