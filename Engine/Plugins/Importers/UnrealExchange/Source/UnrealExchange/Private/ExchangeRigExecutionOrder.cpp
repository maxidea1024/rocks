#include "ExchangeRigExecutionOrder.h"

#include "ExchangeRigNodeTraits.h"

#include <Core/Move.h>

namespace rocks::exchange_detail {

Result<void> ExchangeRigExecutionOrder::Build() noexcept {
    const Span<const ExchangeRigSourceNode> nodes = source_.Nodes();
    for (const ExchangeRigSourceNode& node : nodes) {
        Place place;
        for (const ExchangeRigSourcePin& pin : source_.PinsOf(node)) {
            place.isExecuted = place.isExecuted || pin.isExecute;
        }

        if (auto added = places_.TryPushBack(place); !added) {
            return added;
        }
    }

    FindParents();
    auto found = FindDepths();
    return found ? FindUsers() : Move(found);
}

void ExchangeRigExecutionOrder::FindParents() noexcept {
    for (const ExchangeRigSourceGraph& graph : source_.Graphs()) {
        for (const ExchangeRigSourceLink& link : source_.LinksOf(graph)) {
            Place& target = places_[link.to.node];
            if (source_.Pins()[link.to.pin].isExecute && target.parent == ExchangeRigNone &&
                link.from.node != link.to.node) {
                target.parent = link.from.node;
                target.parentPin = link.from.pin;
            }
        }
    }
}

Result<void> ExchangeRigExecutionOrder::FindDepths() noexcept {
    constexpr uint32 InProgress = 0xFFFFFFFF;
    Array<uint32> path(allocator_);
    for (uint32 node = 0; node < places_.Size(); ++node) {
        uint32 current = node;
        path.Clear();
        while (current != ExchangeRigNone && places_[current].isExecuted &&
               places_[current].depth == 0) {
            places_[current].depth = InProgress;
            if (auto added = path.TryPushBack(current); !added) {
                return added;
            }

            const uint32 parent = places_[current].parent;
            if (parent != ExchangeRigNone && places_[parent].depth == InProgress) {
                // 깨진 문서의 고리다. 여기서 끊는다.
                places_[current].parent = ExchangeRigNone;
                break;
            }

            current = parent;
        }

        for (usize left = path.Size(); left > 0; --left) {
            Place& place = places_[path[left - 1]];
            const bool isRoot = place.parent == ExchangeRigNone;
            place.depth = isRoot ? 1 : places_[place.parent].depth + 1;
            place.isReached = isRoot ? IsExchangeRigEvent(source_.Nodes()[path[left - 1]])
                                     : places_[place.parent].isReached;
            place.where = path[left - 1];
        }
    }

    return Result<void>::Success();
}

void ExchangeRigExecutionOrder::AddUser(uint32 node, const Place& user) noexcept {
    Place& place = places_[node];
    place.isReached = place.isReached || user.isReached;
    if (user.where == ExchangeRigNone && !user.hasUser && !user.isExecuted) {
        // 아무도 쓰지 않는 값 노드다.
        return;
    }

    place.where = place.hasUser ? Common(place.where, user.where) : user.where;
    place.hasUser = true;
}

Result<void> ExchangeRigExecutionOrder::FindUsers() noexcept {
    const auto forEachSource = [&](uint32 node, auto&& visit) noexcept {
        const ExchangeRigSourceNode& source = source_.Nodes()[node];
        for (uint32 pin = source.firstPin; pin < source.firstPin + source.pinCount; ++pin) {
            for (const uint32 link : source_.LinksInto(pin)) {
                const uint32 from = source_.Link(link).from.node;
                if (!places_[from].isExecuted) {
                    visit(from);
                }
            }
        }
    };

    Array<uint32> ready(allocator_);
    for (uint32 node = 0; node < places_.Size(); ++node) {
        if (places_[node].isExecuted) {
            forEachSource(node, [&](uint32 from) noexcept { AddUser(from, places_[node]); });
        } else {
            forEachSource(node, [&](uint32 from) noexcept { ++places_[from].waiting; });
        }
    }

    for (uint32 node = 0; node < places_.Size(); ++node) {
        if (!places_[node].isExecuted && places_[node].waiting == 0) {
            if (auto added = ready.TryPushBack(node); !added) {
                return added;
            }
        }
    }

    // 쓰는 노드를 모두 본 값 노드부터 차례로 본다. 고리에 든 것은 남는다.
    auto kept = Result<void>::Success();
    for (usize next = 0; next < ready.Size() && kept; ++next) {
        const uint32 node = ready[next];
        forEachSource(node, [&](uint32 from) noexcept {
            AddUser(from, places_[node]);
            if (--places_[from].waiting == 0 && kept) {
                kept = ready.TryPushBack(from);
            }
        });
    }

    return kept;
}

Result<void> ExchangeRigExecutionOrder::FindPlaces(uint32 node, Array<uint32>& out) const noexcept {
    Array<bool> uses(allocator_);
    if (auto sized = uses.TryResize(places_.Size()); !sized) {
        return sized;
    }

    // 값 노드만 거쳐 node에 닿는 노드를 모두 찾는다.
    uses[node] = true;
    bool hasMore = true;
    while (hasMore) {
        hasMore = false;
        for (const ExchangeRigSourceGraph& graph : source_.Graphs()) {
            for (const ExchangeRigSourceLink& link : source_.LinksOf(graph)) {
                if (uses[link.from.node] && !places_[link.from.node].isExecuted &&
                    !uses[link.to.node]) {
                    uses[link.to.node] = true;
                    hasMore = true;
                }
            }
        }
    }

    const usize first = out.Size();
    for (uint32 user = 0; user < places_.Size(); ++user) {
        if (!uses[user] || !places_[user].isExecuted) {
            continue;
        }

        bool isKnown = false;
        for (usize index = first; index < out.Size() && !isKnown; ++index) {
            const uint32 common = Common(out[index], user);
            isKnown = common != ExchangeRigNone;
            out[index] = isKnown ? common : out[index];
        }

        if (!isKnown) {
            if (auto added = out.TryPushBack(user); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

uint32 ExchangeRigExecutionOrder::Common(uint32 left, uint32 right) const noexcept {
    while (left != right && left != ExchangeRigNone && right != ExchangeRigNone) {
        if (places_[left].depth >= places_[right].depth) {
            left = places_[left].parent;
        } else {
            right = places_[right].parent;
        }
    }

    return left == right ? left : ExchangeRigNone;
}

uint32 ExchangeRigExecutionOrder::Loop(uint32 node) const noexcept {
    uint32 current = places_[node].where;
    while (current != ExchangeRigNone) {
        const uint32 parent = places_[current].parent;
        if (parent != ExchangeRigNone && IsExchangeRigLoop(source_.Nodes()[parent]) &&
            source_.Pins()[places_[current].parentPin].name != ExchangeRigCompletedPin) {
            return parent;
        }

        current = parent;
    }

    return ExchangeRigNone;
}

uint32 ExchangeRigExecutionOrder::PinFrom(uint32 loop, uint32 node) const noexcept {
    uint32 current = places_[node].where;
    while (current != ExchangeRigNone && places_[current].parent != loop) {
        current = places_[current].parent;
    }

    return current != ExchangeRigNone ? places_[current].parentPin : ExchangeRigNone;
}

bool ExchangeRigExecutionOrder::IsInLoop(uint32 node, uint32 loop) const noexcept {
    const uint32 pin = PinFrom(loop, node);
    return pin != ExchangeRigNone && source_.Pins()[pin].name != ExchangeRigCompletedPin;
}

bool ExchangeRigExecutionOrder::IsAfterLoop(uint32 node, uint32 loop) const noexcept {
    const uint32 pin = PinFrom(loop, node);
    return pin != ExchangeRigNone && source_.Pins()[pin].name == ExchangeRigCompletedPin;
}

} // namespace rocks::exchange_detail
