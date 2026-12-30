#include "GraphArrangeInternal.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

// 노드 정렬·분배·쌓기·곧게 펴기 계산이다(Docs/Design/NodeGraph 11.4.9절 GD-V82·GD-V83).
namespace rocks::nodegraph {

namespace arrange_detail {

Result<void> BuildArrangeIndex(Span<const ArrangeNode> nodes, Allocator& allocator,
                               ArrangeIndex& index) noexcept {
    index.slots.Clear();
    index.idRank.Clear();
    for (usize i = 0; i < nodes.Size(); ++i) {
        const ArrangeNode& node = nodes[i];
        if (!math::IsFinite(node.position.x) || !math::IsFinite(node.position.y) ||
            !math::IsFinite(node.size.x) || !math::IsFinite(node.size.y) || node.size.x < 0.0f ||
            node.size.y < 0.0f) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto inserted = index.slots.Insert(Guid(node.node), usize(i));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // id 정렬 순번 — 입력 위치를 id 순으로 줄 세운 뒤 거꾸로 적는다.
    Array<usize> order(allocator);
    if (auto sized = order.TryResize(nodes.Size()); !sized) {
        return sized;
    }

    for (usize i = 0; i < nodes.Size(); ++i) {
        order[i] = i;
    }

    algo::Sort(order.View(), [nodes](usize left, usize right) noexcept {
        return GuidLess(nodes[left].node, nodes[right].node);
    });
    if (auto sized = index.idRank.TryResize(nodes.Size()); !sized) {
        return sized;
    }

    for (usize rank = 0; rank < order.Size(); ++rank) {
        index.idRank[order[rank]] = rank;
    }

    return Result<void>::Success();
}

Result<void> ResolveArrangeLinks(Span<const ArrangeLink> links, const ArrangeIndex& index,
                                 Array<ArrangeLinkSlots>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(links.Size()); !reserved) {
        return reserved;
    }

    for (const ArrangeLink& link : links) {
        const usize* from = index.slots.Find(link.fromNode);
        const usize* to = index.slots.Find(link.toNode);
        if (from == nullptr || to == nullptr || !math::IsFinite(link.fromPinY) ||
            !math::IsFinite(link.toPinY)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (*from == *to) {
            continue;
        }

        if (auto pushed = out.TryPushBack(ArrangeLinkSlots{*from, link.fromPinY, *to, link.toPinY});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace arrange_detail

namespace {

// 정렬 축 위 offset 비율이다(UE EAlignType Minimum·Middle·Maximum).
constexpr float ArrangeMinimumFactor = 0.0f;
constexpr float ArrangeMiddleFactor = 0.5f;
constexpr float ArrangeMaximumFactor = 1.0f;

bool ArrangeHorizontal(GraphAlignment alignment) noexcept {
    return alignment == GraphAlignment::Left || alignment == GraphAlignment::Center ||
           alignment == GraphAlignment::Right;
}

float ArrangeAlignFactor(GraphAlignment alignment) noexcept {
    switch (alignment) {
    case GraphAlignment::Top:
    case GraphAlignment::Left:
        return ArrangeMinimumFactor;
    case GraphAlignment::Middle:
    case GraphAlignment::Center:
        return ArrangeMiddleFactor;
    case GraphAlignment::Bottom:
    case GraphAlignment::Right:
        return ArrangeMaximumFactor;
    }

    return ArrangeMinimumFactor;
}

float ArrangeAxisValue(Vec2 value, bool horizontal) noexcept {
    return horizontal ? value.x : value.y;
}

Vec2 ArrangeWithAxis(Vec2 value, bool horizontal, float axis) noexcept {
    return horizontal ? Vec2{axis, value.y} : Vec2{value.x, axis};
}

// 입력 위치 순서로 바뀐 노드만 out에 담는다.
Result<void> ArrangeEmitChanged(Span<const ArrangeNode> nodes, Span<const Vec2> next,
                                Array<ArrangedPosition>& out) noexcept {
    for (usize i = 0; i < nodes.Size(); ++i) {
        if (next[i].x == nodes[i].position.x && next[i].y == nodes[i].position.y) {
            continue;
        }

        if (auto pushed = out.TryPushBack(ArrangedPosition{nodes[i].node, next[i]}); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ArrangeCopyPositions(Span<const ArrangeNode> nodes, Array<Vec2>& next) noexcept {
    if (auto sized = next.TryResize(nodes.Size()); !sized) {
        return sized;
    }

    for (usize i = 0; i < nodes.Size(); ++i) {
        next[i] = nodes[i].position;
    }

    return Result<void>::Success();
}

// 축 위 key 순(같으면 id 순)으로 입력 위치를 줄 세운다.
struct ArrangeKeyed {
    float key = 0.0f;
    usize idRank = 0;
    usize slot = 0;
};

Result<void> ArrangeSortedSlots(Span<const ArrangeNode> nodes,
                                const arrange_detail::ArrangeIndex& index, bool horizontal,
                                float factor, Array<ArrangeKeyed>& out) noexcept {
    if (auto sized = out.TryResize(nodes.Size()); !sized) {
        return sized;
    }

    for (usize i = 0; i < nodes.Size(); ++i) {
        const float size = ArrangeAxisValue(nodes[i].size, horizontal);
        out[i] = ArrangeKeyed{ArrangeAxisValue(nodes[i].position, horizontal) + size * factor,
                              index.idRank[i], i};
    }

    algo::Sort(out.View(), [](const ArrangeKeyed& left, const ArrangeKeyed& right) noexcept {
        return left.key != right.key ? left.key < right.key : left.idRank < right.idRank;
    });
    return Result<void>::Success();
}

} // namespace

Result<void> AlignNodes(Span<const ArrangeNode> nodes, GraphAlignment alignment,
                        Optional<Guid> cardinal, Allocator& allocator,
                        Array<ArrangedPosition>& out) noexcept {
    out.Clear();
    arrange_detail::ArrangeIndex index(allocator);
    if (auto built = arrange_detail::BuildArrangeIndex(nodes, allocator, index); !built) {
        return built;
    }

    const usize* cardinalSlot = nullptr;
    if (cardinal.HasValue()) {
        cardinalSlot = index.slots.Find(*cardinal);
        if (cardinalSlot == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (nodes.Size() < 2) {
        return Result<void>::Success();
    }

    const bool horizontal = ArrangeHorizontal(alignment);
    const float factor = ArrangeAlignFactor(alignment);
    Array<ArrangeKeyed> sorted(allocator);
    if (auto made = ArrangeSortedSlots(nodes, index, horizontal, factor, sorted); !made) {
        return made;
    }

    float target = 0.0f;
    if (cardinalSlot != nullptr) {
        const ArrangeNode& node = nodes[*cardinalSlot];
        target = ArrangeAxisValue(node.position, horizontal) +
                 ArrangeAxisValue(node.size, horizontal) * factor;
    } else if (factor == ArrangeMinimumFactor) {
        target = sorted[0].key;
    } else if (factor == ArrangeMaximumFactor) {
        target = sorted[sorted.Size() - 1].key;
    } else {
        // 평균은 정렬 순서로 더한다(입력 순서와 무관한 같은 값).
        double sum = 0.0;
        for (const ArrangeKeyed& entry : sorted) {
            sum += static_cast<double>(entry.key);
        }

        target = static_cast<float>(sum / static_cast<double>(sorted.Size()));
    }

    Array<Vec2> next(allocator);
    if (auto copied = ArrangeCopyPositions(nodes, next); !copied) {
        return copied;
    }

    for (usize i = 0; i < nodes.Size(); ++i) {
        const float offset = ArrangeAxisValue(nodes[i].size, horizontal) * factor;
        next[i] = ArrangeWithAxis(next[i], horizontal, target - offset);
    }

    return ArrangeEmitChanged(nodes, next.View(), out);
}

Result<void> DistributeNodes(Span<const ArrangeNode> nodes, GraphAxis axis, Allocator& allocator,
                             Array<ArrangedPosition>& out) noexcept {
    out.Clear();
    arrange_detail::ArrangeIndex index(allocator);
    if (auto built = arrange_detail::BuildArrangeIndex(nodes, allocator, index); !built) {
        return built;
    }

    constexpr usize DistributeMinimumNodes = 3;
    if (nodes.Size() < DistributeMinimumNodes) {
        return Result<void>::Success();
    }

    const bool horizontal = axis == GraphAxis::Horizontal;
    Array<ArrangeKeyed> sorted(allocator);
    if (auto made = ArrangeSortedSlots(nodes, index, horizontal, ArrangeMiddleFactor, sorted);
        !made) {
        return made;
    }

    auto start = [&](usize slot) noexcept {
        return ArrangeAxisValue(nodes[slot].position, horizontal);
    };
    auto extent = [&](usize slot) noexcept {
        return ArrangeAxisValue(nodes[slot].size, horizontal);
    };

    const usize first = sorted[0].slot;
    const usize last = sorted[sorted.Size() - 1].slot;
    float middleSizes = 0.0f;
    for (usize i = 1; i + 1 < sorted.Size(); ++i) {
        middleSizes += extent(sorted[i].slot);
    }

    const float space = start(last) - (start(first) + extent(first));
    const float padding = (space - middleSizes) / static_cast<float>(sorted.Size() - 1);

    Array<Vec2> next(allocator);
    if (auto copied = ArrangeCopyPositions(nodes, next); !copied) {
        return copied;
    }

    float position = start(first) + extent(first) + padding;
    for (usize i = 1; i + 1 < sorted.Size(); ++i) {
        const usize slot = sorted[i].slot;
        next[slot] = ArrangeWithAxis(next[slot], horizontal, position);
        position = position + extent(slot) + padding;
    }

    return ArrangeEmitChanged(nodes, next.View(), out);
}

Result<void> StackNodes(Span<const ArrangeNode> nodes, GraphAxis axis, float padding,
                        Allocator& allocator, Array<ArrangedPosition>& out) noexcept {
    out.Clear();
    if (!math::IsFinite(padding) || padding < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    arrange_detail::ArrangeIndex index(allocator);
    if (auto built = arrange_detail::BuildArrangeIndex(nodes, allocator, index); !built) {
        return built;
    }

    if (nodes.Size() < 2) {
        return Result<void>::Success();
    }

    const bool horizontal = axis == GraphAxis::Horizontal;
    Array<ArrangeKeyed> sorted(allocator);
    if (auto made = ArrangeSortedSlots(nodes, index, horizontal, ArrangeMinimumFactor, sorted);
        !made) {
        return made;
    }

    Array<Vec2> next(allocator);
    if (auto copied = ArrangeCopyPositions(nodes, next); !copied) {
        return copied;
    }

    // 다른 축은 첫 노드에 맞춘다(세로 쌓기는 왼쪽, 가로 쌓기는 위 — UE StackNodes).
    const ArrangeNode& head = nodes[sorted[0].slot];
    const float cross = ArrangeAxisValue(head.position, !horizontal);
    float position = ArrangeAxisValue(head.position, horizontal);
    for (const ArrangeKeyed& entry : sorted) {
        const ArrangeNode& node = nodes[entry.slot];
        next[entry.slot] = horizontal ? Vec2{position, cross} : Vec2{cross, position};
        position = position + ArrangeAxisValue(node.size, horizontal) + padding;
    }

    return ArrangeEmitChanged(nodes, next.View(), out);
}

namespace {

// 곧게 펴기 연결 정의 하나다(UE FConnectionAligner::DefineConnection — owner 쪽에서 본 상대와 핀
// 쌍). direction 0은 출력(owner의 출력 핀 → 상대 입력 핀), 1은 입력이다.
struct StraightenDefinition {
    usize owner = 0;
    uint32 direction = 0;
    usize target = 0;
    float ownerPinY = 0.0f;
    float targetPinY = 0.0f;
};

// 같은 (owner, direction, target) 정의 묶음이다.
struct StraightenGroup {
    usize target = 0;
    usize begin = 0;
    usize end = 0;
};

constexpr uint32 StraightenOutput = 0;
constexpr uint32 StraightenInput = 1;
constexpr uint32 StraightenDirections = 2;
// 사슬 길이 표의 아직 계산하지 않은 값이다.
constexpr uint64 StraightenChainUnset = NumericLimits<uint64>::Max();

class StraightenSolver {
public:
    StraightenSolver(Span<const ArrangeNode> nodes, const arrange_detail::ArrangeIndex& index,
                     Allocator& allocator) noexcept
        : nodes_(nodes), index_(index), allocator_(allocator), definitions_(allocator),
          groups_(allocator), rangeBegin_(allocator), rangeEnd_(allocator), y_(allocator) {
    }

    Result<void> Define(usize owner, uint32 direction, usize target, float ownerPinY,
                        float targetPinY) noexcept {
        return definitions_.TryPushBack(
            StraightenDefinition{owner, direction, target, ownerPinY, targetPinY});
    }

    Result<void> Solve(Array<ArrangedPosition>& out) noexcept {
        if (auto grouped = BuildGroups(); !grouped) {
            return grouped;
        }

        if (auto sized = y_.TryResize(nodes_.Size()); !sized) {
            return sized;
        }

        for (usize i = 0; i < nodes_.Size(); ++i) {
            y_[i] = nodes_[i].position.y;
        }

        // 연결 정의가 있는 노드(UE Connections의 key)를 순위 내림차순, 같으면 id 순으로 줄 세운다.
        struct Ranked {
            usize slot = 0;
            uint64 rank = 0;
            usize idRank = 0;
        };

        Array<uint64> chain[StraightenDirections] = {Array<uint64>(allocator_),
                                                     Array<uint64>(allocator_)};
        for (Array<uint64>& table : chain) {
            if (auto sized = table.TryResize(nodes_.Size()); !sized) {
                return sized;
            }

            for (uint64& value : table) {
                value = StraightenChainUnset;
            }
        }

        Array<usize> path(allocator_);
        Array<Ranked> ranked(allocator_);
        for (usize slot = 0; slot < nodes_.Size(); ++slot) {
            if (!HasDefinitions(slot)) {
                continue;
            }

            uint64 rank = 0;
            for (uint32 direction = 0; direction < StraightenDirections; ++direction) {
                for (usize g = Begin(slot, direction); g < End(slot, direction); ++g) {
                    auto length = ChainLength(groups_[g].target, direction, chain[direction], path);
                    if (!length) {
                        return Result<void>::Failure(length.Error());
                    }

                    rank += length.Value() + 1;
                }
            }

            if (auto pushed = ranked.TryPushBack(Ranked{slot, rank, index_.idRank[slot]});
                !pushed) {
                return pushed;
            }
        }

        algo::Sort(ranked.View(), [](const Ranked& left, const Ranked& right) noexcept {
            return left.rank != right.rank ? left.rank > right.rank : left.idRank < right.idRank;
        });

        Array<uint8> visited(allocator_);
        if (auto sized = visited.TryResize(nodes_.Size()); !sized) {
            return sized;
        }

        usize visitedCount = 0;
        for (const Ranked& entry : ranked) {
            bool done = false;
            for (uint32 direction = StraightenOutput; direction < StraightenDirections;
                 ++direction) {
                if (auto walked = Straighten(entry.slot, direction, visited, visitedCount);
                    !walked) {
                    return walked;
                }

                if (visitedCount == ranked.Size()) {
                    done = true;
                    break;
                }
            }

            if (done) {
                break;
            }
        }

        for (usize i = 0; i < nodes_.Size(); ++i) {
            if (y_[i] == nodes_[i].position.y) {
                continue;
            }

            if (auto pushed = out.TryPushBack(
                    ArrangedPosition{nodes_[i].node, {nodes_[i].position.x, y_[i]}});
                !pushed) {
                out.Clear();
                return pushed;
            }
        }

        return Result<void>::Success();
    }

private:
    // 정의를 (owner, direction, 상대 id, 핀 높이) 순으로 줄 세워 묶는다(UE TMap 순서 대신 결정적).
    Result<void> BuildGroups() noexcept {
        const arrange_detail::ArrangeIndex& index = index_;
        algo::Sort(definitions_.View(), [&index](const StraightenDefinition& left,
                                                 const StraightenDefinition& right) noexcept {
            if (left.owner != right.owner) {
                return left.owner < right.owner;
            }

            if (left.direction != right.direction) {
                return left.direction < right.direction;
            }

            if (left.target != right.target) {
                return index.idRank[left.target] < index.idRank[right.target];
            }

            if (left.ownerPinY != right.ownerPinY) {
                return left.ownerPinY < right.ownerPinY;
            }

            return left.targetPinY < right.targetPinY;
        });
        const usize ranges = nodes_.Size() * StraightenDirections;
        if (auto sized = rangeBegin_.TryResize(ranges); !sized) {
            return sized;
        }

        if (auto sized = rangeEnd_.TryResize(ranges); !sized) {
            return sized;
        }

        for (usize i = 0; i < ranges; ++i) {
            rangeBegin_[i] = 0;
            rangeEnd_[i] = 0;
        }

        usize i = 0;
        while (i < definitions_.Size()) {
            const StraightenDefinition& head = definitions_[i];
            usize j = i + 1;
            while (j < definitions_.Size() && definitions_[j].owner == head.owner &&
                   definitions_[j].direction == head.direction &&
                   definitions_[j].target == head.target) {
                ++j;
            }

            const usize range = head.owner * StraightenDirections + head.direction;
            if (rangeBegin_[range] == rangeEnd_[range]) {
                rangeBegin_[range] = groups_.Size();
            }

            if (auto pushed = groups_.TryPushBack(StraightenGroup{head.target, i, j}); !pushed) {
                return pushed;
            }

            rangeEnd_[range] = groups_.Size();
            i = j;
        }

        return Result<void>::Success();
    }

    usize Begin(usize slot, uint32 direction) const noexcept {
        return rangeBegin_[slot * StraightenDirections + direction];
    }

    usize End(usize slot, uint32 direction) const noexcept {
        return rangeEnd_[slot * StraightenDirections + direction];
    }

    bool HasDefinitions(usize slot) const noexcept {
        return Begin(slot, StraightenOutput) != End(slot, StraightenOutput) ||
               Begin(slot, StraightenInput) != End(slot, StraightenInput);
    }

    // 1:1 연결만 따라간 가장 긴 사슬 길이다(UE FindLongestUniqueChain — 계산 중인 노드로 돌아오면
    // 0). 재귀 대신 경로를 쌓는다.
    Result<uint64> ChainLength(usize start, uint32 direction, Array<uint64>& table,
                               Array<usize>& path) noexcept {
        path.Clear();
        usize current = start;
        bool reachedKnown = false;
        while (true) {
            if (table[current] != StraightenChainUnset) {
                reachedKnown = true;
                break;
            }

            table[current] = 0;
            if (auto pushed = path.TryPushBack(usize(current)); !pushed) {
                return Result<uint64>::Failure(pushed.Error());
            }

            if (End(current, direction) - Begin(current, direction) != 1) {
                break;
            }

            current = groups_[Begin(current, direction)].target;
        }

        uint64 length = reachedKnown ? table[current] + 1 : 0;
        for (usize i = path.Size(); i > 0; --i) {
            table[path[i - 1]] = length;
            length = length + 1;
        }

        return Result<uint64>::Success(table[start]);
    }

    // 노드에서 한 방향으로 상대를 옮기고 옮긴 상대에서 이어 간다(UE StraightenConnectionsForNode —
    // 재귀 대신 frame을 쌓는다).
    Result<void> Straighten(usize start, uint32 direction, Array<uint8>& visited,
                            usize& visitedCount) noexcept {
        struct Frame {
            usize node = 0;
            usize cursor = 0;
        };

        Array<Frame> stack(allocator_);
        if (auto pushed = stack.TryPushBack(Frame{start, Begin(start, direction)}); !pushed) {
            return pushed;
        }

        auto visit = [&](usize slot) noexcept {
            if (visited[slot] == 0) {
                visited[slot] = 1;
                ++visitedCount;
            }
        };

        while (!stack.IsEmpty()) {
            Frame& frame = stack[stack.Size() - 1];
            if (frame.cursor >= End(frame.node, direction)) {
                // 줄이기는 실패하지 않는다.
                (void)stack.TryResize(stack.Size() - 1);
                continue;
            }

            const StraightenGroup& group = groups_[frame.cursor];
            ++frame.cursor;
            if (visited[group.target] != 0) {
                continue;
            }

            float delta = 0.0f;
            for (usize d = group.begin; d < group.end; ++d) {
                const StraightenDefinition& definition = definitions_[d];
                delta += (y_[frame.node] + definition.ownerPinY) -
                         (y_[group.target] + definition.targetPinY);
            }

            y_[group.target] += delta / static_cast<float>(group.end - group.begin);
            const usize owner = frame.node;
            const usize target = group.target;
            visit(owner);
            visit(target);
            if (auto pushed = stack.TryPushBack(Frame{target, Begin(target, direction)}); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Span<const ArrangeNode> nodes_;
    const arrange_detail::ArrangeIndex& index_;
    Allocator& allocator_;
    Array<StraightenDefinition> definitions_;
    Array<StraightenGroup> groups_;
    Array<usize> rangeBegin_;
    Array<usize> rangeEnd_;
    Array<float> y_;
};

} // namespace

Result<void> StraightenConnections(Span<const ArrangeNode> nodes, Span<const ArrangeLink> links,
                                   Optional<Guid> anchor, Allocator& allocator,
                                   Array<ArrangedPosition>& out) noexcept {
    out.Clear();
    arrange_detail::ArrangeIndex index(allocator);
    if (auto built = arrange_detail::BuildArrangeIndex(nodes, allocator, index); !built) {
        return built;
    }

    Array<arrange_detail::ArrangeLinkSlots> slots(allocator);
    if (auto resolved = arrange_detail::ResolveArrangeLinks(links, index, slots); !resolved) {
        return resolved;
    }

    const usize* anchorSlot = nullptr;
    if (anchor.HasValue()) {
        anchorSlot = index.slots.Find(*anchor);
        if (anchorSlot == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    StraightenSolver solver(nodes, index, allocator);
    for (const arrange_detail::ArrangeLinkSlots& link : slots) {
        if (anchorSlot != nullptr) {
            // 기준 노드 쪽에서만 정의한다(UE 핀 메뉴·마우스 아래 핀 — 상대만 움직인다).
            if (link.from == *anchorSlot) {
                if (auto defined = solver.Define(link.from, StraightenOutput, link.to,
                                                 link.fromPinY, link.toPinY);
                    !defined) {
                    return defined;
                }
            } else if (link.to == *anchorSlot) {
                if (auto defined = solver.Define(link.to, StraightenInput, link.from, link.toPinY,
                                                 link.fromPinY);
                    !defined) {
                    return defined;
                }
            } else {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            continue;
        }

        // 선택 연결은 두 끝에서 한 번씩 정의한다(UE SGraphPanel::StraightenConnections).
        if (auto defined =
                solver.Define(link.from, StraightenOutput, link.to, link.fromPinY, link.toPinY);
            !defined) {
            return defined;
        }

        if (auto defined =
                solver.Define(link.to, StraightenInput, link.from, link.toPinY, link.fromPinY);
            !defined) {
            return defined;
        }
    }

    return solver.Solve(out);
}

} // namespace rocks::nodegraph
