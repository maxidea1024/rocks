#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 스텝 안에서 일어난 일 하나의 이름이다. kind는 게임이 정하는 종류이고, value는 같은 tick에 같은
// 종류가 여럿일 때 가르는 값이다(몇 번째 총알인지).
struct NetEventKey {
    uint32 kind = 0;
    uint64 value = 0;

    friend constexpr bool operator==(const NetEventKey& left, const NetEventKey& right) noexcept {
        return left.kind == right.kind && left.value == right.value;
    }
};

// 어느 tick에 무슨 일이 있었는지의 기록이다(Docs/Design/GameNetworking 9.23절). 예측을 다시 돌릴 때
// 이미 알린 일을 가려내고, 사라진 일을 찾는다. NetStepSubsystem이 갖고, 게임 코드는
// NetStepContext::Once와 Defer로 쓴다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAY_API NetEventLedger {
public:
    static constexpr usize TickCount = 128;

    struct Event {
        ObjectHandle object{};
        NetEventKey key{};
    };

    struct Deferred {
        ObjectHandle object{};
        Delegate<void()> function;
    };

    explicit NetEventLedger(Allocator& allocator) noexcept;

    // 지금 알려야 하는 일이면 참이다. 메모리가 모자라 적지 못해도 참이다.
    bool Once(ObjectHandle object, uint64 tick, NetEventKey key) noexcept;

    // 다시 도는 중이면 function을 EndRepair 뒤로 미루고 참을 준다. 거짓이면 function은 그대로이고
    // 부른 쪽이 바로 돌린다.
    bool TryDefer(ObjectHandle object, Delegate<void()>& function) noexcept;

    // stateTick의 상태를 놓고 그 뒤를 다시 돌기 시작한다.
    void BeginRepair(uint64 stateTick) noexcept;
    // object가 tick을 다시 돌았다. 짝을 찾지 못한 것은 일어나지 않은 일이 된다.
    void NoteRerun(ObjectHandle object, uint64 tick) noexcept;
    // 다 돌았다. hasRerun이 거짓이면(놓기만 했거나 도중에 그만두었다) 미룬 함수를 버리고, 그사이
    // 새로 적은 일도 지운다. 알리지 않았기 때문이다.
    void EndRepair(bool hasRerun) noexcept;

    bool IsRepairing() const noexcept {
        return isRepairing_;
    }

    // beforeTick 앞에서 일어나지 않은 것으로 밝혀진 일 하나를 꺼낸다. 오래된 것부터다.
    bool TakeCancelled(uint64 beforeTick, Event& out) noexcept;
    // 미룬 함수를 꺼낸다. 부른 차례다. EndRepair 뒤에 돌린다.
    Array<Deferred> TakeDeferred() noexcept;

    // 지금 바로 돌린다. 도는 동안 IsTelling이 참이다.
    template <typename F>
    void Tell(F&& function) noexcept {
        ++telling_;
        function();
        --telling_;
    }

    bool IsTelling() const noexcept {
        return telling_ != 0;
    }

    void Clear() noexcept;

private:
    enum class State : uint8 {
        Noted,   // 일어난 일이다
        Old,     // 다시 돌기 전의 것이고 아직 짝이 없다
        Missing, // 그 tick을 다시 돌았는데 나오지 않았다
    };

    struct Record {
        Event event;
        State state = State::Noted;
        bool isNew = false; // 다시 도는 중에 짝 없이 적었다
    };

    struct Cell {
        explicit Cell(Allocator& allocator) noexcept : records(allocator) {
        }

        uint64 tick = 0; // 0이면 비었다
        Array<Record> records;
    };

    // tick의 기록이 없으면 null이다.
    Cell* Find(uint64 tick) noexcept;
    // 앞선 기록 가운데 같은 일을 찾아 지우고 참을 준다.
    bool TakeMatch(const Event& event, uint64 tick) noexcept;

    Array<Cell> cells_; // 처음 쓸 때 TickCount개를 만든다
    Array<Deferred> deferred_;
    uint64 stateTick_ = 0;
    uint32 telling_ = 0;
    bool isRepairing_ = false;
    bool hasMissing_ = false;
};

} // namespace rocks
