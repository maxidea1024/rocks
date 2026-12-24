#include <Mesh/StaticMesh/PolytePageView.h>
#include <Mesh/StaticMesh/StaticMeshPolyteValidation.h>
#include <Shared/PolyteLayout.h>

#include "../Common/MeshRenderLodChecks.h"

// 쿠킹 Polyte 데이터의 로드 검증이다(Docs/Design/Polyte 3.1절).
namespace rocks {
namespace {

namespace static_mesh_polyte_validation {

Result<void> Corrupt(MeshDiagnostic* failure, uint32 page) noexcept {
    return mesh_render_checks::Corrupt(failure, MeshIssue::RenderPolyte, page, 0);
}

bool ValidFormat(const StaticMeshPolyte& polyte) noexcept {
    using namespace polyte_layout;
    const int32 lowest = -static_cast<int32>(PolytePrecisionBias);
    const int32 highest = static_cast<int32>(PolytePrecisionMask) + lowest;
    return polyte.positionPrecision >= lowest && polyte.positionPrecision <= highest &&
           polyte.normalBits != 0 && polyte.normalBits <= PolyteLayoutMaxNormalBits &&
           polyte.tangentBits <= PolyteLayoutMaxTangentBits &&
           polyte.texCoordChannels <= PolyteLayoutMaxUvChannels;
}

bool ValidCounts(const StaticMeshPolyte& polyte) noexcept {
    const PolyteTableCounts counts = polyte.TableCounts();
    return polyte.pages.Size() <= PolyteMaxPages && counts.rootPages != 0 &&
           counts.rootPages <= counts.pages && counts.nodes != 0 &&
           counts.nodes <= PolyteMaxNodes && polyte.hierarchyDepth != 0 &&
           polyte.hierarchyDepth <= counts.nodes && polyte.clusterCount >= counts.pages &&
           !polyte.tables.IsEmpty() && polyte.tables.rawBytes == counts.Words() * sizeof(uint32);
}

} // namespace static_mesh_polyte_validation

} // namespace

Result<void> ValidateStaticMeshPolyte(const StaticMeshPolyte& polyte, usize sectionCount,
                                      MeshDiagnostic* failure) noexcept {
    using namespace static_mesh_polyte_validation;
    if (!polyte.IsPresent()) {
        return Result<void>::Success();
    }

    if (!ValidFormat(polyte) || !ValidCounts(polyte) || polyte.sectionCount != sectionCount) {
        return Corrupt(failure, MeshNoIndex);
    }

    for (uint32 page = 0; page < polyte.pages.Size(); ++page) {
        const BulkDataRef& data = polyte.pages[page];
        const uint32 limit = page < polyte.rootPageCount ? polyte_layout::PolyteRootPageWords
                                                         : polyte_layout::PolyteStreamingPageWords;
        if (data.IsEmpty() || data.rawBytes % sizeof(uint32) != 0 ||
            data.rawBytes <= polyte_layout::PolytePageHeaderWords * sizeof(uint32) ||
            data.rawBytes > uint64{limit} * sizeof(uint32)) {
            return Corrupt(failure, page);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
