#include <WorldIntegration/Meshes/MeshPolyteRenderDesc.h>

#include <Base/NumericLimits.h>
#include <Mesh/Common/MeshUvDensity.h>

namespace rocks {

static_assert(render::RenderMeshPolyteUvChannels == MeshUvDensityChannels);

Result<void> MakeMeshPolyteRenderDesc(const MeshPolyte& polyte, Span<const uint8> tables,
                                      Span<const Span<const uint8>> rootPages,
                                      MeshPolyteRenderStorage& out,
                                      Array<StreamedBulkRenderStreamSource::Part>& parts) noexcept {
    if (!polyte.IsPresent()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (tables.Size() != polyte.tables.rawBytes || rootPages.Size() != polyte.rootPageCount ||
        polyte.rootPageCount > polyte.pages.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.tables.Clear();
    out.pageBytes.Clear();
    out.rootPages.Clear();
    out.uvDensities.Clear();
    out.desc = render::RenderMeshPolyteDesc{};
    parts.Clear();
    if (auto reserved = out.pageBytes.TryReserve(polyte.pages.Size()); !reserved) {
        return reserved;
    }

    const bool streams = polyte.pages.Size() > polyte.rootPageCount;
    if (auto reserved = parts.TryReserve(streams ? polyte.pages.Size() : 0); !reserved) {
        return reserved;
    }

    for (usize page = 0; page < polyte.pages.Size(); ++page) {
        const BulkDataRef& bulk = polyte.pages[page];
        const bool root = page < polyte.rootPageCount;
        if (bulk.rawBytes == 0 || bulk.rawBytes > NumericLimits<uint32>::Max() ||
            (root && rootPages[page].Size() != bulk.rawBytes)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        (void)out.pageBytes.TryPushBack(static_cast<uint32>(bulk.rawBytes));
        if (root) {
            if (auto copied = out.rootPages.TryAppend(rootPages[page]); !copied) {
                return copied;
            }
        }

        if (streams) {
            StreamedBulkRenderStreamSource::Part part;
            if (!root) {
                part.bulk = bulk;
                part.bytes = bulk.rawBytes;
            }

            (void)parts.TryPushBack(part);
        }
    }

    if (auto copied = out.tables.TryAppend(tables); !copied) {
        return copied;
    }

    if (auto copied = out.uvDensities.TryAppend(polyte.uvDensities.View()); !copied) {
        return copied;
    }

    out.desc.counts = polyte.TableCounts();
    out.desc.sectionCount = polyte.sectionCount;
    out.desc.positionPrecision = polyte.positionPrecision;
    out.desc.normalBits = polyte.normalBits;
    out.desc.tangentBits = polyte.tangentBits;
    out.desc.texCoordChannels = polyte.texCoordChannels;
    out.desc.colors = polyte.colors;
    out.desc.voxels = polyte.HasVoxels();
    out.desc.fallbackError = polyte.fallbackError;
    out.desc.uvDensities = out.uvDensities.View();
    out.desc.tables = out.tables.View();
    out.desc.pageBytes = out.pageBytes.View();
    out.desc.rootPages = out.rootPages.View();
    return Result<void>::Success();
}

} // namespace rocks
