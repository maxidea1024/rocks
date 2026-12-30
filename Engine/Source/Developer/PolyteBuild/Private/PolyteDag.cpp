#include <PolyteBuild/PolyteAssembly.h>

namespace rocks {

Result<void> BuildPolyteDag(const PolyteDagInput& input, PolyteDag& out,
                            PolyteDagIssue* issue) noexcept {
    PolyteAssemblyInput assembly;
    assembly.mesh = input;
    return BuildPolyteAssembly(assembly, out, issue);
}

namespace {

namespace polyte_dag {

// 부품은 차례로 이어져 있다. value가 든 부품을 이분 탐색으로 찾는다.
template <class End>
uint32 FindPart(const Array<PolyteAssemblyPart>& parts, uint32 value, const End& end) noexcept {
    uint32 low = 0;
    uint32 high = static_cast<uint32>(parts.Size());
    while (low < high) {
        const uint32 middle = low + (high - low) / 2;
        if (value < end(parts[middle])) {
            high = middle;
        } else {
            low = middle + 1;
        }
    }

    return low;
}

} // namespace polyte_dag

} // namespace

uint32 PolyteDag::PartOfGroup(uint32 group) const noexcept {
    return polyte_dag::FindPart(parts, group, [](const PolyteAssemblyPart& part) noexcept {
        return part.firstGroup + part.groupCount;
    });
}

uint32 PolyteDag::PartOfCluster(uint32 cluster) const noexcept {
    return polyte_dag::FindPart(parts, cluster, [](const PolyteAssemblyPart& part) noexcept {
        return part.firstCluster + part.clusterCount;
    });
}

} // namespace rocks
