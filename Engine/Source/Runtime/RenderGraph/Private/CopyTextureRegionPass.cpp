#include <Core/Diagnostics/Log.h>
#include <Platform/Memory.h>
#include <RenderGraph/CopyTextureRegionPass.h>
#include <RenderGraph/GraphPassAccesses.h>

namespace rocks::render {

namespace {

inline constexpr LogCategory LogCopyTextureRegionPass{"RenderGraph.CopyTextureRegion"};

graphics::SubresourceRange SourceRange(const graphics::TextureCopyRegion& region) noexcept {
    return {region.sourceMip, 1, region.sourceSlice, 1};
}

graphics::SubresourceRange DestinationRange(const graphics::TextureCopyRegion& region) noexcept {
    return {region.destinationMip, 1, region.destinationSlice, 1};
}

// regions[index]의 범위가 앞의 사각형에서 이미 나왔는지다.
template <class RangeOf>
bool IsRepeated(Span<const graphics::TextureCopyRegion> regions, usize index,
                RangeOf rangeOf) noexcept {
    for (usize other = 0; other < index; ++other) {
        if (rangeOf(regions[other]) == rangeOf(regions[index])) {
            return true;
        }
    }

    return false;
}

// 실행할 때 쓰는 값이다. regions는 그래프 arena에 있다.
struct RegionCopies {
    GraphTexture destination;
    GraphTexture source;
    const graphics::TextureCopyRegion* regions = nullptr;
    usize count = 0;
};

void ExecuteRegionCopies(GraphPassContext& pass, const RegionCopies& copies) noexcept {
    for (usize index = 0; index < copies.count; ++index) {
        auto copied = pass.Commands().CopyTextureRegion(
            pass.Texture(copies.destination), pass.Texture(copies.source), copies.regions[index]);
        if (!copied) {
            Log::Error(LogCopyTextureRegionPass, "Region {Region} could not be copied: {Error}",
                       index, ErrorCodeName(copied.Error()));
        }
    }
}

} // namespace

Result<GraphPass>
AddCopyTextureRegionPass(RenderGraph& graph, TraceScopeName& name, GraphTexture destination,
                         GraphTexture source,
                         Span<const graphics::TextureCopyRegion> regions) noexcept {
    if (regions.IsEmpty() || destination == source) {
        return Result<GraphPass>::Failure(ErrorCode::InvalidArgument);
    }

    const usize bytes = regions.Size() * sizeof(graphics::TextureCopyRegion);
    auto memory = graph.Arena().TryAllocate(bytes, alignof(graphics::TextureCopyRegion));
    if (!memory) {
        return Result<GraphPass>::Failure(memory.Error());
    }

    platform::MemoryCopy(memory.Value(), regions.Data(), bytes);
    GraphPassAccesses accesses(graph);
    for (usize index = 0; index < regions.Size(); ++index) {
        if (!IsRepeated(regions, index, &SourceRange)) {
            accesses.Texture(source, graphics::ResourceAccess::CopySource,
                             SourceRange(regions[index]));
        }

        if (!IsRepeated(regions, index, &DestinationRange)) {
            accesses.Texture(destination, graphics::ResourceAccess::CopyDestination,
                             DestinationRange(regions[index]));
        }
    }

    RegionCopies copies;
    copies.destination = destination;
    copies.source = source;
    copies.regions = static_cast<const graphics::TextureCopyRegion*>(memory.Value());
    copies.count = regions.Size();
    return graph.AddPass(
        name, GraphPassKind::Copy, GraphPassFlags::None, accesses,
        [copies](GraphPassContext& pass) noexcept { ExecuteRegionCopies(pass, copies); });
}

} // namespace rocks::render
