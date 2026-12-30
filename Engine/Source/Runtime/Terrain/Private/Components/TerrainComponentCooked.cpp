// 쿠킹한 레벨에서 지형 component의 렌더 데이터 읽기(Docs/Design/Terrain 9.7.3절).
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/Components/TerrainCookedComponentData.h>
#include <Terrain/Grass/TerrainGrassMapFormat.h>
#include <Terrain/Render/TerrainTextureCodec.h>
#include <Terrain/TerrainAllocator.h>

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Object/CookedLevelData.h>

namespace rocks {

namespace {

// 크기가 texels인 정사각 텍스처를 만든다. mip 수는 자리와 묶음의 검사가 본다.
Result<SharedPtr<TerrainRenderTexture>> CookedComponentTexture(TerrainPackedTextureKind kind,
                                                               int32 texels,
                                                               Array<uint8>&& packed) noexcept {
    using TextureResult = Result<SharedPtr<TerrainRenderTexture>>;
    auto info = TerrainTextureCodec::ReadInfo(packed.View());
    if (!info) {
        return TextureResult::Failure(info.Error());
    }

    if (info.Value().kind != kind || info.Value().size != IntVec2(texels, texels)) {
        return TextureResult::Failure(ErrorCode::CorruptData);
    }

    return TerrainRenderTexture::CreatePacked(Move(packed));
}

// 배치가 weightmap textureCount개를 빠짐없이 가리키고 두 layer가 한 channel을 나눠 쓰지 않는지다.
// 번호와 channel의 범위는 TerrainWeightmaps::Create가 본다.
bool CookedAllocationsFit(Span<const TerrainWeightmapAllocation> allocations,
                          usize textureCount) noexcept {
    int32 highest = -1;
    for (usize index = 0; index < allocations.Size(); ++index) {
        const TerrainWeightmapAllocation& allocation = allocations[index];
        highest = math::Max(highest, allocation.textureIndex);
        for (usize other = 0; other < index; ++other) {
            if (allocations[other].textureIndex == allocation.textureIndex &&
                allocations[other].channel == allocation.channel) {
                return false;
            }
        }
    }

    return static_cast<usize>(highest + 1) == textureCount;
}

// 검사가 거부한 값은 쿠킹 byte의 손상이다.
Result<void> CookedComponentError(ErrorCode error) noexcept {
    return Result<void>::Failure(error == ErrorCode::InvalidArgument ? ErrorCode::CorruptData
                                                                     : error);
}

} // namespace

Result<void> TerrainComponent::ReadCookedLevelData(CookedLevelDataReader& in) noexcept {
    (void)SetRenderData(TerrainHeightmapSlot{}, SharedPtr<const TerrainWeightmaps>{});
    (void)SetGrassMap({});
    auto read = TerrainCookedComponentData::TryRead(in.Bytes());
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    TerrainCookedComponentData& data = read.Value();
    if (data.componentSizeQuads != componentSizeQuads ||
        data.subsectionSizeQuads != subsectionSizeQuads || data.numSubsections != numSubsections ||
        !TerrainSizing::IsValidSubsectionSizeQuads(subsectionSizeQuads) ||
        !TerrainSizing::IsValidNumSubsections(numSubsections)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (!CookedAllocationsFit(weightmapLayerAllocations.View(), data.weightmaps.Size())) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const int32 texels = numSubsections * (subsectionSizeQuads + 1);
    auto heightmap =
        CookedComponentTexture(TerrainPackedTextureKind::Heightmap, texels, Move(data.heightmap));
    if (!heightmap) {
        return Result<void>::Failure(heightmap.Error());
    }

    // component 하나가 텍스처 전체를 쓴다.
    TerrainHeightmapSlot slot;
    slot.heightmap = Move(heightmap.Value());
    const float texelScale = 1.0f / static_cast<float>(texels);
    slot.scaleBias = Vec4(texelScale, texelScale, 0.0f, 0.0f);
    slot.localBox = data.localBox;
    slot.mipToMipMaxDeltas = Move(data.mipToMipMaxDeltas);
    slot.heightBlocks = Move(data.heightBlocks);

    Array<SharedPtr<TerrainRenderTexture>> textures(TerrainAllocator());
    for (Array<uint8>& packed : data.weightmaps) {
        auto texture =
            CookedComponentTexture(TerrainPackedTextureKind::Weightmap, texels, Move(packed));
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        if (auto added = textures.TryPushBack(Move(texture.Value())); !added) {
            return added;
        }
    }

    auto weightmaps = TerrainWeightmaps::Create(weightmapLayerAllocations.View(), Move(textures));
    if (!weightmaps) {
        return CookedComponentError(weightmaps.Error());
    }

    SharedPtr<const TerrainGrassMap> grass;
    if (!data.grassMap.IsEmpty()) {
        auto unpacked = TerrainGrassMapFormat::TryUnpack(data.grassMap.View());
        if (!unpacked) {
            return Result<void>::Failure(unpacked.Error());
        }

        if (unpacked.Value()->ComponentSizeQuads() != componentSizeQuads) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        grass = Move(unpacked.Value());
    }

    if (auto set = SetRenderData(Move(slot), Move(weightmaps.Value())); !set) {
        return CookedComponentError(set.Error());
    }

    return SetGrassMap(Move(grass));
}

} // namespace rocks
