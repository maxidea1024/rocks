#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>

// HZB occlusion 판정의 CPU 참조다(Docs/Design/Renderer 27.3절 — UE Nanite/NaniteHZBCull.ush
// BoxCullFrustum·GetScreenRect·MipLevelForRect·IsVisibleHZB, InstanceCulling/
// BuildInstanceDrawCommands.usf:200–230). GPU 판정 셰이더(Scene/InstanceOcclusionCull.rsf)가 같은
// 식이고 self-test가 읽어 온 HZB로 두 결과를 비교한다. 깊이는 reversed-Z(가까움 1)이고 HZB는
// furthest(min) 피라미드로 원점이 view 사각형 시작점이다(22.9.1절) — 판정 사각형은 view 상대
// (0, 0, renderSize)다.
//
// 사용 예(인스턴스 하나):
//   const render::OcclusionBox box = render::OcclusionBoxCull(center, extent, localToTranslated,
//                                                             translatedToClip, viewToClip, ortho);
//   const bool visible = render::IsVisibleOcclusion(box, renderSize, hzb);
namespace rocks::render {

// HZB 판정 사각형의 발자국(UE DesiredFootprintPixels 4 — 4×4 표본)이다.
inline constexpr int32 OcclusionFootprintPixels = 4;

// 상자 투영 결과다(UE FFrustumCullData — clip 공간 사각형, z는 device 깊이).
struct OcclusionBox {
    Vec3d rectMin;
    Vec3d rectMax;
    bool crossesNearPlane = false;
    bool crossesFarPlane = false;
    // 근·원평면 사이에 있는가(화면 옆은 보지 않는다 — V1이 했다)다.
    bool visible = false;
};

// HZB 판정 사각형이다(UE FScreenRect — 픽셀은 포함 범위, HZB texel은 선택 mip 좌표).
struct OcclusionScreenRect {
    IntVec2 pixelMin;
    IntVec2 pixelMax;
    bool overlapsPixelCenter = false;
    IntVec2 texelMin;
    IntVec2 texelMax;
    uint32 level = 0;
    // 상자의 가장 가까운 device 깊이(RoundUpF16 뒤)다.
    float depth = 0.0f;
};

// HZB furthest 피라미드 읽기다(mip 크기·값 — 좌표는 mip 크기 안).
class OcclusionHzbSource {
public:
    virtual ~OcclusionHzbSource() = default;
    virtual uint32 MipCount() const noexcept = 0;
    virtual IntVec2 MipSize(uint32 mip) const noexcept = 0;
    virtual float Depth(uint32 mip, int32 x, int32 y) const noexcept = 0;
};

// local bounds(center, extent) 상자를 local → translated world, translated world → clip으로
// 투영한다(UE BoxCullFrustumPerspective·BoxCullFrustumOrtho, 행 벡터 p·M). viewToClip은 원근의
// M22·M32를 준다(직교는 쓰지 않는다).
ROCKS_RENDERER_API OcclusionBox OcclusionBoxCull(const Vec3d& center, const Vec3d& extent,
                                                 const Mat4d& localToTranslated,
                                                 const Mat4d& translatedToClip,
                                                 const Mat4d& viewToClip, bool ortho) noexcept;

// 포함 범위 texel 사각형을 발자국 픽셀로 덮는 가장 낮은 mip이다(UE MipLevelForRect).
ROCKS_RENDERER_API uint32 OcclusionMipLevelForRect(IntVec2 texelMin, IntVec2 texelMax,
                                                   int32 footprintPixels) noexcept;

// clip 사각형을 view 상대 (0, 0, viewSize) 픽셀과 HZB texel 사각형으로 바꾼다(UE GetScreenRect —
// 픽셀 중심 덮음, HZB mip 0은 반 해상도). mip은 mipCount − 1로 자른다. depth는
// RoundUpF16(rectMax.z)다.
ROCKS_RENDERER_API OcclusionScreenRect OcclusionScreenRectFor(const OcclusionBox& box,
                                                              IntVec2 viewSize,
                                                              uint32 mipCount) noexcept;

// 사각형의 4×4 HZB 최솟값(UE GetMinDepthFromHZB의 표본 texel — mip 크기로 clamp)이다.
ROCKS_RENDERER_API float OcclusionMinHzbDepth(const OcclusionScreenRect& rect,
                                              const OcclusionHzbSource& hzb) noexcept;

// 인스턴스가 보이는가(27.3절): 근평면을 걸치거나 근·원평면 밖이거나(UE는 이때 HZB를 보지 않는다)
// 사각형이 픽셀 중심을 덮지 않으면(직전 화면 밖·작은 상자 — Rocks 편차) 보임, 아니면 rect.depth ≥
// 4×4 최솟값이다.
ROCKS_RENDERER_API bool IsVisibleOcclusion(const OcclusionBox& box, IntVec2 viewSize,
                                           const OcclusionHzbSource& hzb) noexcept;

// value 이상의 가장 작은 fp16 값이다(음이 아닌 값 — BuildHzb.rsf RoundUpF16).
ROCKS_RENDERER_API float OcclusionRoundUpF16(float value) noexcept;

} // namespace rocks::render
