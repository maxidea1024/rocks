#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <GraphicsTypes/ChannelSwizzle.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderData/RenderIds.h>

// rect light source texture atlas의 CPU 배치다(Docs/Design/Renderer 32.14.5절 RS9e2c — UE 5.8
// RectLightTextureManager.cpp GetSourceResolution·AlignSlotResolution·GetSlotMaxMIPLevel·ToMIP·
// GetAtlasSlot, CreateRectLightAtlasTexture). 렌더러가 광원 표에서 슬롯을 모아 배치를 정하고(결정적
// — 같은 슬롯 목록이면 같은 배치), GPU 몫은 그 배치대로 원 텍스처를 mip 0에 그리고 mip마다 2×2 상자
// 평균을 그린다. 광원 데이터 칸 8·5.w(UV offset·scale, 최대 mip)는 RectLightAtlasSlotUv가 낸다.
//
// 사용 예:
//   Array<RectLightAtlasSource> sources(allocator);   // 광원마다 AddRectLightAtlasSource
//   RectLightAtlasLayout layout(allocator);
//   if (BuildRectLightAtlasLayout(sources.View(), RectLightAtlasMaxResolution, layout)) { ... }
namespace rocks::render {

// atlas 한 변 상한(UE r.RectLightAtlas.MaxResolution 4096), 가로세로 비 상한(UE
// r.RectLightAtlas.MaxTextureRatio 2), 형식(UE PF_FloatR11G11B10 — r.RectLightAtlas.Format 0), 무효
// 최대 mip(UE GetRectLightAtlasInvalidMIPLevel 32 — 셰이더는 이 값 이상이면 texture 없음)이다.
inline constexpr uint32 RectLightAtlasMaxResolution = 4096;
inline constexpr uint32 RectLightAtlasMaxTextureRatio = 2;
inline constexpr graphics::PixelFormat RectLightAtlasFormat = graphics::PixelFormat::RG11B10Ufloat;
inline constexpr float RectLightAtlasInvalidMip = 32.0f;
// 광원 행에 슬롯이 없다는 표지다.
inline constexpr uint32 RectLightAtlasNoSlot = NumericLimits<uint32>::Max();
// atlas mip 수 상한(log2(RectLightAtlasMaxResolution) + 1)이다.
inline constexpr uint32 RectLightAtlasMaxMipCount = 13;

// 슬롯 하나의 원천이다: 원 텍스처 handle·논리 크기·GPU mip 수·쿠킹 swizzle·UV 배율 xy·offset xy(UE
// SourceTextureScale·Offset). 같은 (texture, scaleOffset)은 슬롯 하나를 나눈다.
struct RectLightAtlasSource {
    RenderTextureRef texture;
    uint32 width = 0;
    uint32 height = 0;
    uint32 mips = 0;
    graphics::ChannelSwizzle swizzle;
    float scaleOffset[4] = {1.0f, 1.0f, 0.0f, 0.0f};
    // 텍스처 내용의 번호다(RenderLightDesc::rectSourceTextureRevision). 슬롯을 나누는 기준은
    // 아니고, 달라지면 배치가 달라진 것으로 보아 atlas를 다시 채운다.
    uint64 contentRevision = 0;
};

// 배치된 슬롯이다: 원천, atlas 안 원점·크기(px — mip 0), 최대 mip이다.
struct RectLightAtlasSlot {
    RectLightAtlasSource source;
    IntVec2 origin;
    IntVec2 size;
    uint32 maxMip = 0;
};

// 배치 결과다: atlas 한 변(0이면 슬롯 없음), mip 수(log2(한 변)), 원 텍스처 mip bias(넘치면 하나씩
// 올려 모든 슬롯을 ½로 — UE SourceTextureMIPBias), 슬롯(원천 목록 순)이다.
struct RectLightAtlasLayout {
    explicit RectLightAtlasLayout(Allocator& allocator) noexcept : slots(allocator) {
    }

    uint32 resolution = 0;
    uint32 mipCount = 0;
    uint32 mipBias = 0;
    Array<RectLightAtlasSlot> slots;
};

// 원천의 슬롯 해상도다(UE GetSourceResolution: 원 크기 × 배율을 정수로 내리고(1 하한), 비가 2를
// 넘으면 짧은 쪽을 늘린다) — mip bias 전 값이다.
ROCKS_RENDERER_API IntVec2
RectLightAtlasSourceResolution(const RectLightAtlasSource& source) noexcept;

// 슬롯 최대 mip(UE GetSlotMaxMIPLevel — floor(log2(min)) − 1, 0 하한)과 그 mip 배수로 올린 크기(UE
// AlignSlotResolution)다.
ROCKS_RENDERER_API uint32 RectLightAtlasSlotMaxMip(IntVec2 size) noexcept;
ROCKS_RENDERER_API IntVec2 RectLightAtlasAlignSlot(IntVec2 size) noexcept;

// 같은 (texture, scaleOffset)이 없으면 sources에 더하고 그 번호를 낸다(있으면 그 번호). 오류:
// 메모리.
ROCKS_RENDERER_API Result<uint32>
AddRectLightAtlasSource(Array<RectLightAtlasSource>& sources,
                        const RectLightAtlasSource& source) noexcept;

// 배치한다: 슬롯 크기 = 정렬(ToMIP(원천 해상도, mip bias)), 높이 내림차순(같으면 원천 순) shelf로
// 한 변 2의 거듭제곱 정사각에 넣고, 가장 작은 한 변부터 maxResolution까지 키워 보고 안 들어가면 mip
// bias를 올린다. 원천이 없으면 resolution 0. 실패(메모리·mip bias 상한)면 false다.
ROCKS_RENDERER_API bool BuildRectLightAtlasLayout(Span<const RectLightAtlasSource> sources,
                                                  uint32 maxResolution,
                                                  RectLightAtlasLayout& out) noexcept;

// 슬롯의 광원 데이터 값이다(UE GetAtlasSlot — UV offset = 원점 ÷ 한 변, UV scale = 크기 ÷ 한 변,
// 최대 mip).
struct RectLightAtlasSlotUv {
    float uvOffset[2] = {};
    float uvScale[2] = {};
    float maxMip = RectLightAtlasInvalidMip;
};

ROCKS_RENDERER_API RectLightAtlasSlotUv RectLightAtlasSlotUvOf(const RectLightAtlasLayout& layout,
                                                               uint32 slot) noexcept;

// 두 배치가 GPU 내용이 같은가다(한 변·mip bias·슬롯마다 원천과 자리).
ROCKS_RENDERER_API bool SameRectLightAtlasLayout(const RectLightAtlasLayout& a,
                                                 const RectLightAtlasLayout& b) noexcept;

} // namespace rocks::render
