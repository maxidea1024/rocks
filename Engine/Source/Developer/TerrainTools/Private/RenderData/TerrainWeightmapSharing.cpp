// weightmap 텍스처 나누기(Docs/Design/Terrain 14.7.2절).
#include <Core/Error.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/RenderData/TerrainWeightmapSharing.h>
#include <TerrainTools/RenderData/TerrainWeightmapTexture.h>

namespace rocks {

namespace {

constexpr int32 SharingChannelCount = TerrainWeightmapTexture::ChannelCount;
// 채널 집합의 수(빈 집합 포함)와 다 찬 집합이다.
constexpr uint32 SharingSetCount = 1u << SharingChannelCount;
constexpr uint32 SharingFullSet = SharingSetCount - 1;

// 같은 채널 집합을 쓴, 아직 다 차지 않은 공유 텍스처들이다.
struct SharingOpenTextures {
    Array<int32> textures{TerrainAllocator()};
};

int32 SharingChannelsIn(uint32 set) noexcept {
    int32 count = 0;
    for (int32 channel = 0; channel < SharingChannelCount; ++channel) {
        count += static_cast<int32>((set >> channel) & 1u);
    }

    return count;
}

Result<void> SharingReadChannels(Span<const TerrainWeightmapAllocation> allocations,
                                 Array<uint8>& out) noexcept {
    for (const TerrainWeightmapAllocation& allocation : allocations) {
        // 번호 틈이 없으면 번호는 배치 수보다 작다.
        if (allocation.textureIndex < 0 ||
            static_cast<usize>(allocation.textureIndex) >= allocations.Size() ||
            allocation.channel < 0 || allocation.channel >= SharingChannelCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const usize texture = static_cast<usize>(allocation.textureIndex);
        if (texture >= out.Size()) {
            if (auto resized = out.TryResize(texture + 1); !resized) {
                return resized;
            }
        }

        const uint32 bit = 1u << allocation.channel;
        if ((out[texture] & bit) != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        out[texture] = static_cast<uint8>(out[texture] | bit);
    }

    for (const uint8 channels : out) {
        if (channels == 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<int32> SharingAssign(Span<const uint8> channels, Array<int32>& out) noexcept {
    if (auto reserved = out.TryReserve(channels.Size()); !reserved) {
        return Result<int32>::Failure(reserved.Error());
    }

    SharingOpenTextures open[SharingSetCount];
    int32 count = 0;
    for (const uint8 wanted : channels) {
        if (wanted == 0 || wanted > SharingFullSet) {
            return Result<int32>::Failure(ErrorCode::InvalidArgument);
        }

        uint32 best = 0;
        for (uint32 set = 1; set < SharingFullSet; ++set) {
            if ((set & wanted) == 0 && !open[set].textures.IsEmpty() &&
                SharingChannelsIn(set) > SharingChannelsIn(best)) {
                best = set;
            }
        }

        int32 texture = count;
        if (best == 0) {
            ++count;
        } else {
            texture = open[best].textures.Last();
            (void)open[best].textures.TryPopBack();
        }

        (void)out.TryPushBack(texture);
        const uint32 filled = best | wanted;
        if (filled != SharingFullSet) {
            if (auto added = open[filled].textures.TryPushBack(texture); !added) {
                return Result<int32>::Failure(added.Error());
            }
        }
    }

    return Result<int32>::Success(count);
}

} // namespace

Result<void>
TerrainWeightmapSharing::ReadChannels(Span<const TerrainWeightmapAllocation> allocations,
                                      Array<uint8>& out) noexcept {
    out.Clear();
    auto read = SharingReadChannels(allocations, out);
    if (!read) {
        out.Clear();
    }

    return read;
}

Result<int32> TerrainWeightmapSharing::Assign(Span<const uint8> channels,
                                              Array<int32>& out) noexcept {
    out.Clear();
    auto assigned = SharingAssign(channels, out);
    if (!assigned) {
        out.Clear();
    }

    return assigned;
}

} // namespace rocks
