#include <PolyteData/PolytePageView.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/Common/MeshPolyteValidation.h>
#include <Mesh/Common/MeshUvDensity.h>
#include <Shared/PolyteLayout.h>

#include "MeshRenderLodChecks.h"

// 쿠킹 Polyte 데이터의 로드 검증이다(Docs/Design/Polyte 3.1절).
namespace rocks {
namespace {

namespace mesh_polyte_validation {

Result<void> Corrupt(MeshDiagnostic* failure, uint32 page) noexcept {
    return mesh_render_checks::Corrupt(failure, MeshIssue::RenderPolyte, page, 0);
}

bool ValidFormat(const MeshPolyte& polyte) noexcept {
    using namespace polyte_layout;
    const int32 lowest = -static_cast<int32>(PolytePrecisionBias);
    const int32 highest = static_cast<int32>(PolytePrecisionMask) + lowest;
    return polyte.positionPrecision >= lowest && polyte.positionPrecision <= highest &&
           polyte.normalBits != 0 && polyte.normalBits <= PolyteLayoutMaxNormalBits &&
           polyte.tangentBits <= PolyteLayoutMaxTangentBits &&
           polyte.texCoordChannels <= PolyteLayoutMaxUvChannels &&
           math::IsFinite(polyte.fallbackError) && polyte.fallbackError >= 0.0f;
}

bool ValidCounts(const MeshPolyte& polyte) noexcept {
    const PolyteTableCounts counts = polyte.TableCounts();
    return polyte.pages.Size() <= PolyteMaxPages && counts.rootPages != 0 &&
           counts.rootPages <= counts.pages && counts.nodes != 0 &&
           counts.nodes <= PolyteMaxNodes && polyte.hierarchyDepth != 0 &&
           polyte.hierarchyDepth <= counts.nodes &&
           polyte.hierarchyDepth <= PolyteMaxHierarchyDepth &&
           polyte.clusterCount >= counts.pages &&
           (polyte.boneCount != 0 || polyte.nodeBoneWordCount == 0) &&
           polyte.nodeBoneWordCount <= polyte_layout::PolyteNodeBonePlaceMask &&
           !polyte.tables.IsEmpty() && polyte.tables.rawBytes == counts.Words() * sizeof(uint32);
}

// 부품마다 붙임이 하나 이상 있고, 본이 움직이는 메시면 붙임이 본을 따른다.
bool ValidAssembly(const MeshPolyte& polyte) noexcept {
    const bool influenced = polyte.influenceRowCount != 0;
    return polyte.attachmentCount <= PolyteMaxAttachments &&
           polyte.subtreeCount <= polyte.attachmentCount &&
           (polyte.subtreeCount != 0) == polyte.IsAssembly() &&
           influenced == (polyte.IsAssembly() && polyte.boneCount != 0);
}

// brick은 voxel을 하나 이상, voxel cluster는 brick을 하나 이상 가진다.
bool ValidVoxels(const MeshPolyte& polyte) noexcept {
    return polyte.voxelClusterCount <= polyte.clusterCount &&
           polyte.brickCount >= polyte.voxelClusterCount &&
           polyte.voxelCount >= polyte.brickCount && (polyte.HasVoxels() || polyte.voxelCount == 0);
}

bool ValidUvDensities(const MeshPolyte& polyte) noexcept {
    if (polyte.uvDensities.Size() != usize{polyte.sectionCount} * MeshUvDensityChannels) {
        return false;
    }

    for (const float density : polyte.uvDensities) {
        if (!math::IsFinite(density) || density < 0.0f) {
            return false;
        }
    }

    return true;
}

} // namespace mesh_polyte_validation

} // namespace

Result<void> ValidateMeshPolyte(const MeshPolyte& polyte, usize sectionCount, usize boneCount,
                                MeshDiagnostic* failure) noexcept {
    using namespace mesh_polyte_validation;
    if (!polyte.IsPresent()) {
        return Result<void>::Success();
    }

    if (!ValidFormat(polyte) || !ValidCounts(polyte) || polyte.sectionCount != sectionCount ||
        polyte.boneCount != boneCount || !ValidVoxels(polyte) || !ValidAssembly(polyte) ||
        !ValidUvDensities(polyte)) {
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
