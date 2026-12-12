#include "MetalCommon.h"

namespace rocks::graphics::metal {

MTLVertexFormat AttributeFormat(VertexFormat format) noexcept {
    switch (format) {
    case VertexFormat::Float1:
        return MTLVertexFormatFloat;
    case VertexFormat::Float2:
        return MTLVertexFormatFloat2;
    case VertexFormat::Float3:
        return MTLVertexFormatFloat3;
    case VertexFormat::Float4:
        return MTLVertexFormatFloat4;
    case VertexFormat::Byte4Snorm:
        return MTLVertexFormatChar4Normalized;
    case VertexFormat::UByte4:
        return MTLVertexFormatUChar4;
    case VertexFormat::UByte4Unorm:
        return MTLVertexFormatUChar4Normalized;
    case VertexFormat::Bgra8Unorm:
        return MTLVertexFormatUChar4Normalized_BGRA;
    case VertexFormat::Short2:
        return MTLVertexFormatShort2;
    case VertexFormat::Short4:
        return MTLVertexFormatShort4;
    case VertexFormat::Short2Snorm:
        return MTLVertexFormatShort2Normalized;
    case VertexFormat::Short4Snorm:
        return MTLVertexFormatShort4Normalized;
    case VertexFormat::Half2:
        return MTLVertexFormatHalf2;
    case VertexFormat::Half4:
        return MTLVertexFormatHalf4;
    case VertexFormat::UShort2:
        return MTLVertexFormatUShort2;
    case VertexFormat::UShort4:
        return MTLVertexFormatUShort4;
    case VertexFormat::UShort2Unorm:
        return MTLVertexFormatUShort2Normalized;
    case VertexFormat::UShort4Unorm:
        return MTLVertexFormatUShort4Normalized;
    case VertexFormat::Rgb10A2Unorm:
        return MTLVertexFormatUInt1010102Normalized;
    case VertexFormat::UInt1:
        return MTLVertexFormatUInt;
    }

    return MTLVertexFormatInvalid;
}

MTLCompareFunction CompareOf(CompareFunction function) noexcept {
    switch (function) {
    case CompareFunction::Never:
        return MTLCompareFunctionNever;
    case CompareFunction::Less:
        return MTLCompareFunctionLess;
    case CompareFunction::Equal:
        return MTLCompareFunctionEqual;
    case CompareFunction::LessEqual:
        return MTLCompareFunctionLessEqual;
    case CompareFunction::Greater:
        return MTLCompareFunctionGreater;
    case CompareFunction::NotEqual:
        return MTLCompareFunctionNotEqual;
    case CompareFunction::GreaterEqual:
        return MTLCompareFunctionGreaterEqual;
    case CompareFunction::Always:
        break;
    }

    return MTLCompareFunctionAlways;
}

MTLStencilOperation StencilOf(StencilOperation operation) noexcept {
    switch (operation) {
    case StencilOperation::Keep:
        return MTLStencilOperationKeep;
    case StencilOperation::Zero:
        return MTLStencilOperationZero;
    case StencilOperation::Replace:
        return MTLStencilOperationReplace;
    case StencilOperation::IncrementSaturate:
        return MTLStencilOperationIncrementClamp;
    case StencilOperation::DecrementSaturate:
        return MTLStencilOperationDecrementClamp;
    case StencilOperation::Invert:
        return MTLStencilOperationInvert;
    case StencilOperation::IncrementWrap:
        return MTLStencilOperationIncrementWrap;
    case StencilOperation::DecrementWrap:
        return MTLStencilOperationDecrementWrap;
    }

    return MTLStencilOperationKeep;
}

MTLBlendFactor BlendOf(BlendFactor factor) noexcept {
    switch (factor) {
    case BlendFactor::Zero:
        return MTLBlendFactorZero;
    case BlendFactor::One:
        return MTLBlendFactorOne;
    case BlendFactor::SourceColor:
        return MTLBlendFactorSourceColor;
    case BlendFactor::InverseSourceColor:
        return MTLBlendFactorOneMinusSourceColor;
    case BlendFactor::SourceAlpha:
        return MTLBlendFactorSourceAlpha;
    case BlendFactor::InverseSourceAlpha:
        return MTLBlendFactorOneMinusSourceAlpha;
    case BlendFactor::DestinationColor:
        return MTLBlendFactorDestinationColor;
    case BlendFactor::InverseDestinationColor:
        return MTLBlendFactorOneMinusDestinationColor;
    case BlendFactor::DestinationAlpha:
        return MTLBlendFactorDestinationAlpha;
    case BlendFactor::InverseDestinationAlpha:
        return MTLBlendFactorOneMinusDestinationAlpha;
    case BlendFactor::SourceAlphaSaturate:
        return MTLBlendFactorSourceAlphaSaturated;
    case BlendFactor::Source1Color:
        return MTLBlendFactorSource1Color;
    case BlendFactor::InverseSource1Color:
        return MTLBlendFactorOneMinusSource1Color;
    case BlendFactor::Source1Alpha:
        return MTLBlendFactorSource1Alpha;
    case BlendFactor::InverseSource1Alpha:
        return MTLBlendFactorOneMinusSource1Alpha;
    }

    return MTLBlendFactorOne;
}

MTLBlendFactor AlphaBlendOf(BlendFactor factor) noexcept {
    switch (factor) {
    case BlendFactor::SourceColor:
        return MTLBlendFactorSourceAlpha;
    case BlendFactor::InverseSourceColor:
        return MTLBlendFactorOneMinusSourceAlpha;
    case BlendFactor::DestinationColor:
        return MTLBlendFactorDestinationAlpha;
    case BlendFactor::InverseDestinationColor:
        return MTLBlendFactorOneMinusDestinationAlpha;
    case BlendFactor::Source1Color:
        return MTLBlendFactorSource1Alpha;
    case BlendFactor::InverseSource1Color:
        return MTLBlendFactorOneMinusSource1Alpha;
    default:
        return BlendOf(factor);
    }
}

MTLBlendOperation BlendOperationOf(BlendOperation operation) noexcept {
    switch (operation) {
    case BlendOperation::Add:
        return MTLBlendOperationAdd;
    case BlendOperation::Subtract:
        return MTLBlendOperationSubtract;
    case BlendOperation::ReverseSubtract:
        return MTLBlendOperationReverseSubtract;
    case BlendOperation::Min:
        return MTLBlendOperationMin;
    case BlendOperation::Max:
        return MTLBlendOperationMax;
    }

    return MTLBlendOperationAdd;
}

MTLColorWriteMask WriteMaskOf(ColorWriteMask mask) noexcept {
    MTLColorWriteMask out = MTLColorWriteMaskNone;
    if ((mask & ColorWriteMask::Red) != ColorWriteMask::None) {
        out |= MTLColorWriteMaskRed;
    }

    if ((mask & ColorWriteMask::Green) != ColorWriteMask::None) {
        out |= MTLColorWriteMaskGreen;
    }

    if ((mask & ColorWriteMask::Blue) != ColorWriteMask::None) {
        out |= MTLColorWriteMaskBlue;
    }

    if ((mask & ColorWriteMask::Alpha) != ColorWriteMask::None) {
        out |= MTLColorWriteMaskAlpha;
    }

    return out;
}

MTLPrimitiveType PrimitiveOf(PrimitiveTopology topology) noexcept {
    switch (topology) {
    case PrimitiveTopology::TriangleStrip:
        return MTLPrimitiveTypeTriangleStrip;
    case PrimitiveTopology::LineList:
        return MTLPrimitiveTypeLine;
    case PrimitiveTopology::LineStrip:
        return MTLPrimitiveTypeLineStrip;
    case PrimitiveTopology::PointList:
        return MTLPrimitiveTypePoint;
    case PrimitiveTopology::TriangleList:
        break;
    }

    return MTLPrimitiveTypeTriangle;
}

MTLPrimitiveTopologyClass TopologyClassOf(PrimitiveTopology topology) noexcept {
    switch (topology) {
    case PrimitiveTopology::LineList:
    case PrimitiveTopology::LineStrip:
        return MTLPrimitiveTopologyClassLine;
    case PrimitiveTopology::PointList:
        return MTLPrimitiveTopologyClassPoint;
    default:
        return MTLPrimitiveTopologyClassTriangle;
    }
}

MTLCullMode CullOf(CullMode mode) noexcept {
    switch (mode) {
    case CullMode::Back:
        return MTLCullModeBack;
    case CullMode::Front:
        return MTLCullModeFront;
    case CullMode::None:
        break;
    }

    return MTLCullModeNone;
}

MTLSamplerAddressMode AddressOf(AddressMode mode) noexcept {
    switch (mode) {
    case AddressMode::Wrap:
        return MTLSamplerAddressModeRepeat;
    case AddressMode::Clamp:
        return MTLSamplerAddressModeClampToEdge;
    case AddressMode::Mirror:
        return MTLSamplerAddressModeMirrorRepeat;
    case AddressMode::Border:
        return MTLSamplerAddressModeClampToBorderColor;
    }

    return MTLSamplerAddressModeRepeat;
}

MTLSamplerBorderColor BorderOf(BorderColor color) noexcept {
    switch (color) {
    case BorderColor::OpaqueBlack:
        return MTLSamplerBorderColorOpaqueBlack;
    case BorderColor::OpaqueWhite:
        return MTLSamplerBorderColorOpaqueWhite;
    case BorderColor::TransparentBlack:
        break;
    }

    return MTLSamplerBorderColorTransparentBlack;
}

namespace {

MTLTextureSwizzle SwizzleChannelOf(SwizzleSource source) noexcept {
    switch (source) {
    case SwizzleSource::Red:
        return MTLTextureSwizzleRed;
    case SwizzleSource::Green:
        return MTLTextureSwizzleGreen;
    case SwizzleSource::Blue:
        return MTLTextureSwizzleBlue;
    case SwizzleSource::Alpha:
        return MTLTextureSwizzleAlpha;
    case SwizzleSource::Zero:
        return MTLTextureSwizzleZero;
    case SwizzleSource::One:
        return MTLTextureSwizzleOne;
    }

    return MTLTextureSwizzleZero;
}

} // namespace

MTLTextureSwizzleChannels SwizzleOf(const ChannelSwizzle& swizzle) noexcept {
    return MTLTextureSwizzleChannelsMake(
        SwizzleChannelOf(swizzle.red), SwizzleChannelOf(swizzle.green),
        SwizzleChannelOf(swizzle.blue), SwizzleChannelOf(swizzle.alpha));
}

MTLTextureType TextureTypeOf(TextureDimension dimension, uint32 sampleCount) noexcept {
    switch (dimension) {
    case TextureDimension::Texture2D:
        return sampleCount > 1 ? MTLTextureType2DMultisample : MTLTextureType2D;
    case TextureDimension::Texture2DArray:
        return sampleCount > 1 ? MTLTextureType2DMultisampleArray : MTLTextureType2DArray;
    case TextureDimension::Texture3D:
        return MTLTextureType3D;
    case TextureDimension::TextureCube:
        return MTLTextureTypeCube;
    case TextureDimension::TextureCubeArray:
        return MTLTextureTypeCubeArray;
    }

    return MTLTextureType2D;
}

bool CopyTruncated(char* out, usize capacity, const char* text) noexcept {
    if (capacity == 0) {
        return *text != '\0';
    }

    usize length = 0;
    while (text[length] != '\0' && length + 1 < capacity) {
        out[length] = text[length];
        ++length;
    }

    out[length] = '\0';
    return text[length] != '\0';
}

} // namespace rocks::graphics::metal
