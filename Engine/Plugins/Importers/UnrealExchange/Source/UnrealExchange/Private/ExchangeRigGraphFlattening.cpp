#include "ExchangeRigGraphFlattening.h"

#include <Core/Move.h>

#include "ExchangeJsonRead.h"

namespace rocks::exchange_detail {

namespace exchange_rig_graph_flattening {

using Row = ExchangeControlRigRow;

bool IsSameName(StringView left, StringView right) noexcept {
    return left.ByteCount() == right.ByteCount() &&
           left.StartsWith(right, StringComparison::IgnoreAsciiCase);
}

} // namespace exchange_rig_graph_flattening

Result<void> ExchangeRigGraphFlattening::Run() noexcept {
    for (uint32 node = 0; node < data_.nodes.Size(); ++node) {
        for (uint32 pin = 0; pin < data_.nodes[node].pinCount; ++pin) {
            if (auto added = data_.pinNodes.TryPushBack(node); !added) {
                return added;
            }
        }
    }

    auto done = FindOwners();
    if (!done) {
        return done;
    }

    FindRoots();
    done = FindBoundaries();
    if (!done) {
        return done;
    }

    ReadArguments();
    done = AddOuterVariables();
    done = done ? IndexExecution() : Move(done);
    done = done ? OpenBoundaries() : Move(done);
    return done ? MoveLinks() : Move(done);
}

Result<void> ExchangeRigGraphFlattening::FindOwners() noexcept {
    using namespace exchange_rig_graph_flattening;

    HashMap<StringView, uint32> byPath(allocator_);
    for (uint32 graph = 0; graph < data_.graphs.Size(); ++graph) {
        const auto added = byPath.Insert(data_.graphs[graph].path, graph);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value() == InsertOutcome::AlreadyPresent) {
            return context_.CorruptRow(Row::Graphs, data_.graphs[graph].path);
        }
    }

    for (uint32 node = 0; node < data_.nodes.Size(); ++node) {
        if (data_.nodes[node].kind != ExchangeRigNodeKind::Collapse) {
            continue;
        }

        StringView path;
        const uint32* const found =
            ReadString(Member(data_.nodes[node].json, "graph"), path) ? byPath.Find(path) : nullptr;
        if (found == nullptr || data_.graphs[*found].role != ExchangeRigGraphRole::Collapse) {
            continue;
        }

        if (data_.graphs[*found].owner != ExchangeRigNone) {
            return context_.CorruptRow(Row::Graphs, path);
        }

        data_.graphs[*found].owner = node;
        data_.nodes[node].inner = *found;
    }

    return Result<void>::Success();
}

void ExchangeRigGraphFlattening::FindRoots() noexcept {
    for (uint32 graph = 0; graph < data_.graphs.Size(); ++graph) {
        uint32 root = graph;
        // 자기를 담은 그래프는 뿌리에 닿지 못한다.
        for (usize step = 0; step <= data_.graphs.Size() && root != ExchangeRigNone &&
                             data_.graphs[root].role == ExchangeRigGraphRole::Collapse;
             ++step) {
            const uint32 owner = data_.graphs[root].owner;
            root = owner != ExchangeRigNone ? data_.nodes[owner].graph : ExchangeRigNone;
        }

        const bool isFound =
            root != ExchangeRigNone && data_.graphs[root].role != ExchangeRigGraphRole::Collapse;
        data_.graphs[graph].root = isFound ? root : ExchangeRigNone;
    }
}

Result<void> ExchangeRigGraphFlattening::FindBoundaries() noexcept {
    using namespace exchange_rig_graph_flattening;

    for (usize graph = 0; graph < data_.graphs.Size(); ++graph) {
        auto added = entries_.TryPushBack(ExchangeRigNone);
        added = added ? returns_.TryPushBack(ExchangeRigNone) : Move(added);
        if (!added) {
            return added;
        }
    }

    for (uint32 node = 0; node < data_.nodes.Size(); ++node) {
        ExchangeRigSourceNode& source = data_.nodes[node];
        const bool isEntry = source.kind == ExchangeRigNodeKind::FunctionEntry;
        if (!isEntry && source.kind != ExchangeRigNodeKind::FunctionReturn) {
            continue;
        }

        if (data_.graphs[source.graph].role == ExchangeRigGraphRole::Event) {
            // 옛 에셋에는 이벤트 그래프에 남은 것이 있다. UE에서 돌지 않는다.
            source.kind = ExchangeRigNodeKind::Unknown;
            continue;
        }

        uint32& place = isEntry ? entries_[source.graph] : returns_[source.graph];
        if (place != ExchangeRigNone) {
            return context_.CorruptRow(Row::Graphs, source.name);
        }

        place = node;
    }

    for (uint32 graph = 0; graph < data_.graphs.Size(); ++graph) {
        if (data_.graphs[graph].role == ExchangeRigGraphRole::Function &&
            entries_[graph] == ExchangeRigNone) {
            return context_.CorruptRow(Row::Graphs, data_.graphs[graph].path);
        }
    }

    return Result<void>::Success();
}

uint32 ExchangeRigGraphFlattening::FindPin(uint32 node, StringView name) const noexcept {
    if (node == ExchangeRigNone) {
        return ExchangeRigNone;
    }

    const ExchangeRigSourceNode& source = data_.nodes[node];
    for (uint32 pin = source.firstPin; pin < source.firstPin + source.pinCount; ++pin) {
        if (exchange_rig_graph_flattening::IsSameName(data_.pins[pin].name, name)) {
            return pin;
        }
    }

    return ExchangeRigNone;
}

Result<void> ExchangeRigGraphFlattening::AddNode(ExchangeRigNodeKind kind, uint32 like,
                                                 uint32 pin) noexcept {
    ExchangeRigSourceNode node;
    node.name = data_.nodes[like].name;
    node.kind = kind;
    node.position = data_.nodes[like].position;
    node.graph = data_.nodes[like].graph;
    node.firstPin = pin;
    node.pinCount = 1;
    data_.pinNodes[pin] = static_cast<uint32>(data_.nodes.Size());
    return data_.nodes.TryPushBack(node);
}

// --- 함수의 인자와 바깥 변수 ---

void ExchangeRigGraphFlattening::ReadArguments() noexcept {
    for (uint32 node = 0; node < data_.nodes.Size(); ++node) {
        ExchangeRigSourceNode& source = data_.nodes[node];
        if (source.kind != ExchangeRigNodeKind::Variable ||
            source.scope != ExchangeRigVariableScope::Argument || !source.isGetter) {
            continue;
        }

        // 시작 노드의 핀을 가리키는 변수는 그 핀이다. 없으면 없는 변수를 읽는 노드로 남는다.
        const uint32 given = FindPin(entries_[source.graph], source.variable);
        const uint32 value = FindPin(node, "Value");
        if (given != ExchangeRigNone && value != ExchangeRigNone) {
            source.argument = given;
        }
    }
}

Result<void> ExchangeRigGraphFlattening::AddOuterVariables() noexcept {
    for (uint32 graph = 0; graph < data_.graphs.Size(); ++graph) {
        if (data_.graphs[graph].role != ExchangeRigGraphRole::Function) {
            continue;
        }

        const uint32 entry = entries_[graph];
        const uint32 first = data_.nodes[entry].firstPin;
        for (uint32 pin = first; pin < first + data_.nodes[entry].pinCount; ++pin) {
            if (!data_.pins[pin].isOuterVariable) {
                continue;
            }

            ExchangeRigSourcePin value = data_.pins[pin];
            value.name = "Value";
            const uint32 made = static_cast<uint32>(data_.pins.Size());
            auto done = data_.pins.TryPushBack(value);
            done = done ? data_.pinNodes.TryPushBack(0) : Move(done);
            done = done ? AddNode(ExchangeRigNodeKind::Variable, entry, made) : Move(done);
            const auto moved =
                done ? givers_.Insert(pin, made) : Result<InsertOutcome>::Failure(done.Error());
            if (!moved) {
                return Result<void>::Failure(moved.Error());
            }

            ExchangeRigSourceNode& getter = data_.nodes[data_.nodes.Size() - 1];
            getter.name = data_.pins[pin].name;
            getter.variable = data_.pins[pin].name;
            getter.isGetter = true;
        }
    }

    return Result<void>::Success();
}

// --- 경계 ---

uint32 ExchangeRigGraphFlattening::InnerOf(uint32 node) const noexcept {
    return data_.nodes[node].kind == ExchangeRigNodeKind::Collapse
               ? data_.nodes[node].inner
               : static_cast<uint32>(ExchangeRigNone);
}

bool ExchangeRigGraphFlattening::IsInnerBoundary(uint32 node) const noexcept {
    const ExchangeRigSourceNode& source = data_.nodes[node];
    return (source.kind == ExchangeRigNodeKind::FunctionEntry ||
            source.kind == ExchangeRigNodeKind::FunctionReturn) &&
           data_.graphs[source.graph].owner != ExchangeRigNone;
}

Result<void> ExchangeRigGraphFlattening::IndexExecution() noexcept {
    for (uint32 link = 0; link < data_.links.Size(); ++link) {
        const ExchangeRigPinPlace& from = data_.links[link].from;
        const bool isCrossing = IsInnerBoundary(from.node) || InnerOf(from.node) != ExchangeRigNone;
        if (!isCrossing || !data_.pins[from.pin].isExecute) {
            continue;
        }

        if (const auto added = nextLinks_.Insert(from.pin, link); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigGraphFlattening::OpenBoundaries() noexcept {
    // 더한 노드는 접은 노드가 아니다.
    const uint32 count = static_cast<uint32>(data_.nodes.Size());
    for (uint32 node = 0; node < count; ++node) {
        const uint32 inner = InnerOf(node);
        if (inner == ExchangeRigNone) {
            continue;
        }

        if (auto opened = OpenBoundary(node, inner); !opened) {
            return opened;
        }
    }

    return Result<void>::Success();
}

Result<void> ExchangeRigGraphFlattening::OpenBoundary(uint32 node, uint32 inner) noexcept {
    using namespace exchange_rig_graph_flattening;

    const uint32 entry = entries_[inner];
    const uint32 end = returns_[inner];
    const uint32 first = data_.nodes[node].firstPin;
    for (uint32 pin = first; pin < first + data_.nodes[node].pinCount; ++pin) {
        const ExchangeRigSourcePin source = data_.pins[pin];
        const bool isGiven = source.direction != ExchangeRigPinDirection::Output;
        const bool isTaken = source.direction == ExchangeRigPinDirection::Output ||
                             source.direction == ExchangeRigPinDirection::IO;
        const uint32 given = isGiven ? FindPin(entry, source.name) : ExchangeRigNone;
        const uint32 taken = isTaken ? FindPin(end, source.name) : ExchangeRigNone;
        if ((isGiven && given == ExchangeRigNone) || (isTaken && taken == ExchangeRigNone)) {
            return context_.CorruptRow(Row::Graphs, data_.nodes[node].name);
        }

        if (source.isExecute) {
            continue;
        }

        // 안에서 시작을 읽던 것은 접은 노드의 핀을, 밖에서 접은 노드를 읽던 것은 끝의 핀을 읽는다.
        auto moved = isGiven ? givers_.Insert(given, pin)
                             : Result<InsertOutcome>::Success(InsertOutcome::Inserted);
        moved = moved && isTaken ? givers_.Insert(pin, taken) : Move(moved);
        auto done = moved ? Result<void>::Success() : Result<void>::Failure(moved.Error());
        done = done && isGiven ? AddNode(ExchangeRigNodeKind::Reroute, node, pin) : Move(done);
        done = done && isTaken ? AddNode(ExchangeRigNodeKind::Reroute, end, taken) : Move(done);
        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

uint32 ExchangeRigGraphFlattening::FollowExecution(uint32 link) const noexcept {
    for (usize step = 0; step <= data_.links.Size(); ++step) {
        const ExchangeRigPinPlace& to = data_.links[link].to;
        const StringView name = data_.pins[to.pin].name;
        uint32 next = ExchangeRigNone;
        if (const uint32 inner = InnerOf(to.node); inner != ExchangeRigNone) {
            next = FindPin(entries_[inner], name);
        } else if (IsInnerBoundary(to.node)) {
            next = FindPin(data_.graphs[data_.nodes[to.node].graph].owner, name);
        } else {
            return link;
        }

        const uint32* const following = next != ExchangeRigNone ? nextLinks_.Find(next) : nullptr;
        if (following == nullptr) {
            break;
        }

        link = *following;
    }

    return ExchangeRigNone;
}

// --- 연결 ---

Result<void> ExchangeRigGraphFlattening::MoveLinks() noexcept {
    Array<ExchangeRigSourceLink> moved(allocator_);
    for (uint32 index = 0; index < data_.links.Size(); ++index) {
        ExchangeRigSourceLink link = data_.links[index];
        if (data_.pins[link.from.pin].isExecute) {
            const bool isInside =
                IsInnerBoundary(link.from.node) || InnerOf(link.from.node) != ExchangeRigNone;
            const uint32 last = isInside ? ExchangeRigNone : FollowExecution(index);
            if (last == ExchangeRigNone) {
                continue;
            }

            link.to = data_.links[last].to;
        } else {
            const uint32 argument = data_.nodes[link.from.node].argument;
            link.from.pin = argument != ExchangeRigNone ? argument : link.from.pin;
            const uint32* const giver = givers_.Find(link.from.pin);
            link.from.pin = giver != nullptr ? *giver : link.from.pin;
            link.from.node = data_.pinNodes[link.from.pin];
            link.to.node = data_.pinNodes[link.to.pin];
        }

        if (auto kept = moved.TryPushBack(link); !kept) {
            return kept;
        }
    }

    for (uint32 node = 0; node < data_.nodes.Size(); ++node) {
        if (InnerOf(node) == ExchangeRigNone && !IsInnerBoundary(node) &&
            data_.nodes[node].argument == ExchangeRigNone) {
            continue;
        }

        // 그래프의 owner와 노드의 inner는 다시 접을 때 쓴다.
        data_.nodes[node].kind = ExchangeRigNodeKind::Boundary;
        data_.nodes[node].pinCount = 0;
    }

    // 연결은 내는 노드가 있는 그래프의 것이다. 그래프마다 이어져 있도록 다시 늘어놓는다.
    Array<uint32> counts(allocator_);
    if (auto sized = counts.TryResize(data_.graphs.Size()); !sized) {
        return sized;
    }

    for (const ExchangeRigSourceLink& link : moved) {
        ++counts[data_.nodes[link.from.node].graph];
    }

    uint32 next = 0;
    for (uint32 graph = 0; graph < data_.graphs.Size(); ++graph) {
        data_.graphs[graph].firstLink = next;
        data_.graphs[graph].linkCount = counts[graph];
        next += counts[graph];
        counts[graph] = data_.graphs[graph].firstLink;
    }

    data_.links.Clear();
    if (auto sized = data_.links.TryResize(moved.Size()); !sized) {
        return sized;
    }

    for (const ExchangeRigSourceLink& link : moved) {
        data_.links[counts[data_.nodes[link.from.node].graph]++] = link;
    }

    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
