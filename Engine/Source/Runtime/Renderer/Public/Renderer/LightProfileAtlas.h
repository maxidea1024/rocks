#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderData/RenderIds.h>

// 광원 profile atlas 배치다(Docs/Design/Renderer 32.14.6절 RS9e3 — UE IESTextureManager AddTexture·
// GetAtlasSlot, Rocks는 LTC 표와 한 배열). slice 0은 rect light LTC 표(RectLightLtc.h 배치 —
// 왼쪽 위 64 × 128)이고 slice 1부터 IES profile, 그 뒤가 광원 함수 slot(32.14.7절 RS9e4 —
// LightFunctionAtlas.h, 매 프레임 그린다)이다. 같은 profile texture는 slice 하나를 나눠 쓰고
// slice 번호는 처음 넣은 순서다(광원 행 순 — 결정적).
//
// 사용 예(프레임마다 광원 행을 돌며):
//   render::LightProfileAtlasLayout layout(allocator);
//   auto slice = render::AddLightProfileAtlasSource(layout, {desc.iesTexture,
//   desc.iesTextureMips});
//   // slice.Value() == LightProfileAtlasNoSlice면 넘쳐서 IES 없이 그린다
namespace rocks::render {

// atlas 형식(RGBA16Float — LTC 표 형식, IES는 .r에 UE R16F와 같은 half)·한 변(UE
// r.IESAtlas.Resolution 256 — 128 이상 2의 거듭제곱이라 LTC UV 배율이 정확하다)·IES slice 상한(UE
// r.IESAtlas.MaxProfileCount 32)이다.
inline constexpr graphics::PixelFormat LightProfileAtlasFormat = graphics::PixelFormat::RGBA16Float;
inline constexpr uint32 LightProfileAtlasResolution = 256;
inline constexpr uint32 LightProfileAtlasMaxProfiles = 32;
// LTC 표 slice와 첫 IES slice다.
inline constexpr uint32 LightProfileAtlasLtcSlice = 0;
inline constexpr uint32 LightProfileAtlasFirstProfileSlice = 1;
// slice가 없다는 표지다(넘침 — 광원 칸 7.z는 −1).
inline constexpr uint32 LightProfileAtlasNoSlice = NumericLimits<uint32>::Max();

// IES profile 원천이다(TextureLightProfile handle과 GPU mip 수).
struct LightProfileAtlasSource {
    RenderTextureRef texture;
    uint32 mips = 0;

    bool operator==(const LightProfileAtlasSource&) const noexcept = default;
};

// atlas 배치다. sources[i]는 slice LightProfileAtlasFirstProfileSlice + i다.
struct LightProfileAtlasLayout {
    explicit LightProfileAtlasLayout(Allocator& allocator) noexcept : sources(allocator) {
    }

    // 한 변(px)이다. 0이면 아직 만들지 않은 배치다.
    uint32 resolution = 0;
    Array<LightProfileAtlasSource> sources;
    // 광원 함수 slot 수(32.14.7절 RS9e4 — IES 뒤 slice)다.
    uint32 lightFunctions = 0;

    // 첫 광원 함수 slice다.
    uint32 FirstLightFunctionSlice() const noexcept {
        return LightProfileAtlasFirstProfileSlice + static_cast<uint32>(sources.Size());
    }

    // 배열 층 수(LTC slice + IES + 광원 함수)다.
    uint32 SliceCount() const noexcept {
        return FirstLightFunctionSlice() + lightFunctions;
    }
};

// source의 slice를 돌려준다(같은 texture면 이미 있는 slice, 아니면 끝에 넣음). maxProfiles를 넘으면
// LightProfileAtlasNoSlice다. null texture는 InvalidArgument, 할당 실패는 OutOfMemory다.
ROCKS_RENDERER_API Result<uint32>
AddLightProfileAtlasSource(LightProfileAtlasLayout& layout, const LightProfileAtlasSource& source,
                           uint32 maxProfiles = LightProfileAtlasMaxProfiles) noexcept;

// atlas slice 하나의 byte 수(한 변² × RGBA16Float 8 byte)다.
ROCKS_RENDERER_API usize LightProfileAtlasSliceBytes(uint32 resolution) noexcept;

// slice 0(LTC 표)의 texel을 out에 쓴다: texel (x, y)는 표(BuildLtcTableTexels 결과 ltc — 64 ×
// 128)의 (min(x, 63), min(y, 127))이다(GPU 채우기 LTC 모드와 같다 — 표 밖이 끝 texel이라 bilinear가
// 표 밖 값을 섞지 않는다). 오류: ltc·out 크기가 다르거나 한 변이 표보다 작으면 InvalidArgument.
ROCKS_RENDERER_API Result<void>
BuildLightProfileAtlasLtcSlice(Span<const uint8> ltc, uint32 resolution, Span<uint8> out) noexcept;

// IES 없이 1을 주는 slice texel((1, 0, 0, 0) half)을 out에 쓴다(채우기 셰이더가 없을 때 IES slice
// 자리 — 32.14.6절). 오류: out 크기가 slice byte가 아니면 InvalidArgument.
ROCKS_RENDERER_API Result<void> BuildLightProfileAtlasUnitSlice(uint32 resolution,
                                                                Span<uint8> out) noexcept;

// 두 배치가 같은 텍스처를 낳는가다(한 변·원천 순서·광원 함수 slot 수가 같음 — 광원 함수 머티리얼은
// 매 프레임 그리므로 보지 않는다).
ROCKS_RENDERER_API bool SameLightProfileAtlasLayout(const LightProfileAtlasLayout& left,
                                                    const LightProfileAtlasLayout& right) noexcept;

} // namespace rocks::render
