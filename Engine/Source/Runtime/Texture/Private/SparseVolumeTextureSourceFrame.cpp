#include <Texture/SparseVolumeTextureData.h>
#include <Texture/SparseVolumeTextureSourceFrame.h>

// sparse volume texture 원본 프레임 함수다(Docs/Design/Renderer 48.11절 4).
namespace rocks {

namespace {

IntVec3 SvtSourceMin(const IntVec3& a, const IntVec3& b) noexcept {
    return IntVec3(a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z);
}

IntVec3 SvtSourceMax(const IntVec3& a, const IntVec3& b) noexcept {
    return IntVec3(a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z);
}

} // namespace

SparseVolumeTextureSourceSize
DescribeSparseVolumeTextureSource(Span<const SparseVolumeTextureSourceFrame> frames) noexcept {
    SparseVolumeTextureSourceSize size;
    if (frames.IsEmpty()) {
        return size;
    }

    IntVec3 minimum = frames[0].aabbMin;
    IntVec3 maximum = frames[0].aabbMax;
    for (const SparseVolumeTextureSourceFrame& frame : frames) {
        minimum = SvtSourceMin(minimum, frame.aabbMin);
        maximum = SvtSourceMax(maximum, frame.aabbMax);
    }

    size.volumeResolution = maximum;
    size.mipCount = SparseVolumeTextureMipCount(minimum, maximum);
    return size;
}

} // namespace rocks
