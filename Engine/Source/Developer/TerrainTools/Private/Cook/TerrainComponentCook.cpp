// 지형 component의 쿠킹 렌더 데이터 만들기(Docs/Design/Terrain 9.7.3절).
#include <TerrainTools/Cook/TerrainComponentCook.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Move.h>
#include <Terrain/Render/TerrainTextureCodec.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TerrainTools/RenderData/TerrainWeightmapSharing.h>

namespace rocks {

namespace {

TerrainPackedTextureInfo CookTextureInfo(const TerrainComponentTexels& texels,
                                         TerrainPackedTextureKind kind) noexcept {
    TerrainPackedTextureInfo info;
    info.kind = kind;
    info.size = IntVec2(texels.ComponentTexels(), texels.ComponentTexels());
    info.mipCount = texels.MipCount();
    return info;
}

Result<void> CookHeightmap(const TerrainComponentTexels& texels, const TerrainMergedData& merged,
                           Array<uint8>& chain, TerrainCookedComponentData& out) noexcept {
    if (auto built = TerrainRenderData::BuildHeightmapMips(texels, merged.heights.View(),
                                                           merged.normalX.View(),
                                                           merged.normalY.View(), chain.View());
        !built) {
        return built;
    }

    Array<double> deltas(TerrainAllocator());
    if (auto sized = deltas.TryResize(texels.MipToMipMaxDeltaCount()); !sized) {
        return sized;
    }

    auto box = TerrainRenderData::ComputeHeightBounds(texels, chain.View(), deltas.View());
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    out.localBox = box.Value();
    if (auto sized = out.mipToMipMaxDeltas.TryResize(deltas.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < deltas.Size(); ++index) {
        out.mipToMipMaxDeltas[index] = static_cast<float>(deltas[index]);
    }

    if (auto sized = out.heightBlocks.TryResize(texels.HeightBlockCount()); !sized) {
        return sized;
    }

    if (auto blocks =
            TerrainRenderData::ComputeHeightBlocks(texels, chain.View(), out.heightBlocks.View());
        !blocks) {
        return blocks;
    }

    return TerrainTextureCodec::TryPack(
        CookTextureInfo(texels, TerrainPackedTextureKind::Heightmap), chain.View(), out.heightmap);
}

// ownTexture번 자기 텍스처를 만들어 압축한다.
Result<void> CookWeightmap(const TerrainComponentTexels& texels, const TerrainMergedData& merged,
                           Span<const TerrainWeightmapAllocation> allocations, int32 ownTexture,
                           Array<uint8>& chain, Array<uint8>& packed) noexcept {
    for (usize index = 0; index < chain.Size(); ++index) {
        chain[index] = 0;
    }

    for (const TerrainWeightmapAllocation& allocation : allocations) {
        if (allocation.textureIndex != ownTexture) {
            continue;
        }

        for (const TerrainMergedWeights& layer : merged.weights) {
            if (layer.layerInfo != allocation.layerInfo.asset) {
                continue;
            }

            if (layer.weights.Size() != texels.VertexCount()) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (auto written = TerrainRenderData::WriteWeightmapChannel(
                    texels, allocation.channel, layer.weights.View(), chain.View());
                !written) {
                return written;
            }

            break;
        }
    }

    if (auto built =
            TerrainRenderData::GenerateMips(texels, TerrainMipKind::Weightmap, chain.View());
        !built) {
        return built;
    }

    return TerrainTextureCodec::TryPack(
        CookTextureInfo(texels, TerrainPackedTextureKind::Weightmap), chain.View(), packed);
}

} // namespace

Result<TerrainCookedComponentData>
TerrainComponentCook::Build(const TerrainComponentTexels& texels, const TerrainMergedData& merged,
                            Span<const TerrainWeightmapAllocation> allocations) noexcept {
    using BuildResult = Result<TerrainCookedComponentData>;
    if (merged.heights.IsEmpty()) {
        return BuildResult::Failure(ErrorCode::NotFound);
    }

    const usize vertices = texels.VertexCount();
    if (merged.heights.Size() != vertices || merged.normalX.Size() != vertices ||
        merged.normalY.Size() != vertices) {
        return BuildResult::Failure(ErrorCode::CorruptData);
    }

    // 텍스처마다 쓰는 channel 집합이다. 길이가 텍스처 수다.
    Array<uint8> channels(TerrainAllocator());
    if (auto read = TerrainWeightmapSharing::ReadChannels(allocations, channels); !read) {
        return BuildResult::Failure(
            read.Error() == ErrorCode::InvalidArgument ? ErrorCode::CorruptData : read.Error());
    }

    Array<uint8> chain(TerrainAllocator());
    if (auto sized = chain.TryResize(texels.MipChainByteSize()); !sized) {
        return BuildResult::Failure(sized.Error());
    }

    TerrainCookedComponentData out;
    out.subsectionSizeQuads = texels.SubsectionSizeQuads();
    out.numSubsections = texels.NumSubsections();
    out.componentSizeQuads = texels.SubsectionSizeQuads() * texels.NumSubsections();
    if (auto cooked = CookHeightmap(texels, merged, chain, out); !cooked) {
        return BuildResult::Failure(cooked.Error());
    }

    for (usize texture = 0; texture < channels.Size(); ++texture) {
        Array<uint8> packed(TerrainAllocator());
        if (auto cooked = CookWeightmap(texels, merged, allocations, static_cast<int32>(texture),
                                        chain, packed);
            !cooked) {
            return BuildResult::Failure(cooked.Error());
        }

        if (auto added = out.weightmaps.TryPushBack(Move(packed)); !added) {
            return BuildResult::Failure(added.Error());
        }
    }

    return BuildResult::Success(Move(out));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
