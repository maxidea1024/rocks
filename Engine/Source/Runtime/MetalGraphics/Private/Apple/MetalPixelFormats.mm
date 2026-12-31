#include "MetalPixelFormats.h"

#include <Base/Compiler.h>

namespace rocks::graphics::metal {

namespace {

using PF = PixelFormat;
using Caps = PixelFormatCaps;

// Metal feature set 표의 능력 묶음이다(Apple7 열). Filter는 선형 필터·gather, Write는 셰이더 쓰기,
// Color는 렌더 타깃, Blend는 블렌드다. MSAA·Resolve는 표본 수 질의가 정한다.
constexpr Caps Texture = Caps::Sampled | Caps::Mipmaps | Caps::TextureCube | Caps::Texture3D;
constexpr Caps Filter = Caps::Filterable | Caps::Gather;
constexpr Caps Write = Caps::StorageRead | Caps::StorageWrite;
constexpr Caps Color = Caps::RenderTarget;
constexpr Caps Blend = Caps::Blendable;
constexpr Caps TexelRead = Caps::TexelBufferRead;
constexpr Caps TexelWrite = Caps::TexelBufferWrite;

// "All"(필터·쓰기·색·블렌드)이고 texture buffer로 읽고 쓰는 정규화·float 색 형식이다.
constexpr Caps AllColor = Texture | Filter | Write | Color | Blend | TexelRead | TexelWrite;
// sRGB 형식이다(쓰기·texture buffer 없음).
constexpr Caps SrgbColor = Texture | Filter | Color | Blend;
// 정수 색 형식이다(쓰기·색, 필터·블렌드 없음).
constexpr Caps IntegerColor = Texture | Write | Color | TexelRead | TexelWrite;
// 32비트 float 색 형식이다(필터는 장치 질의 — supports32BitFloatFiltering).
constexpr Caps FloatColor32 = Texture | Write | Color | Blend | TexelRead | TexelWrite;
// 블록 압축 형식이다(필터만). 3D는 형식과 장치에 따라 더한다.
constexpr Caps Compressed = Caps::Sampled | Caps::Mipmaps | Caps::TextureCube | Filter;
// 깊이 형식이다(샘플·비교 필터·깊이 attachment, 3D 없음).
constexpr Caps DepthTarget =
    Caps::Sampled | Caps::Mipmaps | Caps::TextureCube | Caps::Filterable | Caps::DepthStencil;

} // namespace

MTLPixelFormat PixelFormatOf(PixelFormat format) noexcept {
    switch (format) {
    case PF::R8Unorm:
        return MTLPixelFormatR8Unorm;
    case PF::R8UnormSrgb:
        return MTLPixelFormatR8Unorm_sRGB;
    case PF::R8Uint:
        return MTLPixelFormatR8Uint;
    case PF::R8Sint:
        return MTLPixelFormatR8Sint;
    case PF::A8Unorm:
        return MTLPixelFormatA8Unorm;
    case PF::RG8Unorm:
        return MTLPixelFormatRG8Unorm;
    case PF::RG8UnormSrgb:
        return MTLPixelFormatRG8Unorm_sRGB;
    case PF::RG8Snorm:
        return MTLPixelFormatRG8Snorm;
    case PF::RG8Uint:
        return MTLPixelFormatRG8Uint;
    case PF::RGBA8Unorm:
        return MTLPixelFormatRGBA8Unorm;
    case PF::RGBA8UnormSrgb:
        return MTLPixelFormatRGBA8Unorm_sRGB;
    case PF::RGBA8Snorm:
        return MTLPixelFormatRGBA8Snorm;
    case PF::RGBA8Uint:
        return MTLPixelFormatRGBA8Uint;
    case PF::BGRA8Unorm:
        return MTLPixelFormatBGRA8Unorm;
    case PF::BGRA8UnormSrgb:
        return MTLPixelFormatBGRA8Unorm_sRGB;
    case PF::R16Unorm:
        return MTLPixelFormatR16Unorm;
    case PF::R16Uint:
        return MTLPixelFormatR16Uint;
    case PF::R16Sint:
        return MTLPixelFormatR16Sint;
    case PF::R16Float:
        return MTLPixelFormatR16Float;
    case PF::RG16Unorm:
        return MTLPixelFormatRG16Unorm;
    case PF::RG16Snorm:
        return MTLPixelFormatRG16Snorm;
    case PF::RG16Uint:
        return MTLPixelFormatRG16Uint;
    case PF::RG16Sint:
        return MTLPixelFormatRG16Sint;
    case PF::RG16Float:
        return MTLPixelFormatRG16Float;
    case PF::RGBA16Unorm:
        return MTLPixelFormatRGBA16Unorm;
    case PF::RGBA16Snorm:
        return MTLPixelFormatRGBA16Snorm;
    case PF::RGBA16Uint:
        return MTLPixelFormatRGBA16Uint;
    case PF::RGBA16Sint:
        return MTLPixelFormatRGBA16Sint;
    case PF::RGBA16Float:
        return MTLPixelFormatRGBA16Float;
    case PF::R32Uint:
        return MTLPixelFormatR32Uint;
    case PF::R32Sint:
        return MTLPixelFormatR32Sint;
    case PF::R32Float:
        return MTLPixelFormatR32Float;
    case PF::RG32Uint:
        return MTLPixelFormatRG32Uint;
    case PF::RG32Float:
        return MTLPixelFormatRG32Float;
    case PF::RGBA32Uint:
        return MTLPixelFormatRGBA32Uint;
    case PF::RGBA32Float:
        return MTLPixelFormatRGBA32Float;
    case PF::RGB10A2Unorm:
        return MTLPixelFormatRGB10A2Unorm;
    case PF::RG11B10Ufloat:
        return MTLPixelFormatRG11B10Float;
    case PF::RGB9E5Ufloat:
        return MTLPixelFormatRGB9E5Float;
    case PF::D16Unorm:
        return MTLPixelFormatDepth16Unorm;
    case PF::D32Float:
        return MTLPixelFormatDepth32Float;
    case PF::D24UnormS8Uint:
#if ROCKS_PLATFORM_MAC
        return MTLPixelFormatDepth24Unorm_Stencil8;
#else
        // iOS GPU에는 D24S8이 없다(장치 능력이 None이라 이 형식으로 만들지 않는다).
        return MTLPixelFormatInvalid;
#endif
    case PF::D32FloatS8Uint:
        return MTLPixelFormatDepth32Float_Stencil8;
    case PF::BC1Unorm:
        return MTLPixelFormatBC1_RGBA;
    case PF::BC1UnormSrgb:
        return MTLPixelFormatBC1_RGBA_sRGB;
    case PF::BC2Unorm:
        return MTLPixelFormatBC2_RGBA;
    case PF::BC2UnormSrgb:
        return MTLPixelFormatBC2_RGBA_sRGB;
    case PF::BC3Unorm:
        return MTLPixelFormatBC3_RGBA;
    case PF::BC3UnormSrgb:
        return MTLPixelFormatBC3_RGBA_sRGB;
    case PF::BC4Unorm:
        return MTLPixelFormatBC4_RUnorm;
    case PF::BC5Unorm:
        return MTLPixelFormatBC5_RGUnorm;
    case PF::BC6HUfloat:
        return MTLPixelFormatBC6H_RGBUfloat;
    case PF::BC7Unorm:
        return MTLPixelFormatBC7_RGBAUnorm;
    case PF::BC7UnormSrgb:
        return MTLPixelFormatBC7_RGBAUnorm_sRGB;
    case PF::ETC2RGB8Unorm:
        return MTLPixelFormatETC2_RGB8;
    case PF::ETC2RGB8UnormSrgb:
        return MTLPixelFormatETC2_RGB8_sRGB;
    case PF::ETC2RGBA8Unorm:
        return MTLPixelFormatEAC_RGBA8;
    case PF::ETC2RGBA8UnormSrgb:
        return MTLPixelFormatEAC_RGBA8_sRGB;
    case PF::EACR11Unorm:
        return MTLPixelFormatEAC_R11Unorm;
    case PF::EACRG11Unorm:
        return MTLPixelFormatEAC_RG11Unorm;
    case PF::ASTC4x4Unorm:
        return MTLPixelFormatASTC_4x4_LDR;
    case PF::ASTC4x4UnormSrgb:
        return MTLPixelFormatASTC_4x4_sRGB;
    case PF::ASTC4x4Hdr:
        return MTLPixelFormatASTC_4x4_HDR;
    case PF::ASTC6x6Unorm:
        return MTLPixelFormatASTC_6x6_LDR;
    case PF::ASTC6x6UnormSrgb:
        return MTLPixelFormatASTC_6x6_sRGB;
    case PF::ASTC6x6Hdr:
        return MTLPixelFormatASTC_6x6_HDR;
    case PF::ASTC8x8Unorm:
        return MTLPixelFormatASTC_8x8_LDR;
    case PF::ASTC8x8UnormSrgb:
        return MTLPixelFormatASTC_8x8_sRGB;
    case PF::ASTC8x8Hdr:
        return MTLPixelFormatASTC_8x8_HDR;
    case PF::ASTC10x10Unorm:
        return MTLPixelFormatASTC_10x10_LDR;
    case PF::ASTC10x10UnormSrgb:
        return MTLPixelFormatASTC_10x10_sRGB;
    case PF::ASTC10x10Hdr:
        return MTLPixelFormatASTC_10x10_HDR;
    case PF::ASTC12x12Unorm:
        return MTLPixelFormatASTC_12x12_LDR;
    case PF::ASTC12x12UnormSrgb:
        return MTLPixelFormatASTC_12x12_sRGB;
    case PF::ASTC12x12Hdr:
        return MTLPixelFormatASTC_12x12_HDR;
    default:
        // RGB8·RGB32(3성분 texel 없음), R64Uint, 16비트 packed(Apple 전용 B5G6R5 비트 배치가
        // 다르다), D24Unorm, 비디오(NV12·P010 — 2-plane 텍스처가 없다)다.
        return MTLPixelFormatInvalid;
    }
}

MTLPixelFormat ViewPixelFormat(PixelFormat texture, uint32 plane, PixelFormat viewFormat) noexcept {
    const PixelFormatInfo& info = GetPixelFormatInfo(texture);
    if (info.kind == PixelFormatKind::DepthStencil) {
        if (plane == 0) {
            return PixelFormatOf(texture);
        }

#if ROCKS_PLATFORM_MAC
        return texture == PF::D32FloatS8Uint ? MTLPixelFormatX32_Stencil8
                                             : MTLPixelFormatX24_Stencil8;
#else
        return texture == PF::D32FloatS8Uint ? MTLPixelFormatX32_Stencil8 : MTLPixelFormatInvalid;
#endif
    }

    if (info.planeCount > 1) {
        return MTLPixelFormatInvalid;
    }

    return PixelFormatOf(viewFormat);
}

PixelFormatCaps QueryFormatCaps(id<MTLDevice> device, PixelFormat format) noexcept {
    if (PixelFormatOf(format) == MTLPixelFormatInvalid) {
        return Caps::None;
    }

    const bool floatFilter = [device supports32BitFloatFiltering];
    const Caps float32 = floatFilter ? FloatColor32 | Filter : FloatColor32;
    switch (format) {
    case PF::R8Unorm:
    case PF::RG8Unorm:
    case PF::RG8Snorm:
    case PF::RGBA8Unorm:
    case PF::RGBA8Snorm:
    case PF::R16Unorm:
    case PF::R16Float:
    case PF::RG16Unorm:
    case PF::RG16Snorm:
    case PF::RG16Float:
    case PF::RGBA16Unorm:
    case PF::RGBA16Snorm:
    case PF::RGBA16Float:
    case PF::RGB10A2Unorm:
    case PF::RG11B10Ufloat:
        return AllColor;
    case PF::BGRA8Unorm:
        // BGRA8은 texture buffer 쓰기가 없다(읽기만).
        return Texture | Filter | Write | Color | Blend | TexelRead;
    case PF::R8UnormSrgb:
    case PF::RG8UnormSrgb:
    case PF::RGBA8UnormSrgb:
    case PF::BGRA8UnormSrgb:
        return SrgbColor;
    case PF::A8Unorm:
        return Texture | Filter;
    case PF::RGB9E5Ufloat:
        return Texture | Filter | Color | Blend;
    case PF::R8Uint:
    case PF::R8Sint:
    case PF::RG8Uint:
    case PF::RGBA8Uint:
    case PF::R16Uint:
    case PF::R16Sint:
    case PF::RG16Uint:
    case PF::RG16Sint:
    case PF::RGBA16Uint:
    case PF::RGBA16Sint:
    case PF::RG32Uint:
    case PF::RGBA32Uint:
        return IntegerColor;
    case PF::R32Uint:
    case PF::R32Sint:
        return IntegerColor | Caps::StorageAtomic | Caps::TexelBufferAtomic;
    case PF::R32Float:
    case PF::RG32Float:
    case PF::RGBA32Float:
        return float32;
    case PF::D16Unorm:
    case PF::D32Float:
    case PF::D32FloatS8Uint:
        return DepthTarget;
    case PF::D24UnormS8Uint:
#if ROCKS_PLATFORM_MAC
        return [device isDepth24Stencil8PixelFormatSupported] ? DepthTarget : Caps::None;
#else
        return Caps::None;
#endif
    case PF::ASTC4x4Hdr:
    case PF::ASTC6x6Hdr:
    case PF::ASTC8x8Hdr:
    case PF::ASTC10x10Hdr:
    case PF::ASTC12x12Hdr:
        return [device supportsFamily:MTLGPUFamilyApple6] ? Compressed | Caps::Texture3D
                                                          : Caps::None;
    default:
        break;
    }

    const PixelFormatInfo& info = GetPixelFormatInfo(format);
    if (info.kind == PixelFormatKind::Compressed) {
        // BC는 supportsBCTextureCompression, ETC2·EAC·ASTC는 Apple GPU family다.
        const bool supported = info.compression == PixelCompression::BC
                                   ? [device supportsBCTextureCompression]
                                   : [device supportsFamily:MTLGPUFamilyApple2];
        if (!supported) {
            return Caps::None;
        }

        // Metal feature set 표의 "Compressed volume texture formats"다. ETC2·EAC는 3D가 없다.
        const bool volume = info.compression != PixelCompression::ETC2 &&
                            ([device supportsFamily:MTLGPUFamilyApple3] ||
                             [device supportsFamily:MTLGPUFamilyMac2]);
        return volume ? Compressed | Caps::Texture3D : Compressed;
    }

    return Caps::None;
}

uint32 QuerySampleCounts(id<MTLDevice> device, PixelFormat format, PixelFormatCaps caps) noexcept {
    if (!HasPixelFormatCaps(caps, Caps::RenderTarget) &&
        !HasPixelFormatCaps(caps, Caps::DepthStencil)) {
        return 0;
    }

    uint32 counts = SampleCountBit(1);
    // 128비트 정수 형식은 MSAA가 없다(Metal feature set 표의 RGBA32Uint·Sint).
    if (format == PF::RGBA32Uint) {
        return counts;
    }

    for (uint32 samples = 2; samples <= 8; samples *= 2) {
        if ([device supportsTextureSampleCount:samples]) {
            counts |= SampleCountBit(samples);
        }
    }

    return counts;
}

} // namespace rocks::graphics::metal
