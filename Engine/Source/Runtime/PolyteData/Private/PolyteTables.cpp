#include <PolyteData/PolyteTables.h>
#include <Shared/PolyteLayout.h>

namespace rocks {

static_assert(PolyteHierarchyNodeWords == polyte_layout::PolyteNodeWords);
static_assert(polyte_layout::PolyteStreamingPageWords / polyte_layout::PolyteClusterWords <=
                  PolytePlaceClusterMask + 1u,
              "a cluster place must reach every cluster of a page");
static_assert(PolyteMaxPages - 1 <= polyte_layout::PolyteNodePageMask);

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
}

Result<PolyteTablesView> PolyteTablesView::Open(Span<const uint32> words,
                                                const PolyteTableCounts& counts) noexcept {
    const bool sized =
        counts.pages != 0 && counts.pages <= PolyteMaxPages && counts.rootPages != 0 &&
        counts.rootPages <= counts.pages && counts.nodes != 0 && counts.nodes <= PolyteMaxNodes &&
        (counts.bones != 0 || counts.nodeBoneWords == 0) && words.Size() == counts.Words();
    if (!sized) {
        return Result<PolyteTablesView>::Failure(ErrorCode::CorruptData);
    }

    PolyteTablesView view(words, counts);
    if (!view.CheckPages() || !view.CheckGroups() || !view.CheckNodes()) {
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
    return {words[0], words[1], words[2], words[3]};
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
                part.firstCluster != nextCluster || part.clusterCount == 0 ||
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

        const uint32 firstPage = Part(group.firstPart).page;
        for (uint32 index = 0; index < group.partCount; ++index) {
            const PolytePartRecord part = Part(group.firstPart + index);
            if (part.group != number || part.page != firstPage + index) {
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

// 노드가 넓이 우선 번호의 트리이고 잎 칸이 조각과 하나씩 짝인지 본다.
bool PolyteTablesView::CheckNodes() noexcept {
    using namespace polyte_layout;
    uint32 nextNode = 1;
    uint32 leaves = 0;
    uint32 levelEnd = 1;
    hierarchyDepth_ = 1;
    for (uint32 number = 0; number < counts_.nodes; ++number) {
        if (number >= nextNode) {
            return false;
        }

        // 넓이 우선 번호이므로 한 깊이가 끝날 때까지 나온 자식이 다음 깊이다.
        if (number == levelEnd) {
            ++hierarchyDepth_;
            levelEnd = nextNode;
        }

        const uint32* const node = &nodes_[static_cast<usize>(number) * PolyteNodeWords];
        for (uint32 slot = 0; slot < PolyteNodeChildren; ++slot) {
            const uint32* const info = node + PolyteNodeChildInfo + slot * PolyteNodeChildInfoWords;
            const uint32 reference = node[PolyteNodeBoxExtent + slot * 4 + 3];
            if (info[3] != 0 || !CheckNodeBones(info)) {
                return false;
            }

            if (info[1] == PolyteNodeInterior) {
                if (info[0] != 0 || reference != nextNode || nextNode >= counts_.nodes) {
                    return false;
                }

                ++nextNode;
            } else if ((info[1] & PolyteNodeLeaf) != 0) {
                if ((info[1] & ~(PolyteNodeLeaf | PolyteNodeClusterCountMask)) != 0 ||
                    reference != PolyteNodeNotLoaded) {
                    return false;
                }

                ++leaves;
            } else if (info[0] != 0 || info[1] != 0 || info[2] != 0) {
                return false;
            }
        }
    }

    if (nextNode != counts_.nodes || leaves != counts_.parts) {
        return false;
    }

    // 조각마다 가리키는 칸이 제 묶음의 page 범위와 cluster 수를 적은 잎인지 본다. 값이 같은 두
    // 조각이 한 칸을 가리키는 것은 가려내지 않는다. 읽기는 여전히 범위 안이다.
    for (uint32 number = 0; number < counts_.parts; ++number) {
        const PolytePartRecord part = Part(number);
        if (part.hierarchySlot >= counts_.nodes * PolyteNodeChildren) {
            return false;
        }

        const PolyteGroupRecord group = Group(part.group);
        const uint32* const info =
            &nodes_[static_cast<usize>(part.hierarchySlot / PolyteNodeChildren) * PolyteNodeWords +
                    PolyteNodeChildInfo +
                    part.hierarchySlot % PolyteNodeChildren * PolyteNodeChildInfoWords];
        if (info[0] != (Part(group.firstPart).page | group.partCount << PolyteNodePageCountShift) ||
            info[1] != (PolyteNodeLeaf | part.clusterCount)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
