#include <PolyteData/PolyteTables.h>
#include <Shared/PolyteLayout.h>

namespace rocks {

static_assert(PolyteHierarchyNodeWords == polyte_layout::PolyteNodeWords);
static_assert(polyte_layout::PolyteStreamingPageWords / polyte_layout::PolyteClusterWords <=
                  PolytePlaceClusterMask + 1u,
              "a cluster place must reach every cluster of a page");
static_assert(PolyteMaxPages - 1 <= polyte_layout::PolyteNodePageMask);
static_assert(PolyteMaxHierarchyDepth == polyte_layout::PolyteLayoutMaxHierarchyDepth);
static_assert(PolyteAttachmentRows == polyte_layout::PolyteAttachmentFloat4Count &&
              PolyteInfluencesPerRow == polyte_layout::PolyteAttachmentInfluencesPerFloat4);

PolyteTablesView::PolyteTablesView(Span<const uint32> words,
                                   const PolyteTableCounts& counts) noexcept
    : counts_(counts) {
    usize at = 0;
    const auto take = [&](uint32 count, uint32 stride) noexcept {
        const usize size = static_cast<usize>(count) * stride;
        const Span<const uint32> part = words.Slice(at, size);
        at += size;
        return part;
    };
    pages_ = take(counts.pages, PolytePageRecordWords);
    parts_ = take(counts.parts, PolytePartRecordWords);
    groups_ = take(counts.groups, PolyteGroupRecordWords);
    dependencies_ = take(counts.dependencies, 1);
    parents_ = take(counts.parents, 1);
    nodes_ = take(counts.nodes, PolyteHierarchyNodeWords);
    nodeBones_ = take(counts.nodeBoneWords, 1);
    subtrees_ = take(counts.subtrees, PolyteSubtreeRecordWords);
    attachments_ = words.Slice(at, words.Size() - at);
}

Result<PolyteTablesView> PolyteTablesView::Open(Span<const uint32> words,
                                                const PolyteTableCounts& counts) noexcept {
    const bool sized = counts.pages != 0 && counts.pages <= PolyteMaxPages &&
                       counts.rootPages != 0 && counts.rootPages <= counts.pages &&
                       counts.nodes != 0 && counts.nodes <= PolyteMaxNodes &&
                       (counts.bones != 0 || counts.nodeBoneWords == 0) &&
                       (counts.subtrees != 0) == (counts.attachments != 0) &&
                       (counts.attachments != 0 || counts.influenceRows == 0) &&
                       counts.subtrees <= counts.attachments && words.Size() == counts.Words();
    if (!sized) {
        return Result<PolyteTablesView>::Failure(ErrorCode::CorruptData);
    }

    PolyteTablesView view(words, counts);
    if (!IsPolyteAttachmentTableValid(view.attachments_, counts.attachments, counts.subtrees,
                                      counts.bones) ||
        !view.CheckPages() || !view.CheckGroups() || !view.CheckNodes()) {
        return Result<PolyteTablesView>::Failure(ErrorCode::CorruptData);
    }

    return Result<PolyteTablesView>::Success(view);
}

PolytePageRecord PolyteTablesView::Page(uint32 page) const noexcept {
    const uint32* const words = &pages_[static_cast<usize>(page) * PolytePageRecordWords];
    return {words[0], words[1], words[2], words[3], words[4]};
}

PolytePartRecord PolyteTablesView::Part(uint32 part) const noexcept {
    const uint32* const words = &parts_[static_cast<usize>(part) * PolytePartRecordWords];
    return {words[0], words[1], words[2], words[3], words[4]};
}

PolyteGroupRecord PolyteTablesView::Group(uint32 group) const noexcept {
    const uint32* const words = &groups_[static_cast<usize>(group) * PolyteGroupRecordWords];
    return {words[0], words[1], words[2], words[3], words[4], words[5]};
}

PolyteSubtreeRecord PolyteTablesView::Subtree(uint32 part) const noexcept {
    const uint32* const words = &subtrees_[static_cast<usize>(part) * PolyteSubtreeRecordWords];
    return {words[0], words[1]};
}

// page와 조각이 빠짐없이 이어져 있는지 본다.
bool PolyteTablesView::CheckPages() const noexcept {
    uint32 nextPart = 0;
    uint32 nextDependency = 0;
    for (uint32 number = 0; number < counts_.pages; ++number) {
        const PolytePageRecord page = Page(number);
        if (page.clusterCount == 0 || page.clusterCount > PolytePlaceClusterMask + 1u ||
            page.firstPart != nextPart || page.partCount == 0 ||
            page.partCount > counts_.parts - nextPart || page.firstDependency != nextDependency ||
            page.dependencyCount > counts_.dependencies - nextDependency ||
            (number < counts_.rootPages && page.dependencyCount != 0)) {
            return false;
        }

        uint32 nextCluster = 0;
        for (uint32 index = 0; index < page.partCount; ++index) {
            const PolytePartRecord part = Part(page.firstPart + index);
            if (part.page != number || part.group >= counts_.groups ||
                part.firstCluster != nextCluster ||
                part.clusterCount > page.clusterCount - nextCluster) {
                return false;
            }

            nextCluster += part.clusterCount;
        }

        if (nextCluster != page.clusterCount) {
            return false;
        }

        for (const uint32 other : Dependencies(page)) {
            if (other < counts_.rootPages || other >= number) {
                return false;
            }
        }

        nextPart += page.partCount;
        nextDependency += page.dependencyCount;
    }

    return nextPart == counts_.parts && nextDependency == counts_.dependencies;
}

bool PolyteTablesView::CheckParentGroups(const PolyteGroupRecord& group) const noexcept {
    uint32 before = counts_.groups;
    for (const uint32 place : Parents(group)) {
        const PolytePageRecord page = Page(place >> PolytePlacePageShift);
        const uint32 cluster = place & PolytePlaceClusterMask;
        uint32 holder = page.firstPart;
        while (Part(holder).firstCluster + Part(holder).clusterCount <= cluster) {
            ++holder;
        }

        if (Part(holder).group == before) {
            continue;
        }

        before = Part(holder).group;
        const PolyteGroupRecord above = Group(before);
        if (above.partCount > counts_.parts || above.firstPart > counts_.parts - above.partCount) {
            return false;
        }

        for (uint32 index = 0; index < group.partCount; ++index) {
            const uint32 number = Part(group.firstPart + index).page;
            for (uint32 step = 0; step < above.partCount; ++step) {
                const uint32 needed = Part(above.firstPart + step).page;
                bool found = needed == number || needed < counts_.rootPages;
                for (const uint32 other : Dependencies(Page(number))) {
                    found = found || other == needed;
                }

                if (!found) {
                    return false;
                }
            }
        }
    }

    return true;
}

// 묶음의 조각이 이어진 page에 하나씩 있고, 부모가 있는 cluster이며 그 묶음이 늘 자식보다 먼저
// 올라오는지 본다.
bool PolyteTablesView::CheckGroups() const noexcept {
    uint32 nextParent = 0;
    uint32 partTotal = 0;
    for (uint32 number = 0; number < counts_.groups; ++number) {
        const PolyteGroupRecord group = Group(number);
        if (group.partCount == 0 || group.firstPart >= counts_.parts ||
            group.partCount > counts_.parts - group.firstPart || group.firstParent != nextParent ||
            group.parentCount > counts_.parents - nextParent) {
            return false;
        }

        if ((group.gateSlot == PolyteNoGate) != (group.gateChild == PolyteNoGate)) {
            return false;
        }

        const uint32 firstPage = Part(group.firstPart).page;
        for (uint32 index = 0; index < group.partCount; ++index) {
            const PolytePartRecord part = Part(group.firstPart + index);
            if (part.group != number || part.page != firstPage + index) {
                return false;
            }

            // cluster가 없는 조각은 붙임만 가진 묶음의 하나뿐인 조각이다.
            if (part.clusterCount == 0 &&
                (group.partCount != 1 || group.gateSlot == PolyteNoGate)) {
                return false;
            }
        }

        for (const uint32 place : Parents(group)) {
            const uint32 page = place >> PolytePlacePageShift;
            if (page > firstPage || (place & PolytePlaceClusterMask) >= Page(page).clusterCount) {
                return false;
            }
        }

        if (!CheckParentGroups(group)) {
            return false;
        }

        nextParent += group.parentCount;
        partTotal += group.partCount;
    }

    return nextParent == counts_.parents && partTotal == counts_.parts;
}

bool PolyteTablesView::CheckNodeBones(const uint32* info) const noexcept {
    using namespace polyte_layout;
    const uint32 place = info[2] & PolyteNodeBonePlaceMask;
    const uint32 count = info[2] >> PolyteNodeBoneCountShift;
    if (count == 0) {
        return place == 0;
    }

    const uint32 words = (count + PolyteBonesPerWord - 1) / PolyteBonesPerWord;
    if (count > PolyteLayoutMaxBones || uint64{place} + words > nodeBones_.Size()) {
        return false;
    }

    uint32 next = 0;
    for (uint32 index = 0; index < count; ++index) {
        const uint32 bone = (nodeBones_[place + index / PolyteBonesPerWord] >>
                             (index % PolyteBonesPerWord * PolyteBoneListShift)) &
                            PolyteBoneListMask;
        if (bone < next || bone >= counts_.bones) {
            return false;
        }

        next = bone + 1;
    }

    return true;
}

const uint32* PolyteTablesView::SlotInfo(uint32 slot) const noexcept {
    using namespace polyte_layout;
    return &nodes_[static_cast<usize>(slot / PolyteNodeChildren) * PolyteNodeWords +
                   PolyteNodeChildInfo + slot % PolyteNodeChildren * PolyteNodeChildInfoWords];
}

bool PolyteTablesView::CheckAttachmentSlot(const uint32* info, uint32 reference, uint32 depth,
                                           NodeTotals& totals) noexcept {
    // 만나는 차례가 번호의 차례이므로 모두 한 번씩 나온다.
    if (info[3] != totals.attachments + 1 || totals.attachments >= counts_.attachments) {
        return false;
    }

    const PolyteSubtreeRecord part = Subtree(Attachment(totals.attachments).part);
    if (reference != part.firstNode || part.depth > PolyteMaxHierarchyDepth - depth) {
        return false;
    }

    hierarchyDepth_ = hierarchyDepth_ < depth + part.depth ? depth + part.depth : hierarchyDepth_;
    ++totals.attachments;
    return true;
}

// 노드가 넓이 우선 번호의 트리인지 본다.
bool PolyteTablesView::CheckTree(uint32 first, TreeKind kind, uint32 above, NodeTotals& totals,
                                 Tree& tree) noexcept {
    using namespace polyte_layout;
    if (first >= counts_.nodes) {
        return false;
    }

    uint32 nextNode = first + 1;
    uint32 levelEnd = nextNode;
    tree.depth = 1;
    tree.levelEnds[0] = nextNode;
    for (uint32 number = first; number < nextNode; ++number) {
        // 넓이 우선 번호이므로 한 깊이가 끝날 때까지 나온 자식이 다음 깊이다.
        if (number == levelEnd) {
            levelEnd = nextNode;
            if (tree.depth == PolyteMaxHierarchyDepth) {
                return false;
            }

            tree.levelEnds[tree.depth++] = levelEnd;
        }

        if (above + tree.depth > PolyteMaxHierarchyDepth) {
            return false;
        }

        const uint32* const node = &nodes_[static_cast<usize>(number) * PolyteNodeWords];
        for (uint32 slot = 0; slot < PolyteNodeChildren; ++slot) {
            const uint32* const info = node + PolyteNodeChildInfo + slot * PolyteNodeChildInfoWords;
            const uint32 reference = node[PolyteNodeBoxExtent + slot * 4 + 3];
            if (!CheckNodeBones(info)) {
                return false;
            }

            if (info[3] != 0) {
                if (kind != TreeKind::Gate || info[0] != 0 || info[1] != PolyteNodeInterior ||
                    !CheckAttachmentSlot(info, reference, above + tree.depth, totals)) {
                    return false;
                }
            } else if (info[1] == PolyteNodeInterior) {
                if (info[0] != 0 || reference != nextNode || nextNode >= counts_.nodes) {
                    return false;
                }

                ++nextNode;
            } else if (info[1] == (PolyteNodeInterior | PolyteNodeGate)) {
                if (kind != TreeKind::Mesh || reference != PolyteNodeNotLoaded) {
                    return false;
                }

                ++totals.gates;
            } else if ((info[1] & PolyteNodeLeaf) != 0) {
                if (kind == TreeKind::Gate ||
                    (info[1] & ~(PolyteNodeLeaf | PolyteNodeClusterCountMask)) != 0 ||
                    reference != PolyteNodeNotLoaded) {
                    return false;
                }

                ++totals.leaves;
            } else if (info[0] != 0 || info[1] != 0 || info[2] != 0) {
                return false;
            }
        }
    }

    tree.nodeCount = nextNode - first;
    return true;
}

// 메시의 트리, 문마다의 트리(묶음 차례), 부품마다의 트리가 빈틈없이 이어져 있는지 본다.
bool PolyteTablesView::CheckNodes() noexcept {
    using namespace polyte_layout;
    NodeTotals totals;
    Tree mesh;
    hierarchyDepth_ = 0;
    if (!CheckTree(0, TreeKind::Mesh, 0, totals, mesh)) {
        return false;
    }

    hierarchyDepth_ = mesh.depth;
    uint32 next = mesh.nodeCount;
    for (uint32 number = 0; number < counts_.groups; ++number) {
        const PolyteGroupRecord group = Group(number);
        if (group.gateSlot == PolyteNoGate) {
            continue;
        }

        const uint32 holder = group.gateSlot / PolyteNodeChildren;
        if (holder >= mesh.nodeCount || group.gateChild != next) {
            return false;
        }

        uint32 above = 1;
        while (holder >= mesh.levelEnds[above - 1]) {
            ++above;
        }

        Tree tree;
        if (!CheckTree(next, TreeKind::Gate, above, totals, tree)) {
            return false;
        }

        next += tree.nodeCount;
    }

    for (uint32 part = 0; part < counts_.subtrees; ++part) {
        const PolyteSubtreeRecord record = Subtree(part);
        Tree tree;
        if (record.firstNode != next || !CheckTree(next, TreeKind::Part, 0, totals, tree) ||
            record.depth != tree.depth) {
            return false;
        }

        next += tree.nodeCount;
    }

    return next == counts_.nodes && totals.attachments == counts_.attachments && CheckSlots(totals);
}

// 값이 같은 두 조각이나 두 문이 한 칸을 가리키는 것은 가려내지 않는다. 읽기는 여전히 범위 안이다.
bool PolyteTablesView::CheckSlots(const NodeTotals& totals) const noexcept {
    using namespace polyte_layout;
    uint32 gates = 0;
    uint32 leaves = 0;
    for (uint32 number = 0; number < counts_.parts; ++number) {
        const PolytePartRecord part = Part(number);
        if (part.hierarchySlot >= counts_.nodes * PolyteNodeChildren) {
            return false;
        }

        const PolyteGroupRecord group = Group(part.group);
        const uint32 pages = Part(group.firstPart).page | group.partCount
                                                              << PolyteNodePageCountShift;
        const uint32* const info = SlotInfo(part.hierarchySlot);
        const uint32 kind = part.clusterCount != 0 ? PolyteNodeLeaf | part.clusterCount
                                                   : PolyteNodeInterior | PolyteNodeGate;
        if (info[0] != pages || info[1] != kind ||
            (part.clusterCount == 0 && part.hierarchySlot != group.gateSlot)) {
            return false;
        }

        leaves += part.clusterCount != 0 ? 1 : 0;
        if (group.gateSlot == PolyteNoGate || group.firstPart != number) {
            continue;
        }

        const uint32* const gate = SlotInfo(group.gateSlot);
        if (gate[0] != pages || gate[1] != (PolyteNodeInterior | PolyteNodeGate)) {
            return false;
        }

        ++gates;
    }

    return gates == totals.gates && leaves == totals.leaves;
}

} // namespace rocks
