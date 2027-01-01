#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <NetReplication/NetSchema.h>
#include <NetReplication/NetStateStore.h>

namespace rocks::net {

// 어느 필드가 어느 대상을 가리키는지의 기록이다(Docs/Design/GameNetworking 6.17절). 대상이 생기거나
// 없어질 때 그것을 가리키는 필드를 찾는다. 대상은 NetReferenceTarget::KeyOf로 적는다.
//
// 사용 예:
//   uses.Assign({.state = ref, .field = 3}, targets.View());
//   ...
//   uses.VisitUsers(NetReferenceTarget::KeyOf(handle), [&](const NetReferenceUser& user) noexcept {
//   Rewrite(user); });
//   ...
//   uses.RemoveState(ref); // 상태를 버리기 전에
struct NetReferenceUser {
    NetStateRef state{};
    uint32 field = 0;
    // 쓰는 쪽이 적어 두는 값이다.
    uint32 owner = 0;
};

class NetReferenceIndex {
public:
    ROCKS_NETREPLICATION_API NetReferenceIndex() noexcept;

    // 이 필드가 가리키는 대상을 targets로 바꾼다. 실패하면 전의 기록이 남는다. 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> Assign(const NetReferenceUser& user,
                                                 Span<const NetReferenceTarget> targets) noexcept;

    // 이 필드의 기록이 targets와 같아 Assign이 할 일이 없는지다. 고치는 스레드가 없는 동안에는 여러
    // 스레드가 함께 부를 수 있다.
    ROCKS_NETREPLICATION_API bool IsSame(const NetReferenceUser& user,
                                         Span<const NetReferenceTarget> targets) const noexcept;

    // 이 상태의 모든 필드를 뺀다.
    ROCKS_NETREPLICATION_API void RemoveState(NetStateRef state) noexcept;

    ROCKS_NETREPLICATION_API void Clear() noexcept;

    // target(NetReferenceTarget::KeyOf)을 가리키는 필드마다 visit(const NetReferenceUser&)를
    // 부른다. 같은 필드가 여러 번 올 수 있다. 안에서 이 기록을 바꾸지 않는다.
    template <class Visitor>
    void VisitUsers(uint64 target, Visitor&& visit) const noexcept {
        const uint32* first = byTarget_.Find(target);
        for (uint32 at = first != nullptr ? *first : None; at != None;
             at = nodes_[at].nextOfTarget) {
            visit(static_cast<const NetReferenceUser&>(nodes_[at].user));
        }
    }

    // 이 상태의 필드들이 가리키는 대상마다 visit(uint32 field, const NetReferenceTarget&)를 부른다.
    // 같은 대상이 여러 번 올 수 있다. 안에서 이 기록을 바꾸지 않는다.
    template <class Visitor>
    void VisitTargets(NetStateRef state, Visitor&& visit) const noexcept {
        const uint32* first = byState_.Find(StateKey(state));
        for (uint32 at = first != nullptr ? *first : None; at != None;
             at = nodes_[at].nextOfState) {
            visit(uint32{nodes_[at].user.field},
                  static_cast<const NetReferenceTarget&>(nodes_[at].target));
        }
    }

    // 대상이 없는 기록 가운데 앞서 부를 때에도 있던 것마다 visit(const NetReferenceUser&, uint64
    // target)를 부른다. 필드가 가리키는 것이 바뀌면 새 기록이라 다음 번에야 나온다. 안에서 이
    // 기록을 바꾸지 않는다.
    template <class Visitor>
    void VisitLastingMissing(Visitor&& visit) noexcept {
        for (usize at = 0; missing_ != 0 && at < nodes_.Size(); ++at) {
            Node& node = nodes_[at];
            if (!node.target.missing) {
                continue;
            }

            if (node.seenMissing) {
                visit(static_cast<const NetReferenceUser&>(node.user), uint64{node.target.key});
            }

            node.seenMissing = true;
        }
    }

    // 대상이 없는 기록마다 visit(const NetReferenceUser&, uint64 target)를 부른다. 안에서 이 기록을
    // 바꾸지 않는다.
    template <class Visitor>
    void VisitMissing(Visitor&& visit) const noexcept {
        for (usize at = 0; missing_ != 0 && at < nodes_.Size(); ++at) {
            if (nodes_[at].target.missing) {
                visit(static_cast<const NetReferenceUser&>(nodes_[at].user),
                      uint64{nodes_[at].target.key});
            }
        }
    }

    // 기록된 (필드, 대상)의 수다.
    usize Count() const noexcept {
        return count_;
    }

    // 그 가운데 대상이 아직 없는 것의 수다.
    usize MissingCount() const noexcept {
        return missing_;
    }

    // 대상이 없는 것 가운데 레벨에 저장된 이름으로 가리킨 것의 수다(NetReferenceTarget::placed).
    usize MissingPlacedCount() const noexcept {
        return missingPlaced_;
    }

private:
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    struct Node {
        NetReferenceUser user{};
        NetReferenceTarget target{};
        uint32 previousOfTarget = None;
        uint32 nextOfTarget = None;
        uint32 nextOfState = None; // 빈 node면 다음 빈 node다
        bool seenMissing = false;  // VisitLastingMissing이 본 적이 있다
    };

    struct StateKey {
        uint64 value = 0;

        explicit StateKey(NetStateRef ref) noexcept : value(uint64{ref.pool} << 32 | ref.cell) {
        }

        friend bool operator==(const StateKey&, const StateKey&) noexcept = default;
    };

    struct KeyHash {
        uint64 operator()(uint64 target) const noexcept {
            return MixHash(target);
        }

        uint64 operator()(const StateKey& state) const noexcept {
            return MixHash(state.value);
        }
    };

    Result<void> TryAdd(const NetReferenceUser& user, const NetReferenceTarget& target) noexcept;
    // 이 필드의 기록을 앞에서 skip개 건너뛰고 count개까지 뺀다.
    void Drop(const NetReferenceUser& user, usize skip, usize count) noexcept;
    void Release(uint32 at) noexcept;

    Array<Node> nodes_;
    HashMap<uint64, uint32, KeyHash> byTarget_;
    HashMap<StateKey, uint32, KeyHash> byState_;
    uint32 firstFree_ = None;
    usize count_ = 0;
    usize missing_ = 0;
    usize missingPlaced_ = 0;
};

} // namespace rocks::net
