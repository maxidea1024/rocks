#include "ReferenceViewerModel.h"

// Reference Viewer 모델이다(Docs/Design/RocksStrata 33.14절 3).
namespace rocks::editor {

ReferenceViewerModel::ReferenceViewerModel(Allocator& allocator, const AssetIndex& index) noexcept
    : allocator_(allocator), index_(index), roots_(allocator), nodes_(allocator),
      rootNodes_{Array<uint32>(allocator), Array<uint32>(allocator)} {
}

Result<void> ReferenceViewerModel::SetRoots(Span<const AssetId> roots) noexcept {
    Clear();
    roots_.Clear();
    for (const AssetId& root : roots) {
        if (root.IsNull() || roots_.Contains(root)) {
            continue;
        }

        if (auto added = roots_.TryPushBack(root); !added) {
            roots_.Clear();
            return added;
        }
    }

    return Build({});
}

Result<void> ReferenceViewerModel::SetKinds(uint32 kinds) noexcept {
    if (kinds == kinds_) {
        return Result<void>::Success();
    }

    kinds_ = kinds;
    return Rebuild();
}

Result<void> ReferenceViewerModel::Rebuild() noexcept {
    Array<Memory> memories(allocator_);
    if (auto remembered = Remember(memories); !remembered) {
        Clear();
        return remembered;
    }

    return Build(memories.View());
}

uint32 ReferenceViewerModel::RootCount(ReferenceViewerSide side) const noexcept {
    return static_cast<uint32>(rootNodes_[static_cast<usize>(side)].Size());
}

uint64 ReferenceViewerModel::RootKey(ReferenceViewerSide side, uint32 index) const noexcept {
    const Array<uint32>& roots = rootNodes_[static_cast<usize>(side)];
    return index < roots.Size() ? KeyOf(roots[index]) : ReferenceViewerNoKey;
}

uint32 ReferenceViewerModel::ChildCount(uint64 key) const noexcept {
    const uint32 index = IndexOf(key);
    if (index == NoNode) {
        return 0;
    }

    const Node& node = nodes_[index];
    if (node.loaded) {
        return static_cast<uint32>(node.children.Size());
    }

    // 펼치기 전에도 화살표를 위해 보일 수를 센다(폭까지와 남으면 More 한 줄).
    const usize shown = ShownOf(node);
    return static_cast<uint32>(shown + (node.edges.Size() > shown ? 1 : 0));
}

uint64 ReferenceViewerModel::ChildKey(uint64 key, uint32 index) const noexcept {
    const uint32 node = IndexOf(key);
    if (node == NoNode || !nodes_[node].loaded || index >= nodes_[node].children.Size()) {
        return ReferenceViewerNoKey;
    }

    return KeyOf(nodes_[node].children[index]);
}

uint64 ReferenceViewerModel::ParentKey(uint64 key) const noexcept {
    const uint32 node = IndexOf(key);
    return node == NoNode || nodes_[node].parent == NoNode ? ReferenceViewerNoKey
                                                           : KeyOf(nodes_[node].parent);
}

ReferenceViewerRow ReferenceViewerModel::Row(uint64 key) const noexcept {
    const uint32 index = IndexOf(key);
    if (index == NoNode) {
        return {};
    }

    const Node& node = nodes_[index];
    ReferenceViewerRow row{.side = node.side,
                           .kind = node.kind,
                           .asset = node.asset,
                           .entry = nullptr,
                           .edgeKinds = node.edgeKinds,
                           .moreCount = 0};
    if (node.kind == ReferenceViewerNodeKind::More) {
        const Node& parent = nodes_[node.parent];
        row.moreCount = parent.edges.Size() - parent.shown;
        return row;
    }

    // 항목은 지금 색인에서 찾는다(마디에 쥐면 색인이 바뀐 뒤 가리킴이 낡는다).
    if (auto found = index_.FindById(node.asset); found) {
        row.entry = found.Value();
    }

    return row;
}

Result<void> ReferenceViewerModel::Expand(uint64 key) noexcept {
    const uint32 index = IndexOf(key);
    if (index == NoNode) {
        return Result<void>::Success();
    }

    const ReferenceViewerNodeKind kind = nodes_[index].kind;
    if (kind == ReferenceViewerNodeKind::Missing || kind == ReferenceViewerNodeKind::More) {
        return Result<void>::Success();
    }

    if (auto loaded = Load(index); !loaded) {
        return loaded;
    }

    nodes_[index].expanded = true;
    return Result<void>::Success();
}

void ReferenceViewerModel::Collapse(uint64 key) noexcept {
    if (const uint32 index = IndexOf(key); index != NoNode) {
        nodes_[index].expanded = false;
    }
}

bool ReferenceViewerModel::IsExpanded(uint64 key) const noexcept {
    const uint32 index = IndexOf(key);
    return index != NoNode && nodes_[index].expanded;
}

Result<void> ReferenceViewerModel::ExpandedKeys(Array<uint64>& out) const noexcept {
    for (usize index = 0; index < nodes_.Size(); ++index) {
        if (!nodes_[index].expanded) {
            continue;
        }

        if (auto added = out.TryPushBack(KeyOf(static_cast<uint32>(index))); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ReferenceViewerModel::ShowMore(uint64 moreKey) noexcept {
    const uint32 more = IndexOf(moreKey);
    if (more == NoNode || nodes_[more].kind != ReferenceViewerNodeKind::More) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 parent = nodes_[more].parent;
    const usize total = nodes_[parent].edges.Size();
    const usize before = nodes_[parent].shown;
    nodes_[parent].shown = total - before < breadthStep_ ? total : before + breadthStep_;
    return FillChildren(parent);
}

usize ReferenceViewerModel::ShownOf(const Node& node) const noexcept {
    // 정해 둔 폭(늘린 폭을 되살린 것)이 있으면 그것, 아니면 첫 걸음이다.
    const usize shown = node.shown != 0 ? node.shown : breadthStep_;
    return node.edges.Size() < shown ? node.edges.Size() : shown;
}

Result<void> ReferenceViewerModel::Load(uint32 node) noexcept {
    if (nodes_[node].loaded) {
        return Result<void>::Success();
    }

    nodes_[node].shown = ShownOf(nodes_[node]);
    if (auto filled = FillChildren(node); !filled) {
        return filled;
    }

    nodes_[node].loaded = true;
    return Result<void>::Success();
}

uint32 ReferenceViewerModel::IndexOf(uint64 key) const noexcept {
    return key == ReferenceViewerNoKey || key > nodes_.Size() ? NoNode
                                                              : static_cast<uint32>(key - 1);
}

Result<void> ReferenceViewerModel::Build(Span<const Memory> memories) noexcept {
    Clear();
    revision_ = index_.Revision();
    constexpr ReferenceViewerSide sides[] = {ReferenceViewerSide::Referencers,
                                             ReferenceViewerSide::Dependencies};
    Result<void> built = Result<void>::Success();
    for (ReferenceViewerSide side : sides) {
        for (usize root = 0; built && root < roots_.Size(); ++root) {
            auto node = AddNode(side, ReferenceViewerNodeKind::Root, roots_[root], 0, NoNode);
            if (!node) {
                built = Result<void>::Failure(node.Error());
                break;
            }

            built = rootNodes_[static_cast<usize>(side)].TryPushBack(node.Value());
            // 깊이 1이다 — 뿌리는 펼친 채 시작한다(UE 기본 깊이 1).
            if (built) {
                built = Expand(KeyOf(node.Value()));
            }
        }
    }

    // 사슬이 짧은 것(부모)부터 되살린다 — Remember가 마디 번호 순(부모가 앞)으로 쌓았다.
    for (usize index = 0; built && index < memories.Size(); ++index) {
        built = Replay(memories[index]);
    }

    if (!built) {
        Clear();
    }

    return built;
}

Result<uint32> ReferenceViewerModel::AddNode(ReferenceViewerSide side, ReferenceViewerNodeKind kind,
                                             AssetId asset, uint32 edgeKinds,
                                             uint32 parent) noexcept {
    if (nodes_.Size() >= NoNode - 1) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    Node node(allocator_);
    node.side = side;
    node.kind = kind;
    node.asset = asset;
    node.edgeKinds = edgeKinds;
    node.parent = parent;
    if (kind == ReferenceViewerNodeKind::Root || kind == ReferenceViewerNodeKind::Asset) {
        if (auto read = ReadEdges(node); !read) {
            return Result<uint32>::Failure(read.Error());
        }
    }

    const auto index = static_cast<uint32>(nodes_.Size());
    if (auto added = nodes_.TryPushBack(Move(node)); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(index);
}

Result<void> ReferenceViewerModel::ReadEdges(Node& node) noexcept {
    if (node.side == ReferenceViewerSide::Dependencies) {
        Array<const PackageDependencyEntry*> dependencies(allocator_);
        auto listed = index_.Dependencies(node.asset, kinds_, dependencies);
        if (!listed) {
            // 색인에 없거나(지워진 에셋) id가 겹친(어느 쪽인지 모름) 뿌리는 의존 이음이 없다.
            const ErrorCode error = listed.Error();
            return error == ErrorCode::NotFound || error == ErrorCode::AlreadyExists
                       ? Result<void>::Success()
                       : Result<void>::Failure(error);
        }

        for (const PackageDependencyEntry* dependency : dependencies) {
            if (dependency->asset == node.asset || dependency->asset.IsNull()) {
                continue;
            }

            // 같은 대상은 한 이음으로 합치고 종류를 모은다(Hero의 hard·typed 둘이 한 줄).
            bool merged = false;
            for (Edge& edge : node.edges) {
                if (edge.asset == dependency->asset) {
                    edge.kinds |= DependencyKindBit(dependency->kind);
                    merged = true;
                    break;
                }
            }

            if (!merged) {
                if (auto added = node.edges.TryPushBack(
                        {.asset = dependency->asset, .kinds = DependencyKindBit(dependency->kind)});
                    !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Array<const AssetIndexEntry*> referencers(allocator_);
    if (auto listed = index_.Referencers(node.asset, kinds_, referencers); !listed) {
        return listed;
    }

    for (const AssetIndexEntry* referencer : referencers) {
        if (referencer->id == node.asset) {
            continue;
        }

        // 이음 종류는 참조자 의존 목록에서 이 에셋을 가리키는 것들이다(거르기 안).
        uint32 kinds = 0;
        for (const PackageDependencyEntry& dependency : referencer->dependencies) {
            if (dependency.asset == node.asset) {
                kinds |= DependencyKindBit(dependency.kind) & kinds_;
            }
        }

        bool merged = false;
        for (Edge& edge : node.edges) {
            if (edge.asset == referencer->id) {
                edge.kinds |= kinds;
                merged = true;
                break;
            }
        }

        if (!merged) {
            if (auto added = node.edges.TryPushBack({.asset = referencer->id, .kinds = kinds});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ReferenceViewerModel::FillChildren(uint32 node) noexcept {
    // 끝의 More는 떼었다가 남은 것이 있으면 같은 마디(같은 키)로 다시 붙인다.
    uint32 more = NoNode;
    if (!nodes_[node].children.IsEmpty()) {
        const uint32 last = nodes_[node].children[nodes_[node].children.Size() - 1];
        if (nodes_[last].kind == ReferenceViewerNodeKind::More) {
            more = last;
            (void)nodes_[node].children.TryRemoveAt(nodes_[node].children.Size() - 1);
        }
    }

    const ReferenceViewerSide side = nodes_[node].side;
    for (usize edge = nodes_[node].children.Size(); edge < nodes_[node].shown; ++edge) {
        const Edge target = nodes_[node].edges[edge];
        // 의존 대상이 색인에 없으면 Missing이다(참조자는 색인 항목이라 늘 있다).
        const bool missing =
            side == ReferenceViewerSide::Dependencies && !index_.FindById(target.asset);
        auto child = AddNode(
            side, missing ? ReferenceViewerNodeKind::Missing : ReferenceViewerNodeKind::Asset,
            target.asset, target.kinds, node);
        if (!child) {
            return Result<void>::Failure(child.Error());
        }

        if (auto added = nodes_[node].children.TryPushBack(child.Value()); !added) {
            return added;
        }
    }

    if (nodes_[node].shown < nodes_[node].edges.Size()) {
        if (more == NoNode) {
            auto made = AddNode(side, ReferenceViewerNodeKind::More, AssetId{}, 0, node);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            more = made.Value();
        }

        return nodes_[node].children.TryPushBack(more);
    }

    // 다 보이면 More는 버린다(마디 표에는 남지만 어디에도 걸리지 않는다).
    return Result<void>::Success();
}

Result<void> ReferenceViewerModel::Remember(Array<Memory>& out) const noexcept {
    for (usize index = 0; index < nodes_.Size(); ++index) {
        const Node& node = nodes_[index];
        const bool widened = node.loaded && node.shown > breadthStep_;
        // 뿌리는 늘 펼친 채 시작하므로 접힘만 기억할 것은 없다 — 펼침·늘린 폭만 기억한다.
        if (!(node.expanded || widened) || node.kind == ReferenceViewerNodeKind::More ||
            node.kind == ReferenceViewerNodeKind::Missing) {
            continue;
        }

        Memory memory(allocator_);
        memory.side = node.side;
        memory.shown = node.shown;
        memory.expanded = node.expanded;
        // 뿌리까지 올라가며 사슬을 모은 뒤 뒤집는다.
        for (uint32 walk = static_cast<uint32>(index); walk != NoNode; walk = nodes_[walk].parent) {
            if (auto added = memory.chain.TryPushBack(nodes_[walk].asset); !added) {
                return added;
            }
        }

        for (usize left = 0, right = memory.chain.Size() - 1; left < right; ++left, --right) {
            const AssetId swap = memory.chain[left];
            memory.chain[left] = memory.chain[right];
            memory.chain[right] = swap;
        }

        if (auto added = out.TryPushBack(Move(memory)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ReferenceViewerModel::Replay(const Memory& memory) noexcept {
    const Array<uint32>& roots = rootNodes_[static_cast<usize>(memory.side)];
    uint32 node = NoNode;
    for (uint32 root : roots) {
        if (nodes_[root].asset == memory.chain[0]) {
            node = root;
            break;
        }
    }

    // 사슬을 따라 내려간다(중간 마디는 앞 기억이 펼쳤다 — 아니면 자식을 만들기만 한다).
    for (usize step = 1; node != NoNode && step < memory.chain.Size(); ++step) {
        if (auto loaded = Load(node); !loaded) {
            return loaded;
        }

        uint32 next = NoNode;
        for (uint32 child : nodes_[node].children) {
            if (nodes_[child].kind == ReferenceViewerNodeKind::Asset &&
                nodes_[child].asset == memory.chain[step]) {
                next = child;
                break;
            }
        }

        node = next;
    }

    // 사라진 사슬은 버린다.
    if (node == NoNode) {
        return Result<void>::Success();
    }

    // 늘린 폭을 되살린다(아직 안 만든 마디는 Load가 이 폭으로 만든다).
    const usize total = nodes_[node].edges.Size();
    if (memory.shown > breadthStep_ && memory.shown > nodes_[node].shown) {
        nodes_[node].shown = memory.shown < total ? memory.shown : total;
        if (nodes_[node].loaded) {
            if (auto filled = FillChildren(node); !filled) {
                return filled;
            }
        }
    }

    if (memory.expanded) {
        return Expand(KeyOf(node));
    }

    return Result<void>::Success();
}

void ReferenceViewerModel::Clear() noexcept {
    nodes_.Clear();
    for (Array<uint32>& roots : rootNodes_) {
        roots.Clear();
    }
}

} // namespace rocks::editor
