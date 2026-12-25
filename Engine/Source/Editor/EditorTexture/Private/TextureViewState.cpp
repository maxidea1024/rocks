#include "TextureViewState.h"

#include "TextureViewLayout.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <EditorTexture/TextureEditorSettings.h>
#include <GraphicsTypes/TextureDimension.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

// 텍스처 편집기 보기 상태의 셈이다(Docs/Design/TextureEditor.ko.md 3장·4장).
namespace rocks::editor {

namespace {

// 가로 십자로 펼친 cube의 칸 수다(TextureInspector.rsf InspectorCrossDirection).
constexpr int32 CubeCrossColumns = 4;
constexpr int32 CubeCrossRows = 3;

bool IsCube(graphics::TextureDimension dimension) noexcept {
    return dimension == graphics::TextureDimension::TextureCube ||
           dimension == graphics::TextureDimension::TextureCubeArray;
}

// 논리 mip을 올라간 범위로 자른다.
uint32 ClampResidentMip(const TextureRenderInfo& info, uint32 mip) noexcept {
    const uint32 last = info.mips > 0 ? info.mips - 1 : 0;
    return math::Clamp(mip, math::Min(info.baseMip, last), last);
}

} // namespace

uint32 ToggleTextureChannel(uint32 channels, render::TextureInspectorChannel channel) noexcept {
    return (channels ^ static_cast<uint32>(channel)) & TextureViewAllChannels;
}

uint32 SoloTextureChannel(uint32 channels, render::TextureInspectorChannel channel,
                          uint32 restored) noexcept {
    const uint32 only = static_cast<uint32>(channel);
    return channels == only ? restored & TextureViewAllChannels : only;
}

IntVec2 TextureViewContentSize(const TextureRenderInfo& info,
                               const TextureViewState& state) noexcept {
    const IntVec2 size{static_cast<int32>(info.width), static_cast<int32>(info.height)};
    if (!IsCube(info.dimension) || state.face != 0) {
        return size;
    }

    return IntVec2{size.x * CubeCrossColumns, size.y * CubeCrossRows};
}

uint32 TextureViewSliceCount(const TextureRenderInfo& info) noexcept {
    uint32 count = 1;
    switch (info.dimension) {
    case graphics::TextureDimension::Texture2DArray:
        count = info.slices;
        break;
    case graphics::TextureDimension::TextureCubeArray:
        count = info.slices / graphics::CubeFaceCount;
        break;
    case graphics::TextureDimension::Texture3D:
        count = info.depth;
        break;
    default:
        break;
    }

    return math::Max(count, 1u);
}

uint32 TextureViewLayer(const TextureRenderInfo& info, const TextureViewState& state,
                        uint32 mip) noexcept {
    const uint32 count = TextureViewSliceCount(info);
    const uint32 slice = math::Min(state.slice, count - 1);
    if (info.dimension != graphics::TextureDimension::Texture3D) {
        return slice;
    }

    const uint64 depth = graphics::MipExtent(count, mip);
    return static_cast<uint32>(static_cast<uint64>(slice) * depth / count);
}

uint32 TextureViewShownMip(const TextureRenderInfo& info, const TextureViewState& state,
                           const TextureViewLayout& layout) noexcept {
    if (state.fixedMip) {
        return ClampResidentMip(info, state.mip);
    }

    return ClampResidentMip(info, static_cast<uint32>(math::RoundToInt32(layout.AutomaticLod())));
}

bool TextureViewUsesChannels(const TextureRenderInfo& info) noexcept {
    return info.swizzle.red != info.swizzle.green || info.swizzle.green != info.swizzle.blue;
}

TexturePreviewView MakeTextureEditorView(AssetId texture, const TextureRenderInfo& info,
                                         const TextureViewState& state,
                                         const TextureEditorSettings& settings,
                                         const TextureViewLayout& layout, float dpiScale) noexcept {
    TexturePreviewView view;
    view.texture = texture;
    view.lod = state.fixedMip ? static_cast<float>(ClampResidentMip(info, state.mip))
                              : layout.AutomaticLod();
    view.layer = TextureViewLayer(info, state, TextureViewShownMip(info, state, layout));
    view.cubeFace = IsCube(info.dimension) ? math::Min(state.face, graphics::CubeFaceCount) : 0;
    view.channels = TextureViewUsesChannels(info) ? state.channels & TextureViewAllChannels
                                                  : render::TextureInspectorColorChannels;
    view.exposure = math::Clamp(state.exposure, TextureViewMinExposure, TextureViewMaxExposure);
    view.nearest = settings.sampling == TextureViewSampling::NearestPoint;
    view.desaturate = state.desaturate;
    view.uvScale = layout.UvScale();
    view.uvOffset = layout.UvOffset();

    view.background.color = LinearColor::FromSRGB(settings.backgroundColor);
    view.background.checkerLight = LinearColor::FromSRGB(settings.checkerColorOne);
    view.background.checkerDark = LinearColor::FromSRGB(settings.checkerColorTwo);
    const int32 checker =
        math::Clamp(settings.checkerSize, TextureCheckerMinSize, TextureCheckerMaxSize);
    // 칸 경계가 픽셀 경계에 오도록 정수로 맞춘다.
    view.background.checkerSize =
        math::Max(math::Round(static_cast<float>(checker) * dpiScale), 1.0f);
    view.background.isCheckeredBehind = settings.background != TextureViewBackground::SolidColor;
    view.background.isCheckeredOutside =
        settings.background == TextureViewBackground::CheckeredFill;
    return view;
}

} // namespace rocks::editor
