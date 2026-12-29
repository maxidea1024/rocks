#include "ExchangeRigExecutionOrder.h"

#include "ExchangeRigNodeTraits.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/HashSet.h>
#include <Core/Move.h>

namespace rocks::exchange_detail {

Result<void> ExchangeRigExecutionOrder::Build() noexcept {
    const Span<const ExchangeRigSourceNode> nodes = source_.Nodes();
    for (const ExchangeRigSourceNode& node : nodes) {
        Place place;
        for (const ExchangeRigSourcePin& pin : source_.PinsOf(node)) {
            place.isExecuted = place.isExecuted || pin.isExecute;
        }

        if (node.kind == ExchangeRigNodeKind::FunctionReturn && !place.isExecuted) {
            // 값 함수의 끝은 언제나 돈다.
            place.isExecuted = true;
            place.isReached = true;
        }

        if (auto added = places_.TryPushBack(place); !added) {
            return added;
        }
    }

    FindParents();
    auto found = FindDepths();
    found = found ? FindUsers() : Move(found);
    return found ? IndexUsers() : Move(found);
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
    constexpr uint32 InProgress = NumericLimits<uint32>::Max();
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
            const ExchangeRigSourceNode& source = source_.Nodes()[path[left - 1]];
            place.isReached =
                place.isReached || (isRoot ? source.kind == ExchangeRigNodeKind::FunctionEntry ||
                                                 IsExchangeRigEvent(source)
                                           : places_[place.parent].isReached);
            place.where = path[left - 1];
            if (!isRoot) {
                const bool isBody = IsExchangeRigLoop(source_.Nodes()[place.parent]) &&
                                    source_.Pins()[place.parentPin].name != ExchangeRigCompletedPin;
                place.loop = isBody ? place.parent : places_[place.parent].loop;
            }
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

Result<void> ExchangeRigExecutionOrder::IndexUsers() noexcept {
    if (auto sized = firstUser_.TryResize(places_.Size() + 1); !sized) {
        return sized;
    }

    const auto forEachUse = [&](auto&& visit) noexcept {
        for (const ExchangeRigSourceGraph& graph : source_.Graphs()) {
            for (const ExchangeRigSourceLink& link : source_.LinksOf(graph)) {
                if (!places_[link.from.node].isExecuted) {
                    visit(link.from.node, link.to.node);
                }
            }
        }
    };
    uint32 total = 0;
    forEachUse([&](uint32 from, uint32) noexcept {
        ++firstUser_[from];
        ++total;
    });
    if (auto sized = users_.TryResize(total); !sized) {
        return sized;
    }

    // 끝 자리에서 시작해 하나씩 당겨 채우면 첫 자리가 남는다.
    uint32 end = 0;
    for (uint32& first : firstUser_) {
        end += first;
        first = end;
    }

    forEachUse([&](uint32 from, uint32 to) noexcept { users_[--firstUser_[from]] = to; });
    return Result<void>::Success();
}

Result<void> ExchangeRigExecutionOrder::FindExecutedUsers(uint32 node,
                                                          Array<uint32>& out) const noexcept {
    if (places_[node].isExecuted) {
        return out.TryPushBack(node);
    }

    HashSet<uint32> seen(allocator_);
    Array<uint32> waiting(allocator_);
    auto kept = waiting.TryPushBack(node);
    for (usize next = 0; next < waiting.Size() && kept; ++next) {
        const uint32 current = waiting[next];
        for (uint32 index = firstUser_[current]; index < firstUser_[current + 1] && kept; ++index) {
            const uint32 user = users_[index];
            const auto added = seen.Add(user);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (added.Value() == InsertOutcome::Inserted) {
                kept = places_[user].isExecuted ? out.TryPushBack(user) : waiting.TryPushBack(user);
            }
        }
    }

    return kept;
}

bool ExchangeRigExecutionOrder::AlwaysRuns(uint32 node, uint32 pin) const noexcept {
    const ExchangeRigSourceNode& source = source_.Nodes()[node];
    if (source_.Pins()[pin].name == ExchangeRigCompletedPin ||
        ExchangeRigTypeName(source) == "RigVMFunction_Sequence") {
        return true;
    }

    // 출력이 하나뿐이면 갈래가 아니다.
    for (uint32 other = source.firstPin; other < source.firstPin + source.pinCount; ++other) {
        const ExchangeRigSourcePin& candidate = source_.Pins()[other];
        if (other != pin && candidate.isExecute &&
            candidate.direction != ExchangeRigPinDirection::Input) {
            return false;
        }
    }

    return true;
}

uint32 ExchangeRigExecutionOrder::FirstPlace(uint32 place, Array<uint32>& users) const noexcept {
    while (!users.Contains(place)) {
        // 실행 핀은 적힌 차례로 돈다. Completed는 언제나 마지막에 있다.
        uint32 first = ExchangeRigNone;
        for (const uint32 user : users) {
            const uint32 pin = PinFrom(place, user);
            first = pin < first ? pin : first;
        }

        if (first == ExchangeRigNone || !AlwaysRuns(place, first)) {
            return place;
        }

        usize count = 0;
        uint32 next = ExchangeRigNone;
        for (const uint32 user : users) {
            if (PinFrom(place, user) == first) {
                next = count == 0 ? user : Common(next, user);
                users[count++] = user;
            }
        }

        while (users.Size() > count) {
            (void)users.TryPopBack();
        }

        place = next;
    }

    return place;
}

Result<void> ExchangeRigExecutionOrder::FindPlaces(uint32 node, Array<uint32>& out) const noexcept {
    Array<uint32> users(allocator_);
    if (auto found = FindExecutedUsers(node, users); !found) {
        return found;
    }

    const usize first = out.Size();
    for (const uint32 user : users) {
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

    Array<uint32> inside(allocator_);
    for (usize index = first; index < out.Size(); ++index) {
        inside.Clear();
        for (const uint32 user : users) {
            if (Common(out[index], user) == out[index]) {
                if (auto added = inside.TryPushBack(user); !added) {
                    return added;
                }
            }
        }

        out[index] = FirstPlace(out[index], inside);
    }

    return Result<void>::Success();
}

Result<bool> ExchangeRigExecutionOrder::IsUsedInLoop(uint32 node, uint32 loop) const noexcept {
    Array<uint32> users(allocator_);
    if (auto found = FindExecutedUsers(node, users); !found) {
        return Result<bool>::Failure(found.Error());
    }

    bool isInside = false;
    for (const uint32 user : users) {
        isInside = isInside || IsInLoop(user, loop);
    }

    return Result<bool>::Success(bool(isInside));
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

bool ExchangeRigExecutionOrder::IsInLoop(uint32 node, uint32 loop) const noexcept {
    uint32 current = Loop(node);
    while (current != ExchangeRigNone && current != loop) {
        current = places_[current].loop;
    }

    return current == loop;
}

bool ExchangeRigExecutionOrder::ChangesValues(uint32 loop) const noexcept {
    for (uint32 node = 0; node < places_.Size(); ++node) {
        if (!places_[node].isExecuted || !IsInLoop(node, loop)) {
            continue;
        }

        const ExchangeRigSourceNode& source = source_.Nodes()[node];
        if (source.kind != ExchangeRigNodeKind::Unit &&
            source.kind != ExchangeRigNodeKind::Dispatch) {
            // 변수를 쓰거나 다른 그래프를 부른다.
            return true;
        }

        for (const ExchangeRigSourcePin& pin : source_.PinsOf(source)) {
            if (!pin.isExecute && pin.direction == ExchangeRigPinDirection::IO) {
                return true;
            }
        }
    }

    return false;
}

uint32 ExchangeRigExecutionOrder::PinFrom(uint32 ancestor, uint32 node) const noexcept {
    uint32 current = node;
    while (current != ExchangeRigNone && places_[current].parent != ancestor) {
        current = places_[current].parent;
    }

    return current != ExchangeRigNone ? places_[current].parentPin
                                      : static_cast<uint32>(ExchangeRigNone);
}

} // namespace rocks::exchange_detail
