#pragma once

#include <Core/Containers/Array.h>
#include <NetReplication/NetComparedValue.h>
#include <NetReplication/NetStateStore.h>
#include <Object/NetApplyContext.h>

namespace rocks {
struct RuntimeValueOps;
} // namespace rocks

namespace rocks::net {

// 형식을 모르는 값 하나의 사본이다. 받은 값을 쓰기 전의 값을 OnReplicated 함수와 구독자에게 줄 때
// 쓴다.
class NetValueCopy {
public:
    NetValueCopy() noexcept = default;
    ~NetValueCopy() {
        Reset();
    }

    NetValueCopy(NetValueCopy&& other) noexcept;
    NetValueCopy& operator=(NetValueCopy&& other) noexcept;
    NetValueCopy(const NetValueCopy&) = delete;
    NetValueCopy& operator=(const NetValueCopy&) = delete;

    // ops.copy가 있어야 한다. 실패하면 비어 있다. ops는 이것보다 오래 살아야 한다. 오류:
    // OutOfMemory, 값의 복사 오류.
    Result<void> TryAssign(const RuntimeValueOps& ops, const void* source) noexcept;
    // 새로 만든 값이다. 오류: OutOfMemory.
    Result<void> TryMake(const RuntimeValueOps& ops) noexcept;
    void Reset() noexcept;

    // 비었으면 null이다.
    const void* Get() const noexcept {
        return value_;
    }

private:
    const RuntimeValueOps* ops_ = nullptr;
    Allocator* allocator_ = nullptr;
    void* value_ = nullptr;
};

// 받은 값을 썼거나 쓰는 중이고 아직 알리지 않은 필드 하나다(Docs/Design/GameNetworking 6.19절).
// 필드는 복제 번호로 센다. NetSplit 필드도 하나다.
struct NetFieldChange {
    NetFieldChange() noexcept;

    // 부분을 가리킨다. 구성이 바뀌어도 그 부분의 상태는 같은 자리에 있다.
    NetStateRef state{};
    uint32 number = 0; // 복제 번호
    // 알리는 순서다: 부분, 필드. 알리기 직전에 정한다.
    uint64 order = 0;
    // 끝내기 전의 부분에 처음 쓴 값이 Initial이고, 예측을 고친 것이 Reconcile이다.
    NetApplyKind kind = NetApplyKind::Update;
    // 받은 값을 다 썼고 changed가 맞다. 거짓이면 메모리나 Busy 때문에 중간에 멈춘 것이고, 다 쓸
    // 때까지 before와 previous를 쥔다.
    bool ready = false;
    bool changed = false;
    // Initial이고, 끝내는 동안 게임 코드가 덮었는지 아직 보지 않았다.
    bool unchecked = false;
    // 덮은 값을 되돌렸다. Initial이라도 Apply와 변경 통지를 낸다.
    bool restored = false;
    bool told = false; // 알렸거나 알릴 것이 없어졌다. 곧 지운다
    // 이전 값을 복사할 수 없었다. previous는 이전 값이 아니라 새로 만든 빈 값이거나 없다.
    bool previousLost = false;
    // 객체가 받지 않은 schema 필드다. bit는 이 필드 안의 순서다.
    NetFieldMask rejected{};
    // 처음 쓰기 전과 다 쓴 뒤의 값이다. schema 필드마다 하나다. after는 unchecked인 동안만 있다. 빈
    // 칸은 견줄 수 없었다는 뜻이다.
    Array<NetComparedValue> before;
    Array<NetComparedValue> after;
    NetValueCopy previous;
};

// 객체 하나의 것이다.
struct NetFieldChanges {
    NetFieldChanges() noexcept;

    NetFieldChange* Find(NetStateRef state, uint32 number) noexcept;
    bool HasAny(NetStateRef state) const noexcept;
    void RemoveState(NetStateRef state) noexcept;
    // 상태가 없어진다. 이전 값의 소멸자는 게임 코드라, 지우는 것은 다음 RemoveTold가 한다.
    void AbandonState(NetStateRef state) noexcept;
    void RemoveTold() noexcept;

    Array<NetFieldChange> entries;
};

} // namespace rocks::net
