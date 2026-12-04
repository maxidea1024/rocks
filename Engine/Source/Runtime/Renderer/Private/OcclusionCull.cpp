#include <Renderer/OcclusionCull.h>

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>

namespace rocks::render {

namespace {

double Saturate(double value) noexcept {
    return value < 0.0 ? 0.0 : value > 1.0 ? 1.0 : value;
}

// 가장 높은 1 비트 번호다(HLSL firstbithigh — 0은 −1, 음이 아닌 값만).
int32 FirstBitHigh(int32 value) noexcept {
    int32 bit = -1;
    for (uint32 bits = static_cast<uint32>(value); bits != 0; bits >>= 1) {
        ++bit;
    }

    return bit;
}

int32 MinI(int32 left, int32 right) noexcept {
    return left < right ? left : right;
}

int32 MaxI(int32 left, int32 right) noexcept {
    return left > right ? left : right;
}

Vec4d ClipOf(const Vec3d& local, const Mat4d& localToClip) noexcept {
    return localToClip.TransformVector4(Vec4d(local.x, local.y, local.z, 1.0));
}

} // namespace

OcclusionBox OcclusionBoxCull(const Vec3d& center, const Vec3d& extent,
                              const Mat4d& localToTranslated, const Mat4d& translatedToClip,
                              const Mat4d& viewToClip, bool ortho) noexcept {
    const Mat4d localToClip = localToTranslated * translatedToClip;
    OcclusionBox box;
    if (ortho) {
        // UE BoxCullFrustumOrtho(NaniteHZBCull.ush:414–442): 중심 ± 축마다 |extent·축 clip|.
        const Vec4d centerClip = ClipOf(center, localToClip);
        Vec3d delta;
        for (int axis = 0; axis < 3; ++axis) {
            const Vec4d row = localToClip.Row(axis);
            const double scale = axis == 0 ? extent.x : axis == 1 ? extent.y : extent.z;
            delta.x += math::Abs(scale * row.x);
            delta.y += math::Abs(scale * row.y);
            delta.z += math::Abs(scale * row.z);
        }

        const Vec3d clip(centerClip.x, centerClip.y, centerClip.z);
        box.rectMin = clip - delta;
        box.rectMax = clip + delta;
        box.crossesFarPlane = box.rectMin.z < 0.0;
        box.crossesNearPlane = box.rectMax.z > 1.0;
        box.visible = box.rectMax.z > 0.0 && box.rectMin.z < 1.0;
        return box;
    }

    // UE BoxCullFrustumPerspective(:444–541): 모서리 여덟의 clip 좌표.
    double minW = 1e300;
    double maxW = -1e300;
    box.rectMin = Vec3d(1.0, 1.0, 1.0);
    box.rectMax = Vec3d(-1.0, -1.0, -1.0);
    for (uint32 corner = 0; corner < 8; ++corner) {
        const Vec3d local(center.x + ((corner & 1u) != 0 ? extent.x : -extent.x),
                          center.y + ((corner & 2u) != 0 ? extent.y : -extent.y),
                          center.z + ((corner & 4u) != 0 ? extent.z : -extent.z));
        const Vec4d clip = ClipOf(local, localToClip);
        minW = math::Min(minW, clip.w);
        maxW = math::Max(maxW, clip.w);
        const double x = clip.x / clip.w;
        const double y = clip.y / clip.w;
        box.rectMin.x = math::Min(box.rectMin.x, x);
        box.rectMin.y = math::Min(box.rectMin.y, y);
        box.rectMax.x = math::Max(box.rectMax.x, x);
        box.rectMax.y = math::Max(box.rectMax.y, y);
    }

    const double m22 = viewToClip.At(2, 2);
    const double m32 = viewToClip.At(3, 2);
    const double minZ = maxW * m22 + m32;
    const double maxZ = minW * m22 + m32;
    // 근평면은 z = 1, 원평면은 z = 0이다(reversed-Z).
    box.crossesNearPlane = minW <= maxZ;
    box.crossesFarPlane = 0.0 >= minZ;
    box.visible = maxW > minZ && 0.0 < maxZ;
    if (minW <= 0.0 && maxW > 0.0) {
        box.rectMin = Vec3d(-1.0, -1.0, -1.0);
        box.rectMax = Vec3d(1.0, 1.0, 1.0);
    } else {
        box.rectMin.z = minZ / maxW;
        box.rectMax.z = maxZ / minW;
    }

    return box;
}

uint32 OcclusionMipLevelForRect(IntVec2 texelMin, IntVec2 texelMax,
                                int32 footprintPixels) noexcept {
    // UE MipLevelForRect(NaniteHZBCull.ush:40–74).
    const int32 maxPixelOffset = footprintPixels - 1;
    const int32 mipOffset = FirstBitHigh(footprintPixels) - 1;
    const int32 levelX = FirstBitHigh(texelMax.x - texelMin.x);
    const int32 levelY = FirstBitHigh(texelMax.y - texelMin.y);
    int32 level = MaxI(MaxI(levelX, levelY) - mipOffset, 0);
    const bool beyond = (texelMax.x >> level) - (texelMin.x >> level) > maxPixelOffset ||
                        (texelMax.y >> level) - (texelMin.y >> level) > maxPixelOffset;
    level += beyond ? 1 : 0;
    return static_cast<uint32>(level);
}

OcclusionScreenRect OcclusionScreenRectFor(const OcclusionBox& box, IntVec2 viewSize,
                                           uint32 mipCount) noexcept {
    // UE GetScreenRect(:76–108) — view 상대 사각형(Rocks HZB 원점 = view 사각형 시작점).
    OcclusionScreenRect rect;
    rect.depth = OcclusionRoundUpF16(static_cast<float>(box.rectMax.z));
    const double uvMinX = Saturate(box.rectMin.x * 0.5 + 0.5);
    const double uvMinY = Saturate(box.rectMax.y * -0.5 + 0.5);
    const double uvMaxX = Saturate(box.rectMax.x * 0.5 + 0.5);
    const double uvMaxY = Saturate(box.rectMin.y * -0.5 + 0.5);
    rect.pixelMin = IntVec2(static_cast<int32>(uvMinX * viewSize.x + 0.5),
                            static_cast<int32>(uvMinY * viewSize.y + 0.5));
    rect.pixelMax = IntVec2(static_cast<int32>(uvMaxX * viewSize.x - 0.5),
                            static_cast<int32>(uvMaxY * viewSize.y - 0.5));
    rect.pixelMin = IntVec2(MaxI(rect.pixelMin.x, 0), MaxI(rect.pixelMin.y, 0));
    rect.pixelMax =
        IntVec2(MinI(rect.pixelMax.x, viewSize.x - 1), MinI(rect.pixelMax.y, viewSize.y - 1));
    rect.overlapsPixelCenter =
        rect.pixelMax.x >= rect.pixelMin.x && rect.pixelMax.y >= rect.pixelMin.y;
    // HZB mip 0은 반 해상도다.
    rect.texelMin = IntVec2(rect.pixelMin.x >> 1, rect.pixelMin.y >> 1);
    rect.texelMax = IntVec2(MaxI(rect.pixelMin.x, rect.pixelMax.x) >> 1,
                            MaxI(rect.pixelMin.y, rect.pixelMax.y) >> 1);
    uint32 level = OcclusionMipLevelForRect(rect.texelMin, rect.texelMax, OcclusionFootprintPixels);
    level = mipCount == 0 ? 0 : level > mipCount - 1 ? mipCount - 1 : level;
    rect.level = level;
    rect.texelMin = IntVec2(rect.texelMin.x >> level, rect.texelMin.y >> level);
    rect.texelMax = IntVec2(rect.texelMax.x >> level, rect.texelMax.y >> level);
    return rect;
}

float OcclusionMinHzbDepth(const OcclusionScreenRect& rect,
                           const OcclusionHzbSource& hzb) noexcept {
    // UE GetMinDepthFromHZB 4×4(:128–152 — 표본 texel은 min(시작 + i, 끝)), mip 크기로 clamp.
    const IntVec2 size = hzb.MipSize(rect.level);
    // 표본 값만으로 최솟값이다(시작값을 두지 않는다 — UE min3 사슬).
    float minimum = 0.0f;
    bool first = true;
    for (int32 j = 0; j < OcclusionFootprintPixels; ++j) {
        const int32 y = MinI(MinI(rect.texelMin.y + j, rect.texelMax.y), size.y - 1);
        for (int32 i = 0; i < OcclusionFootprintPixels; ++i) {
            const int32 x = MinI(MinI(rect.texelMin.x + i, rect.texelMax.x), size.x - 1);
            const float depth = hzb.Depth(rect.level, MaxI(x, 0), MaxI(y, 0));
            minimum = first || depth < minimum ? depth : minimum;
            first = false;
        }
    }

    return minimum;
}

bool IsVisibleOcclusion(const OcclusionBox& box, IntVec2 viewSize,
                        const OcclusionHzbSource& hzb) noexcept {
    // UE는 상자가 근·원평면 사이에 있고 근평면을 걸치지 않을 때만 HZB를 본다(PrevCull.bIsVisible
    // && !PrevCull.bCrossesNearPlane — BuildInstanceDrawCommands.usf:208).
    if (box.crossesNearPlane || !box.visible) {
        return true;
    }

    const OcclusionScreenRect rect = OcclusionScreenRectFor(box, viewSize, hzb.MipCount());
    if (!rect.overlapsPixelCenter) {
        return true;
    }

    return rect.depth >= OcclusionMinHzbDepth(rect, hzb);
}

float OcclusionRoundUpF16(float value) noexcept {
    Float16 half = Float16::FromFloat(value);
    if (half.ToFloat() < value) {
        half = Float16::FromBits(static_cast<uint16>(half.bits + 1));
    }

    return half.ToFloat();
}

} // namespace rocks::render
