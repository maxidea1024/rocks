#include "GraphArrangeInternal.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <NodeGraphTools/GraphAutoLayout.h>
#include <Platform/PlatformMath.h>

// 노드 자동 배치 계산이다(Docs/Design/NodeGraph 11.4.9절 GD-V85).
namespace rocks::nodegraph {

namespace {

// 깊이 우선 방문 상태다.
constexpr uint8 AutoLayoutUnvisited = 0;
constexpr uint8 AutoLayoutOnPath = 1;
constexpr uint8 AutoLayoutFinished = 2;
// 당긴 끝 노드 상태다(GD-V85 곁가지 끝 — 아님·놓기 전·놓음).
constexpr uint8 AutoLayoutNotPulled = 0;
constexpr uint8 AutoLayoutPulledWaiting = 1;
constexpr uint8 AutoLayoutPulledPlaced = 2;
// 끝 노드를 당기는 가장 가까운 입력 상대 층의 하한이다(층 1 상대면 이미 바로 오른쪽이다).
constexpr uint32 AutoLayoutPullMinimumLayer = 2;
// 반올림 기준(가까운 격자, 반은 위로)이다.
constexpr float AutoLayoutRoundHalf = 0.5f;

bool AutoLayoutOptionValid(float value) noexcept {
    return math::IsFinite(value) && value > 0.0f;
}

float AutoLayoutSnapValue(float value, float snap) noexcept {
    return snap * platform::PlatformMath::Floor(value / snap + AutoLayoutRoundHalf);
}

double AutoLayoutSnapDouble(double value, double snap) noexcept {
    return snap * static_cast<double>(platform::PlatformMath::Floor(
                      static_cast<float>(value / snap) + AutoLayoutRoundHalf));
}

// snap 배수로 올린다(유효 크기·간격 — 상대 위치가 모두 snap 배수가 되게).
float AutoLayoutGridUp(float value, float snap) noexcept {
    return snap * platform::PlatformMath::Ceil(value / snap);
}

// 겹침 풀기 묶음이다(바라는 자리에서 벗어난 거리 제곱합이 가장 작은 겹침 없는 배치 — pool
// adjacent violators).
struct AutoLayoutCluster {
    usize first = 0;
    usize count = 0;
    // (바라는 위쪽 − 묶음 안 offset)의 합이다.
    double sum = 0.0;
    double top = 0.0;
    double height = 0.0;
};

class AutoLayoutSolver {
public:
    AutoLayoutSolver(Span<const ArrangeNode> nodes, const arrange_detail::ArrangeIndex& index,
                     const AutoLayoutOptions& options, Allocator& allocator) noexcept
        : nodes_(nodes), index_(index), options_(options), allocator_(allocator), links_(allocator),
          outBegin_(allocator), outEnd_(allocator), outLinks_(allocator), inBegin_(allocator),
          inEnd_(allocator), inLinks_(allocator), back_(allocator), layer_(allocator),
          pulled_(allocator), component_(allocator), position_(allocator), width_(allocator),
          height_(allocator) {
        layerSpacing_ = AutoLayoutGridUp(options.layerSpacing, options.snap);
        nodeSpacing_ = AutoLayoutGridUp(options.nodeSpacing, options.snap);
        componentSpacing_ = AutoLayoutGridUp(options.componentSpacing, options.snap);
    }

    Result<void> Solve(Span<const ArrangeLink> links, Array<ArrangedPosition>& out) noexcept {
        if (auto resolved = arrange_detail::ResolveArrangeLinks(links, index_, links_); !resolved) {
            return resolved;
        }

        const usize count = nodes_.Size();
        if (auto sized = position_.TryResize(count); !sized) {
            return sized;
        }

        if (auto sized = width_.TryResize(count); !sized) {
            return sized;
        }

        if (auto sized = height_.TryResize(count); !sized) {
            return sized;
        }

        for (usize i = 0; i < count; ++i) {
            width_[i] = AutoLayoutGridUp(nodes_[i].size.x, options_.snap);
            height_[i] = AutoLayoutGridUp(nodes_[i].size.y, options_.snap);
        }

        if (auto built = BuildOutLinks(); !built) {
            return built;
        }

        if (auto layered = BreakCyclesAndLayer(); !layered) {
            return layered;
        }

        if (auto pulled = PullSinks(); !pulled) {
            return pulled;
        }

        if (auto grouped = BuildComponents(); !grouped) {
            return grouped;
        }

        if (auto placed = PlaceComponents(); !placed) {
            return placed;
        }

        if (auto reserved = out.TryReserve(count); !reserved) {
            return reserved;
        }

        for (usize i = 0; i < count; ++i) {
            if (auto pushed = out.TryPushBack(ArrangedPosition{nodes_[i].node, position_[i]});
                !pushed) {
                out.Clear();
                return pushed;
            }
        }

        return Result<void>::Success();
    }

private:
    // 노드마다 출력 연결 목록과 입력 연결 목록을 만든다.
    Result<void> BuildOutLinks() noexcept {
        if (auto sized = back_.TryResize(links_.Size()); !sized) {
            return sized;
        }

        if (auto built = BuildLinkRanges(false, outLinks_, outBegin_, outEnd_); !built) {
            return built;
        }

        return BuildLinkRanges(true, inLinks_, inBegin_, inEnd_);
    }

    // 연결을 주인 노드(incoming이면 입력 노드, 아니면 출력 노드)별 구간으로 모은다. 구간 안은
    // (상대 id, 출력 핀 높이, 입력 핀 높이) 순이다.
    Result<void> BuildLinkRanges(bool incoming, Array<usize>& order, Array<usize>& begin,
                                 Array<usize>& end) noexcept {
        const usize count = nodes_.Size();
        if (auto sized = begin.TryResize(count); !sized) {
            return sized;
        }

        if (auto sized = end.TryResize(count); !sized) {
            return sized;
        }

        if (auto sized = order.TryResize(links_.Size()); !sized) {
            return sized;
        }

        for (usize i = 0; i < links_.Size(); ++i) {
            order[i] = i;
        }

        const Array<arrange_detail::ArrangeLinkSlots>& links = links_;
        const arrange_detail::ArrangeIndex& index = index_;
        algo::Sort(order.View(), [&links, &index, incoming](usize left, usize right) noexcept {
            const arrange_detail::ArrangeLinkSlots& a = links[left];
            const arrange_detail::ArrangeLinkSlots& b = links[right];
            const usize ownerA = incoming ? a.to : a.from;
            const usize ownerB = incoming ? b.to : b.from;
            if (ownerA != ownerB) {
                return index.idRank[ownerA] < index.idRank[ownerB];
            }

            const usize otherA = incoming ? a.from : a.to;
            const usize otherB = incoming ? b.from : b.to;
            if (otherA != otherB) {
                return index.idRank[otherA] < index.idRank[otherB];
            }

            if (a.fromPinY != b.fromPinY) {
                return a.fromPinY < b.fromPinY;
            }

            return a.toPinY < b.toPinY;
        });

        // 노드별 연결 수다.
        Array<usize> perNode(allocator_);
        if (auto sized = perNode.TryResize(count); !sized) {
            return sized;
        }

        for (const arrange_detail::ArrangeLinkSlots& link : links_) {
            ++perNode[incoming ? link.to : link.from];
        }

        // order는 주인 노드 id 순번 순으로 모여 있다 — 그 순서로 구간을 매긴다.
        Array<usize> byRank(allocator_);
        if (auto sized = byRank.TryResize(count); !sized) {
            return sized;
        }

        for (usize slot = 0; slot < count; ++slot) {
            byRank[index_.idRank[slot]] = slot;
        }

        usize cursor = 0;
        for (usize rank = 0; rank < count; ++rank) {
            const usize slot = byRank[rank];
            begin[slot] = cursor;
            cursor += perNode[slot];
            end[slot] = cursor;
        }

        return Result<void>::Success();
    }

    usize OutBegin(usize slot) const noexcept {
        return outBegin_[slot];
    }

    usize OutEnd(usize slot) const noexcept {
        return outEnd_[slot];
    }

    // 깊이 우선으로 back edge를 표시하고, 끝낸 순서(후위)로 층을 매긴다. 시작점은 (x, y, id)
    // 순이다.
    Result<void> BreakCyclesAndLayer() noexcept {
        const usize count = nodes_.Size();
        if (auto sized = layer_.TryResize(count); !sized) {
            return sized;
        }

        Array<usize> starts(allocator_);
        if (auto sized = starts.TryResize(count); !sized) {
            return sized;
        }

        for (usize i = 0; i < count; ++i) {
            starts[i] = i;
        }

        const Span<const ArrangeNode> nodes = nodes_;
        const arrange_detail::ArrangeIndex& index = index_;
        algo::Sort(starts.View(), [nodes, &index](usize left, usize right) noexcept {
            const Vec2 a = nodes[left].position;
            const Vec2 b = nodes[right].position;
            if (a.x != b.x) {
                return a.x < b.x;
            }

            if (a.y != b.y) {
                return a.y < b.y;
            }

            return index.idRank[left] < index.idRank[right];
        });

        Array<uint8> state(allocator_);
        if (auto sized = state.TryResize(count); !sized) {
            return sized;
        }

        struct Frame {
            usize node = 0;
            usize cursor = 0;
        };

        Array<Frame> stack(allocator_);
        for (usize start : starts) {
            if (state[start] != AutoLayoutUnvisited) {
                continue;
            }

            state[start] = AutoLayoutOnPath;
            if (auto pushed = stack.TryPushBack(Frame{start, OutBegin(start)}); !pushed) {
                return pushed;
            }

            while (!stack.IsEmpty()) {
                Frame& frame = stack[stack.Size() - 1];
                if (frame.cursor >= OutEnd(frame.node)) {
                    // 끝낸 노드 — back edge가 아닌 출력 상대는 모두 끝났다.
                    uint32 layer = 0;
                    bool hasOut = false;
                    for (usize k = OutBegin(frame.node); k < OutEnd(frame.node); ++k) {
                        const usize link = outLinks_[k];
                        if (back_[link] != 0) {
                            continue;
                        }

                        const uint32 above = layer_[links_[link].to] + 1;
                        layer = hasOut ? math::Max(layer, above) : above;
                        hasOut = true;
                    }

                    layer_[frame.node] = layer;
                    state[frame.node] = AutoLayoutFinished;
                    // 줄이기는 실패하지 않는다.
                    (void)stack.TryResize(stack.Size() - 1);
                    continue;
                }

                const usize link = outLinks_[frame.cursor];
                ++frame.cursor;
                const usize target = links_[link].to;
                if (state[target] == AutoLayoutOnPath) {
                    back_[link] = 1;
                    continue;
                }

                if (state[target] == AutoLayoutFinished) {
                    continue;
                }

                state[target] = AutoLayoutOnPath;
                if (auto pushed = stack.TryPushBack(Frame{target, OutBegin(target)}); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    // 곁가지 끝을 당긴다: 쓰는 쪽이 없는 노드(층 0)의 가장 가까운(층이 가장 낮은) 입력 상대가
    // 층 2 이상이면 그 상대 바로 오른쪽 층으로 옮긴다. 주 결과 노드는 층 1 상대가 있어 그대로이고,
    // 쓰이지 않는 곁가지 끝이 결과 열까지 밀려나 긴 연결을 만들지 않는다. 입력 상대는 출력 연결이
    // 있어 층 1 이상이고 끝 노드가 아니다 — 당기는 순서와 무관하다.
    Result<void> PullSinks() noexcept {
        const usize count = nodes_.Size();
        if (auto sized = pulled_.TryResize(count); !sized) {
            return sized;
        }

        for (usize slot = 0; slot < count; ++slot) {
            if (layer_[slot] != 0) {
                continue;
            }

            uint32 nearest = 0;
            bool hasIn = false;
            for (usize k = inBegin_[slot]; k < inEnd_[slot]; ++k) {
                const usize link = inLinks_[k];
                if (back_[link] != 0) {
                    continue;
                }

                const uint32 source = layer_[links_[link].from];
                nearest = hasIn ? math::Min(nearest, source) : source;
                hasIn = true;
            }

            if (hasIn && nearest >= AutoLayoutPullMinimumLayer) {
                layer_[slot] = nearest - 1;
                pulled_[slot] = AutoLayoutPulledWaiting;
            }
        }

        return Result<void>::Success();
    }

    usize FindRoot(Array<usize>& parent, usize slot) noexcept {
        usize root = slot;
        while (parent[root] != root) {
            root = parent[root];
        }

        while (parent[slot] != root) {
            const usize next = parent[slot];
            parent[slot] = root;
            slot = next;
        }

        return root;
    }

    // 연결 요소를 나누고 요소 번호를 (최소 y, 최소 x, 최소 id) 순으로 매긴다.
    Result<void> BuildComponents() noexcept {
        const usize count = nodes_.Size();
        Array<usize> parent(allocator_);
        if (auto sized = parent.TryResize(count); !sized) {
            return sized;
        }

        for (usize i = 0; i < count; ++i) {
            parent[i] = i;
        }

        for (const arrange_detail::ArrangeLinkSlots& link : links_) {
            const usize a = FindRoot(parent, link.from);
            const usize b = FindRoot(parent, link.to);
            if (a != b) {
                // 작은 id 순번 쪽을 뿌리로 둔다(입력 순서와 무관).
                if (index_.idRank[a] < index_.idRank[b]) {
                    parent[b] = a;
                } else {
                    parent[a] = b;
                }
            }
        }

        struct Key {
            usize root = 0;
            float minY = 0.0f;
            float minX = 0.0f;
            usize minRank = 0;
        };

        Array<Key> keys(allocator_);
        Array<usize> rootKey(allocator_);
        if (auto sized = rootKey.TryResize(count); !sized) {
            return sized;
        }

        constexpr usize NoKey = NumericLimits<usize>::Max();
        for (usize& value : rootKey) {
            value = NoKey;
        }

        for (usize slot = 0; slot < count; ++slot) {
            const usize root = FindRoot(parent, slot);
            const Vec2 p = nodes_[slot].position;
            if (rootKey[root] == NoKey) {
                rootKey[root] = keys.Size();
                if (auto pushed = keys.TryPushBack(Key{root, p.y, p.x, index_.idRank[slot]});
                    !pushed) {
                    return pushed;
                }

                continue;
            }

            Key& key = keys[rootKey[root]];
            key.minY = math::Min(key.minY, p.y);
            key.minX = math::Min(key.minX, p.x);
            key.minRank = math::Min(key.minRank, index_.idRank[slot]);
        }

        algo::Sort(keys.View(), [](const Key& left, const Key& right) noexcept {
            if (left.minY != right.minY) {
                return left.minY < right.minY;
            }

            if (left.minX != right.minX) {
                return left.minX < right.minX;
            }

            return left.minRank < right.minRank;
        });
        componentCount_ = keys.Size();
        for (usize order = 0; order < keys.Size(); ++order) {
            rootKey[keys[order].root] = order;
        }

        if (auto sized = component_.TryResize(count); !sized) {
            return sized;
        }

        for (usize slot = 0; slot < count; ++slot) {
            component_[slot] = rootKey[FindRoot(parent, slot)];
        }

        return Result<void>::Success();
    }

    // 정렬한 순서의 노드를 겹침 없이 바라는 자리에 가장 가깝게 놓는다.
    Result<void> PackColumn(Span<const usize> order, Span<const double> desired) noexcept {
        const double spacing = static_cast<double>(nodeSpacing_);
        const double snap = static_cast<double>(options_.snap);
        Array<AutoLayoutCluster> clusters(allocator_);
        for (usize i = 0; i < order.Size(); ++i) {
            AutoLayoutCluster current;
            current.first = i;
            current.count = 1;
            current.sum = desired[i];
            current.top = desired[i];
            current.height = static_cast<double>(height_[order[i]]);
            while (!clusters.IsEmpty()) {
                const AutoLayoutCluster& previous = clusters[clusters.Size() - 1];
                const double previousBottom = previous.top + previous.height + spacing;
                if (previousBottom <= current.top) {
                    break;
                }

                // 앞 묶음과 합친다 — 지금 묶음 원소의 offset이 앞 높이 + 간격만큼 는다.
                const double shift = previous.height + spacing;
                AutoLayoutCluster merged;
                merged.first = previous.first;
                merged.count = previous.count + current.count;
                merged.sum =
                    previous.sum + current.sum - shift * static_cast<double>(current.count);
                merged.height = previous.height + spacing + current.height;
                merged.top = merged.sum / static_cast<double>(merged.count);
                (void)clusters.TryResize(clusters.Size() - 1);
                current = merged;
            }

            if (auto pushed = clusters.TryPushBack(current); !pushed) {
                return pushed;
            }
        }

        // 묶음 위쪽을 snap에 반올림한다(단조라 묶음끼리 겹치지 않는다 — 묶음 높이는 snap 배수).
        for (const AutoLayoutCluster& cluster : clusters) {
            double top = AutoLayoutSnapDouble(cluster.top, snap);
            for (usize i = cluster.first; i < cluster.first + cluster.count; ++i) {
                const usize slot = order[i];
                position_[slot].y = static_cast<float>(top);
                top += static_cast<double>(height_[slot]) + spacing;
            }
        }

        return Result<void>::Success();
    }

    // 요소 하나를 층별로 놓는다(요소 좌표 — 왼쪽 위 정리는 PlaceComponents가 한다).
    Result<void> PlaceComponent(Span<const usize> members) noexcept {
        uint32 maxLayer = 0;
        for (usize slot : members) {
            maxLayer = math::Max(maxLayer, layer_[slot]);
        }

        // 층별 열 폭과 왼쪽이다.
        Array<float> width(allocator_);
        if (auto sized = width.TryResize(usize(maxLayer) + 1); !sized) {
            return sized;
        }

        for (usize slot : members) {
            width[layer_[slot]] = math::Max(width[layer_[slot]], width_[slot]);
        }

        Array<float> left(allocator_);
        if (auto sized = left.TryResize(usize(maxLayer) + 1); !sized) {
            return sized;
        }

        for (uint32 layer = 1; layer <= maxLayer; ++layer) {
            left[layer] = left[layer - 1] - layerSpacing_ - width[layer];
        }

        struct Ordered {
            usize slot = 0;
            // 바라는 위쪽이다.
            double desired = 0.0;
            // 층 안 순서 키다(층 0은 원래 y, 나머지는 상대 입력 핀 절대 y의 평균).
            double key = 0.0;
        };

        Array<Ordered> column(allocator_);
        Array<usize> order(allocator_);
        Array<double> desired(allocator_);
        const Span<const ArrangeNode> nodes = nodes_;
        const arrange_detail::ArrangeIndex& index = index_;
        for (uint32 layer = 0; layer <= maxLayer; ++layer) {
            column.Clear();
            for (usize slot : members) {
                if (layer_[slot] != layer || pulled_[slot] != AutoLayoutNotPulled) {
                    continue;
                }

                position_[slot].x = left[layer];
                double want = static_cast<double>(nodes_[slot].position.y);
                double key = want;
                if (layer > 0) {
                    // 출력 연결이 곧게 펴지는 위쪽의 평균이다(상대는 앞 층에서 이미 놓였다).
                    // 당긴 끝으로 가는 연결은 빼고(끝이 나중에 이쪽을 따른다), 층 1 이상 노드에는
                    // 당기지 않은 출력 상대가 늘 있다(PullSinks).
                    double sum = 0.0;
                    double pinSum = 0.0;
                    usize count = 0;
                    for (usize k = OutBegin(slot); k < OutEnd(slot); ++k) {
                        const usize link = outLinks_[k];
                        if (back_[link] != 0 || pulled_[links_[link].to] != AutoLayoutNotPulled) {
                            continue;
                        }

                        const arrange_detail::ArrangeLinkSlots& edge = links_[link];
                        const double targetPin = static_cast<double>(position_[edge.to].y) +
                                                 static_cast<double>(edge.toPinY);
                        sum += targetPin - static_cast<double>(edge.fromPinY);
                        pinSum += targetPin;
                        ++count;
                    }

                    want = sum / static_cast<double>(count);
                    key = pinSum / static_cast<double>(count);
                }

                if (auto pushed = column.TryPushBack(Ordered{slot, want, key}); !pushed) {
                    return pushed;
                }
            }

            algo::Sort(column.View(), [nodes, &index](const Ordered& a, const Ordered& b) noexcept {
                if (a.key != b.key) {
                    return a.key < b.key;
                }

                const float ay = nodes[a.slot].position.y;
                const float by = nodes[b.slot].position.y;
                if (ay != by) {
                    return ay < by;
                }

                return index.idRank[a.slot] < index.idRank[b.slot];
            });
            order.Clear();
            desired.Clear();
            for (const Ordered& entry : column) {
                if (auto pushed = order.TryPushBack(usize(entry.slot)); !pushed) {
                    return pushed;
                }

                if (auto pushed = desired.TryPushBack(double(entry.desired)); !pushed) {
                    return pushed;
                }
            }

            if (auto packed = PackColumn(order.View(), desired.View()); !packed) {
                return packed;
            }
        }

        return PlacePulled(members, left.View(), maxLayer);
    }

    // 당긴 끝을 놓는다(다른 노드를 모두 놓은 뒤): 바라는 위쪽은 입력 연결이 곧게 펴지는 자리의
    // 평균이다. snap한 뒤 그 열의 놓인 노드와 겹치면(간격 포함) 그 노드 아래로 내린다. 순서는 (입력
    // 상대 핀 절대 y 평균, 원래 y, id)다. 열의 다른 노드는 움직이지 않는다.
    Result<void> PlacePulled(Span<const usize> members, Span<const float> left,
                             uint32 maxLayer) noexcept {
        struct Pulled {
            usize slot = 0;
            double desired = 0.0;
            double key = 0.0;
        };

        const double spacing = static_cast<double>(nodeSpacing_);
        const double snap = static_cast<double>(options_.snap);
        const Span<const ArrangeNode> nodes = nodes_;
        const arrange_detail::ArrangeIndex& index = index_;
        Array<Pulled> column(allocator_);
        for (uint32 layer = 1; layer <= maxLayer; ++layer) {
            column.Clear();
            for (usize slot : members) {
                if (layer_[slot] != layer || pulled_[slot] != AutoLayoutPulledWaiting) {
                    continue;
                }

                position_[slot].x = left[layer];
                double sum = 0.0;
                double pinSum = 0.0;
                usize count = 0;
                for (usize k = inBegin_[slot]; k < inEnd_[slot]; ++k) {
                    const usize link = inLinks_[k];
                    if (back_[link] != 0) {
                        continue;
                    }

                    const arrange_detail::ArrangeLinkSlots& edge = links_[link];
                    const double sourcePin = static_cast<double>(position_[edge.from].y) +
                                             static_cast<double>(edge.fromPinY);
                    sum += sourcePin - static_cast<double>(edge.toPinY);
                    pinSum += sourcePin;
                    ++count;
                }

                // 당긴 끝은 back edge가 아닌 입력 연결이 있다(PullSinks).
                const double want = sum / static_cast<double>(count);
                if (auto pushed = column.TryPushBack(Pulled{slot, want, pinSum / double(count)});
                    !pushed) {
                    return pushed;
                }
            }

            algo::Sort(column.View(), [nodes, &index](const Pulled& a, const Pulled& b) noexcept {
                if (a.key != b.key) {
                    return a.key < b.key;
                }

                const float ay = nodes[a.slot].position.y;
                const float by = nodes[b.slot].position.y;
                if (ay != by) {
                    return ay < by;
                }

                return index.idRank[a.slot] < index.idRank[b.slot];
            });
            for (const Pulled& entry : column) {
                // 놓인 노드 위쪽·높이·간격이 모두 snap 배수라 내린 자리도 격자 위다. y는 늘기만 해
                // 열의 노드 수만큼 안에 끝난다.
                double top = AutoLayoutSnapDouble(entry.desired, snap);
                const double height = static_cast<double>(height_[entry.slot]);
                bool moved = true;
                while (moved) {
                    moved = false;
                    for (usize other : members) {
                        if (other == entry.slot || layer_[other] != layer ||
                            pulled_[other] == AutoLayoutPulledWaiting) {
                            continue;
                        }

                        const double otherTop = static_cast<double>(position_[other].y);
                        const double otherBottom =
                            otherTop + static_cast<double>(height_[other]) + spacing;
                        if (top < otherBottom && otherTop < top + height + spacing) {
                            top = otherBottom;
                            moved = true;
                        }
                    }
                }

                position_[entry.slot].y = static_cast<float>(top);
                pulled_[entry.slot] = AutoLayoutPulledPlaced;
            }
        }

        return Result<void>::Success();
    }

    // 요소마다 놓고 세로로 쌓은 뒤, 전체 왼쪽 위를 입력 경계 상자 왼쪽 위로 옮겨 snap한다.
    Result<void> PlaceComponents() noexcept {
        const usize count = nodes_.Size();
        if (count == 0) {
            return Result<void>::Success();
        }

        // 요소별 원소 목록(요소 번호 순, 안은 입력 위치 순)이다.
        Array<usize> members(allocator_);
        Array<usize> begin(allocator_);
        if (auto sized = begin.TryResize(componentCount_ + 1); !sized) {
            return sized;
        }

        for (usize slot = 0; slot < count; ++slot) {
            ++begin[component_[slot] + 1];
        }

        for (usize c = 0; c < componentCount_; ++c) {
            begin[c + 1] += begin[c];
        }

        if (auto sized = members.TryResize(count); !sized) {
            return sized;
        }

        Array<usize> fill(allocator_);
        if (auto sized = fill.TryResize(componentCount_); !sized) {
            return sized;
        }

        for (usize slot = 0; slot < count; ++slot) {
            const usize c = component_[slot];
            members[begin[c] + fill[c]] = slot;
            ++fill[c];
        }

        float originX = nodes_[0].position.x;
        float originY = nodes_[0].position.y;
        for (const ArrangeNode& node : nodes_) {
            originX = math::Min(originX, node.position.x);
            originY = math::Min(originY, node.position.y);
        }

        float cursor = 0.0f;
        for (usize c = 0; c < componentCount_; ++c) {
            const Span<const usize> group = members.View().Slice(begin[c], begin[c + 1] - begin[c]);
            if (auto placed = PlaceComponent(group); !placed) {
                return placed;
            }

            float minX = position_[group[0]].x;
            float minY = position_[group[0]].y;
            float maxY = minY + height_[group[0]];
            for (usize slot : group) {
                minX = math::Min(minX, position_[slot].x);
                minY = math::Min(minY, position_[slot].y);
                maxY = math::Max(maxY, position_[slot].y + height_[slot]);
            }

            for (usize slot : group) {
                position_[slot].x = position_[slot].x - minX + originX;
                position_[slot].y = position_[slot].y - minY + originY + cursor;
            }

            cursor += (maxY - minY) + componentSpacing_;
        }

        for (Vec2& position : position_) {
            position = {AutoLayoutSnapValue(position.x, options_.snap),
                        AutoLayoutSnapValue(position.y, options_.snap)};
        }

        return Result<void>::Success();
    }

    Span<const ArrangeNode> nodes_;
    const arrange_detail::ArrangeIndex& index_;
    const AutoLayoutOptions& options_;
    Allocator& allocator_;
    Array<arrange_detail::ArrangeLinkSlots> links_;
    Array<usize> outBegin_;
    Array<usize> outEnd_;
    Array<usize> outLinks_;
    Array<usize> inBegin_;
    Array<usize> inEnd_;
    Array<usize> inLinks_;
    Array<uint8> back_;
    Array<uint32> layer_;
    // 당긴 곁가지 끝 상태다(AutoLayoutNotPulled·PulledWaiting·PulledPlaced).
    Array<uint8> pulled_;
    Array<usize> component_;
    Array<Vec2> position_;
    // snap 배수로 올린 유효 폭·높이다.
    Array<float> width_;
    Array<float> height_;
    float layerSpacing_ = 0.0f;
    float nodeSpacing_ = 0.0f;
    float componentSpacing_ = 0.0f;
    usize componentCount_ = 0;
};

} // namespace

Result<void> ComputeAutoLayout(Span<const ArrangeNode> nodes, Span<const ArrangeLink> links,
                               const AutoLayoutOptions& options, Allocator& allocator,
                               Array<ArrangedPosition>& out) noexcept {
    out.Clear();
    if (!AutoLayoutOptionValid(options.layerSpacing) ||
        !AutoLayoutOptionValid(options.nodeSpacing) ||
        !AutoLayoutOptionValid(options.componentSpacing) || !AutoLayoutOptionValid(options.snap)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    arrange_detail::ArrangeIndex index(allocator);
    if (auto built = arrange_detail::BuildArrangeIndex(nodes, allocator, index); !built) {
        return built;
    }

    AutoLayoutSolver solver(nodes, index, options, allocator);
    return solver.Solve(links, out);
}

} // namespace rocks::nodegraph
