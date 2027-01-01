#include <Renderer/RenderMeshPolyteData.h>

#include <Base/Endian.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Shared/PolyteLayout.h>

namespace rocks::render {

namespace {

bool IsPolyteFormatValid(const RenderMeshPolyteDesc& desc) noexcept {
    using namespace polyte_layout;
    const int32 lowest = -static_cast<int32>(PolytePrecisionBias);
    const int32 highest = static_cast<int32>(PolytePrecisionMask) + lowest;
    return desc.positionPrecision >= lowest && desc.positionPrecision <= highest &&
           desc.normalBits != 0 && desc.normalBits <= PolyteLayoutMaxNormalBits &&
           desc.tangentBits <= PolyteLayoutMaxTangentBits &&
           desc.texCoordChannels <= PolyteLayoutMaxUvChannels;
}

bool AreUvDensitiesValid(const RenderMeshPolyteDesc& desc) noexcept {
    if (!desc.uvDensities.IsEmpty() &&
        desc.uvDensities.Size() != usize{desc.sectionCount} * RenderMeshPolyteUvChannels) {
        return false;
    }

    for (const float density : desc.uvDensities) {
        if (!math::IsFinite(density) || density < 0.0f) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> ValidateRenderMeshPolyte(const RenderMeshPolyteDesc& desc,
                                      usize sectionCount) noexcept {
    using namespace polyte_layout;
    const PolyteTableCounts& counts = desc.counts;
    if (!IsPolyteFormatValid(desc) || desc.sectionCount != sectionCount || counts.pages == 0 ||
        counts.pages > PolyteMaxPages || counts.rootPages == 0 || counts.rootPages > counts.pages ||
        counts.nodes == 0 || counts.nodes > PolyteMaxNodes ||
        counts.attachments > PolyteMaxAttachments || desc.pageBytes.Size() != counts.pages ||
        desc.tables.Size() != counts.Words() * sizeof(uint32) ||
        (desc.source == nullptr && counts.pages != counts.rootPages) ||
        !math::IsFinite(desc.fallbackError) || desc.fallbackError < 0.0f ||
        !AreUvDensitiesValid(desc)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint64 rootBytes = 0;
    for (uint32 page = 0; page < counts.pages; ++page) {
        const bool root = page < counts.rootPages;
        const uint32 limit = root ? PolyteRootPageWords : PolyteStreamingPageWords;
        const uint32 bytes = desc.pageBytes[page];
        if (bytes % sizeof(uint32) != 0 || bytes <= PolytePageHeaderWords * sizeof(uint32) ||
            bytes > uint64{limit} * sizeof(uint32)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        rootBytes += root ? bytes : 0;
    }

    return rootBytes == desc.rootPages.Size() ? Result<void>::Success()
                                              : Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool IsPolytePageHeaderValid(Span<const uint8> bytes, uint32 clusterCount) noexcept {
    using namespace polyte_layout;
    if (bytes.Size() < PolytePageHeaderWords * sizeof(uint32)) {
        return false;
    }

    const auto word = [bytes](uint32 index) noexcept {
        return LoadLittleEndian<uint32>(bytes.Data() + index * sizeof(uint32));
    };
    return word(PolytePageClusterCount) == clusterCount &&
           word(PolytePageVersion) == PolyteLayoutVersion;
}

} // namespace rocks::render
