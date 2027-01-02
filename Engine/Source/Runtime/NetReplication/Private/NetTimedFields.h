#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <NetReplication/NetComparedValue.h>
#include <NetReplication/NetStateStore.h>

namespace rocks::net {

// 보는 시각을 기다리는 NetAtViewTime 필드의 값이다(Docs/Design/GameNetworking 9.25절). 저장소에는
// 늘 마지막에 받은 값이 있다. 여기에는 그것을 볼 때까지 객체에 둘 앞의 값들을 그 끝 tick과 함께
// 둔다.
//
// 사용 예:
//   auto before = schema.CopyValue(field, state);
//   schema.Read(field, reader, state, ...);                    // tick의 값이 저장소에 왔다
//   timed.Keep(ref, field, owner, tick, Move(before.Value())); // tick을 볼 때까지는 앞의 값이다
//   ...
//   timed.Advance(viewTick, [&](uint32 owner, NetStateRef ref, uint32 field) noexcept {
//       MarkDirty(ref, field); // 객체에 쓸 값이 바뀌었다
//   });
//   ...
//   const NetComparedValue* shown = timed.Find(ref, field);    // null이면 저장소의 값을 쓴다
class ROCKS_NETREPLICATION_API NetTimedFields {
public:
    // 필드 하나에서 기다리는 값의 상한이다. 넘으면 가장 낡은 것을 버린다.
    static constexpr usize MaxSteps = 32;

    enum class Kept : uint8 {
        No,      // 메모리가 없다
        Waiting, // 객체에 쓸 값은 그대로다
        Skipped, // 너무 많아 하나를 버렸다. 객체에 쓸 값이 바뀌었다
    };

    NetTimedFields() noexcept;

    // 저장소의 새 값은 tick의 것이고, 그때까지는 shown을 보인다. shown이 비었으면 그때까지 객체를
    // 그대로 둔다. 한 필드의 tick은 줄지 않는다.
    Kept Keep(NetStateRef ref, uint32 field, uint32 owner, uint32 tick,
              NetComparedValue&& shown) noexcept;

    // 지금 객체에 쓸 값이다. 기다리는 것이 없으면 null이고, 비었으면 쓰지 않는다. 다음 변경까지
    // 유효하다.
    const NetComparedValue* Find(NetStateRef ref, uint32 field) const noexcept;

    void Remove(NetStateRef ref, uint32 field) noexcept;
    void RemoveState(NetStateRef ref) noexcept;

    // 이 상태의 기다리던 필드마다 visit(uint32 field)를 부르고 모두 버린다. 기다리던 것이
    // 있었으면 참이다. visit은 이것을 바꾸지 않는다.
    template <class Visitor>
    bool Finish(NetStateRef ref, Visitor&& visit) noexcept {
        const Array<Line>* lines = byState_.Find(StateKey(ref));
        if (lines == nullptr) {
            return false;
        }

        for (const Line& line : *lines) {
            visit(uint32{line.field});
        }

        RemoveState(ref);
        return true;
    }

    // tick까지 본다. 객체에 쓸 값이 바뀐 필드마다 visit(uint32 owner, NetStateRef, uint32 field)를
    // 한 번 부른다. visit은 이것을 바꾸지 않는다.
    template <class Visitor>
    void Advance(uint32 tick, Visitor&& visit) noexcept {
        bool emptied = false;
        byState_.ForEach([&](const StateKey& key, Array<Line>& lines) noexcept {
            for (usize at = lines.Size(); at-- > 0;) {
                Line& line = lines[at];
                usize passed = 0;
                while (passed < line.steps.Size() && line.steps[passed].until <= tick) {
                    ++passed;
                }

                if (passed == 0) {
                    continue;
                }

                visit(uint32{line.owner}, key.ref, uint32{line.field});
                (void)line.steps.TryRemoveAt(0, passed);
                if (line.steps.IsEmpty()) {
                    (void)lines.TryRemoveAtSwap(at);
                }
            }

            emptied = emptied || lines.IsEmpty();
        });
        if (emptied) {
            RemoveEmpty();
        }
    }

    bool IsEmpty() const noexcept {
        return byState_.IsEmpty();
    }

private:
    struct Step {
        uint32 until = 0; // 이 tick을 보기 전까지다
        NetComparedValue value;
    };

    struct Line {
        Line() noexcept;

        uint32 field = 0;
        uint32 owner = 0;
        Array<Step> steps; // 비지 않는다
    };

    struct StateKey {
        NetStateRef ref;

        explicit StateKey(NetStateRef state) noexcept : ref(state) {
        }

        friend bool operator==(const StateKey&, const StateKey&) noexcept = default;
    };

    struct KeyHash {
        uint64 operator()(const StateKey& key) const noexcept {
            return MixHash(uint64{key.ref.pool} << 32 | key.ref.cell);
        }
    };

    Kept KeepIn(Array<Line>& lines, uint32 field, uint32 owner, uint32 tick,
                NetComparedValue&& shown) noexcept;
    void RemoveEmpty() noexcept;

    // 빈 목록은 두지 않는다.
    HashMap<StateKey, Array<Line>, KeyHash> byState_;
};

} // namespace rocks::net
