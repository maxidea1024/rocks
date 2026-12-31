#include "PolytePagePlan.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Shared/PolyteLayout.h>

namespace rocks::polyte_build {

using namespace polyte_layout;

namespace {

namespace polyte_page_plan {

constexpr uint32 MaxPages = PolyteNodePageMask + 1u;
constexpr uint32 RootPageKb = PolyteRootPageWords / 256;
constexpr uint32 MortonBits = 10;

struct GroupOrder {
    // 부품의 뿌리, 메시의 묶음, 부품의 나머지 차례다.
    uint32 stage = 0;
    uint32 owner = 0;
    bool root = false;
    uint32 level = 0;
    uint32 place = 0;
    uint32 group = 0;
};

// 아래 10 bit를 세 칸마다 하나씩 벌린다.
uint32 SpreadBits(uint32 value) noexcept {
    value = (value | (value << 16)) & 0x030000ffu;
    value = (value | (value << 8)) & 0x0300f00fu;
    value = (value | (value << 4)) & 0x030c30c3u;
    return (value | (value << 2)) & 0x09249249u;
}

// 부품 하나나 메시(owner가 부품 수)의 묶음 [first, last)의 자리를 Morton 부호로 적는다.
void PlaceGroups(const PolyteDag& dag, uint32 owner, uint32 first, uint32 last,
                 Span<GroupOrder> order) noexcept {
    if (first == last) {
        return;
    }

    Vec3 low = dag.groups[first].lodSphere.center;
    Vec3 high = low;
    for (uint32 index = first; index < last; ++index) {
        const PolyteClusterGroup& group = dag.groups[index];
        const Vec3& center = group.lodSphere.center;
        low = Vec3(math::Min(low.x, center.x), math::Min(low.y, center.y),
                   math::Min(low.z, center.z));
        high = Vec3(math::Max(high.x, center.x), math::Max(high.y, center.y),
                    math::Max(high.z, center.z));
    }

    const Vec3 size = high - low;
    const float largest = math::Max(size.x, math::Max(size.y, size.z));
    const float lastCell = static_cast<float>((1u << MortonBits) - 1u);
    const float scale = largest > 0.0f ? lastCell / largest : 0.0f;
    const auto cell = [&](float value) noexcept {
        return SpreadBits(static_cast<uint32>(math::Min(value * scale + 0.5f, lastCell)));
    };
    const bool mesh = owner == dag.parts.Size();
    for (uint32 index = first; index < last; ++index) {
        const PolyteClusterGroup& group = dag.groups[index];
        const Vec3 offset = group.lodSphere.center - low;
        const uint32 code = cell(offset.x) | (cell(offset.y) << 1) | (cell(offset.z) << 2);
        order[index].stage = mesh ? 1 : group.root ? 0 : 2;
        order[index].owner = owner;
        order[index].root = group.root;
        order[index].level = group.level;
        order[index].place = (group.level & 1u) != 0 ? ~code : code;
        order[index].group = index;
    }
}

// 부모가 없는 묶음이 맨 앞이고 그다음은 거친 단계부터다. 한 단계 안에서는 Morton 차례이고, 단계마다
// 방향을 뒤집어 한 단계의 끝과 다음 단계의 처음이 가깝다. 부품의 뿌리는 메시보다 앞, 나머지는
// 메시의 뒤다: 남는 루트 page에는 메시 전체의 거친 단계가 먼저 든다.
Result<void> OrderGroups(const PolyteDag& dag, Array<GroupOrder>& order) noexcept {
    if (auto sized = order.TryResize(dag.groups.Size()); !sized) {
        return sized;
    }

    for (uint32 part = 0; part < dag.parts.Size(); ++part) {
        const PolyteAssemblyPart& groups = dag.parts[part];
        PlaceGroups(dag, part, groups.firstGroup, groups.firstGroup + groups.groupCount,
                    order.View());
    }

    PlaceGroups(dag, static_cast<uint32>(dag.parts.Size()), dag.FirstMeshGroup(),
                static_cast<uint32>(dag.groups.Size()), order.View());
    algo::Sort(order.View(), [](const GroupOrder& a, const GroupOrder& b) noexcept {
        if (a.stage != b.stage) {
            return a.stage < b.stage;
        }

        if (a.owner != b.owner) {
            return a.owner < b.owner;
        }

        if (a.root != b.root) {
            return a.root;
        }

        if (a.level != b.level) {
            return a.level > b.level;
        }

        return a.place != b.place ? a.place < b.place : a.group < b.group;
    });
    return Result<void>::Success();
}

struct ChildOrder {
    float along = 0.0f;
    uint32 cluster = 0;
};

class Planner {
public:
    Planner(const PolyteDag& dag, Span<const ClusterPiece> pieces, Span<const ClusterCode> codes,
            PagePlan& plan, PolyteEncodedMesh& out) noexcept
        : dag_(dag), pieces_(pieces), codes_(codes), plan_(plan), out_(out),
          children_(plan.pieces.GetAllocator()) {
    }

    Result<void> Run() noexcept {
        Array<GroupOrder> order(plan_.pieces.GetAllocator());
        if (auto ordered = OrderGroups(dag_, order); !ordered) {
            return ordered;
        }

        if (!plan_.places.TryResize(pieces_.Size()) || !out_.groups.TryResize(dag_.groups.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 뿌리 묶음은 대신 그릴 부모가 없으므로 모두 루트 page에 둔다. 그래서 루트 page가 설정보다
        // 늘 수 있다.
        for (const GroupOrder& entry : order) {
            if (placingRoots_ && !entry.root) {
                placingRoots_ = false;
                rootPages_ = math::Max(rootPages_, static_cast<uint32>(out_.pages.Size()));
            }

            if (auto placed = PlaceGroup(entry.group); !placed) {
                return placed;
            }
        }

        if (placingRoots_) {
            rootPages_ = static_cast<uint32>(out_.pages.Size());
        }

        if (auto closed = plan_.pageStarts.TryPushBack(static_cast<uint32>(plan_.pieces.Size()));
            !closed) {
            return closed;
        }

        out_.rootPageCount = math::Min(rootPages_, static_cast<uint32>(out_.pages.Size()));
        if (auto linked = LinkParents(); !linked) {
            return linked;
        }

        return LinkPages();
    }

    void SetRootPages(uint32 count) noexcept {
        rootPages_ = count;
    }

private:
    Result<void> PlaceGroup(uint32 number) noexcept {
        const PolyteClusterGroup& group = dag_.groups[number];
        children_.Clear();
        for (const uint32 child : dag_.Children(group)) {
            const Vec3& center = dag_.set.clusters[child].sphere.center;
            if (auto added =
                    children_.TryPushBack(ChildOrder{center.x + center.y + center.z, child});
                !added) {
                return added;
            }
        }

        algo::Sort(children_.View(), [](const ChildOrder& a, const ChildOrder& b) noexcept {
            return a.along != b.along ? a.along < b.along : a.cluster < b.cluster;
        });
        out_.groups[number].firstPart = static_cast<uint32>(out_.parts.Size());
        for (const ChildOrder& child : children_) {
            for (uint32 piece = child.cluster; piece != PolyteNoGroup;
                 piece = pieces_[piece].next) {
                if (auto placed = PlacePiece(number, piece); !placed) {
                    return placed;
                }
            }
        }

        if (children_.IsEmpty()) {
            if (auto placed = PlaceEmptyPart(number); !placed) {
                return placed;
            }
        }

        out_.groups[number].partCount =
            static_cast<uint32>(out_.parts.Size()) - out_.groups[number].firstPart;
        return Result<void>::Success();
    }

    // 붙임만 가진 묶음이다. 이미 열린 page에 두므로 cluster가 없는 page는 생기지 않는다: 부품의
    // 뿌리가 늘 앞에 있다.
    Result<void> PlaceEmptyPart(uint32 group) noexcept {
        if (out_.pages.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        PolyteEncodedPage& page = out_.pages.Last();
        PolytePartRecord part;
        part.group = group;
        part.page = static_cast<uint32>(out_.pages.Size()) - 1;
        part.firstCluster = page.clusterCount;
        ++page.partCount;
        return out_.parts.TryPushBack(part);
    }

    Result<void> PlacePiece(uint32 group, uint32 piece) noexcept {
        const uint32 words = codes_[piece].Words();
        const uint32 limit = placingRoots_ || out_.pages.Size() <= rootPages_
                                 ? PolyteRootPageWords
                                 : PolyteStreamingPageWords;
        if (out_.pages.IsEmpty() || out_.pages.Last().wordCount + words > limit) {
            if (auto opened = OpenPage(); !opened) {
                return opened;
            }
        }

        PolyteEncodedPage& page = out_.pages.Last();
        const uint32 number = static_cast<uint32>(out_.pages.Size()) - 1;
        if (page.partCount == 0 || out_.parts.Last().group != group) {
            PolytePartRecord part;
            part.group = group;
            part.page = number;
            part.firstCluster = page.clusterCount;
            if (auto added = out_.parts.TryPushBack(part); !added) {
                return added;
            }

            ++page.partCount;
        }

        plan_.places[piece] = PiecePlace{number, page.clusterCount};
        ++out_.parts.Last().clusterCount;
        ++page.clusterCount;
        page.wordCount += words;
        return plan_.pieces.TryPushBack(piece);
    }

    Result<void> OpenPage() noexcept {
        if (out_.pages.Size() == MaxPages) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        PolyteEncodedPage page;
        page.wordCount = PolytePageHeaderWords;
        page.firstPart = static_cast<uint32>(out_.parts.Size());
        if (auto started = plan_.pageStarts.TryPushBack(static_cast<uint32>(plan_.pieces.Size()));
            !started) {
            return started;
        }

        return out_.pages.TryPushBack(page);
    }

    // 묶음마다 부모 cluster의 자리를 적는다.
    Result<void> LinkParents() noexcept {
        for (usize number = 0; number < dag_.groups.Size(); ++number) {
            const PolyteClusterGroup& group = dag_.groups[number];
            PolyteGroupRecord& encoded = out_.groups[number];
            encoded.firstParent = static_cast<uint32>(out_.groupParents.Size());
            for (uint32 index = 0; index < group.parentCount; ++index) {
                for (uint32 piece = group.firstParent + index; piece != PolyteNoGroup;
                     piece = pieces_[piece].next) {
                    const PiecePlace& place = plan_.places[piece];
                    if (auto added = out_.groupParents.TryPushBack(
                            (place.page << PolytePlacePageShift) | place.index);
                        !added) {
                        return added;
                    }
                }
            }

            encoded.parentCount =
                static_cast<uint32>(out_.groupParents.Size()) - encoded.firstParent;
        }

        return Result<void>::Success();
    }

    // page에 든 묶음의 부모가 있는 묶음이 통째로 먼저 올라와야 한다(UE
    // CalculatePageDependenciesAndFixups). 부모의 page만 기다리면, 부모의 묶음이 두 page에 걸쳐
    // 있을 때 뒤 page가 늦는 동안 그 위의 거친 cluster와 이 묶음이 겹쳐 그려진다.
    Result<void> LinkPages() noexcept {
        for (uint32 number = 0; number < out_.pages.Size(); ++number) {
            PolyteEncodedPage& page = out_.pages[number];
            page.firstDependency = static_cast<uint32>(out_.pageDependencies.Size());
            for (uint32 index = 0; index < page.partCount; ++index) {
                const PolyteClusterGroup& group =
                    dag_.groups[out_.parts[page.firstPart + index].group];
                uint32 before = PolyteNoGroup;
                for (uint32 parent = 0; parent < group.parentCount; ++parent) {
                    const uint32 above = dag_.set.clusters[group.firstParent + parent].group;
                    if (above == before) {
                        continue;
                    }

                    before = above;
                    if (auto added = DependOnGroup(number, above); !added) {
                        return added;
                    }
                }
            }

            algo::Sort(
                out_.pageDependencies.View().Slice(page.firstDependency, page.dependencyCount));
        }

        return Result<void>::Success();
    }

    Result<void> DependOnGroup(uint32 number, uint32 above) noexcept {
        const PolyteGroupRecord& group = out_.groups[above];
        for (uint32 index = 0; index < group.partCount; ++index) {
            const uint32 needed = out_.parts[group.firstPart + index].page;
            if (needed == number || needed < out_.rootPageCount) {
                continue;
            }

            // 거친 단계를 먼저 놓았으므로 부모의 묶음은 늘 앞에 있다.
            if (needed > number) {
                return Result<void>::Failure(ErrorCode::CycleDetected);
            }

            if (auto added = AddDependency(out_.pages[number], needed); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddDependency(PolyteEncodedPage& page, uint32 needed) noexcept {
        for (uint32 index = 0; index < page.dependencyCount; ++index) {
            if (out_.pageDependencies[page.firstDependency + index] == needed) {
                return Result<void>::Success();
            }
        }

        ++page.dependencyCount;
        return out_.pageDependencies.TryPushBack(needed);
    }

    const PolyteDag& dag_;
    Span<const ClusterPiece> pieces_;
    Span<const ClusterCode> codes_;
    PagePlan& plan_;
    PolyteEncodedMesh& out_;
    Array<ChildOrder> children_;
    uint32 rootPages_ = 1;
    bool placingRoots_ = true;
};

} // namespace polyte_page_plan

} // namespace

Result<void> PlanPages(const PolyteDag& dag, Span<const ClusterPiece> pieces,
                       Span<const ClusterCode> codes, uint32 minimumResidencyKb, PagePlan& plan,
                       PolyteEncodedMesh& out) noexcept {
    using namespace polyte_page_plan;

    Planner planner(dag, pieces, codes, plan, out);
    const uint32 pages =
        minimumResidencyKb / RootPageKb + (minimumResidencyKb % RootPageKb != 0 ? 1 : 0);
    planner.SetRootPages(math::Min(math::Max(pages, 1u), MaxPages));
    return planner.Run();
}

} // namespace rocks::polyte_build
