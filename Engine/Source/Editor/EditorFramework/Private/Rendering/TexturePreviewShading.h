#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <EditorFramework/Rendering/ShellTexturePreview.h>
#include <GraphicsTypes/ChannelSwizzle.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/TextureDimension.h>
#include <RenderBase/EngineShaderTypes.h>

namespace rocks {

struct TextureRenderInfo;

} // namespace rocks

namespace rocks::editor {

// 표시 셰이더의 성분 계열이다(정수 형식은 엔트리가 따로다).
enum class TexturePreviewComponent : uint8 {
    Float,
    Uint,
    Int
};

// 텍스처 형식이 정하는 표시 값이다(TextureEditor 4장).
struct TexturePreviewTraits {
    TexturePreviewComponent component = TexturePreviewComponent::Float;
    render::TextureInspectorDisplay display = render::TextureInspectorDisplay::Ldr;
    // 정수 형식의 값 → 표시 배율이다.
    float integerScale = 1.0f;
};

TexturePreviewTraits DescribeTexturePreview(graphics::PixelFormat format,
                                            const graphics::ChannelSwizzle& swizzle) noexcept;

// view의 표시 상수다. info는 Ready인 텍스처다(mip·층은 올라간 범위로 자른다).
render::TextureInspectorConstants
MakeTexturePreviewConstants(const TextureRenderInfo& info, const TexturePreviewView& view) noexcept;

// view의 배경 상수다(자리는 표시 상수와 같다).
render::TexturePreviewBackgroundConstants
MakeTexturePreviewBackgroundConstants(const TexturePreviewView& view) noexcept;

// 차원·성분 계열의 셰이더 엔트리 하나다.
struct TexturePreviewKind {
    graphics::TextureDimension dimension;
    TexturePreviewComponent component;
    shader::ShaderTypeName type;
    const char* texture;
};

// 그 엔트리가 cube를 면이 층인 2D 배열 view로 읽는다(HLSL TextureCube에 Load가 없어 정수 cube가
// 그렇다). 아니면 텍스처를 그대로 묶는다.
bool ReadsCubeAsArray(const TexturePreviewKind& kind) noexcept;

// 엔트리 수와 표다. 정수 cube 배열은 만드는 곳이 없어 두지 않는다.
inline constexpr uint32 TexturePreviewKindCount = 13;
const TexturePreviewKind& TexturePreviewKindAt(uint32 index) noexcept;
// 표의 자리다. 보일 수 없는 조합이면 TexturePreviewKindCount다.
uint32 FindTexturePreviewKind(graphics::TextureDimension dimension,
                              TexturePreviewComponent component) noexcept;

} // namespace rocks::editor
