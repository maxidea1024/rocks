#include "../Private/Rendering/TexturePreviewShading.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

// 텍스처 표시 값 시험이다(Docs/Design/TextureEditor.ko.md 4장·7.1절): 형식·swizzle이 정하는 표시
// 식, mip·층·면 자르기, 최근접·정수의 mip 고정, 셰이더 엔트리 표.
namespace texture_preview_shading_tests_file {

using namespace rocks;
using namespace rocks::editor;
using graphics::ChannelSwizzle;
using graphics::PixelFormat;
using graphics::SwizzleSource;
using graphics::TextureDimension;
using render::TextureInspectorConstants;
using render::TextureInspectorDisplay;

namespace {

constexpr uint32 TestWidth = 64;
constexpr uint32 TestHeight = 16;
constexpr uint32 TestMips = 7;

TextureRenderInfo Info2D(PixelFormat format) noexcept {
    TextureRenderInfo info;
    info.state = TextureRenderState::Ready;
    info.format = format;
    info.width = TestWidth;
    info.height = TestHeight;
    info.mips = TestMips;
    return info;
}

float DisplayValue(TextureInspectorDisplay display) noexcept {
    return static_cast<float>(display);
}

} // namespace

TEST(TexturePreviewShading_DisplayFollowsFormatAndSwizzle) {
    const ChannelSwizzle plain;
    CHECK(DescribeTexturePreview(PixelFormat::RGBA8UnormSrgb, plain).display ==
          TextureInspectorDisplay::Ldr);
    CHECK(DescribeTexturePreview(PixelFormat::RGBA16Float, plain).display ==
          TextureInspectorDisplay::Hdr);
    CHECK(DescribeTexturePreview(PixelFormat::BC6HUfloat, plain).display ==
          TextureInspectorDisplay::Hdr);

    // 노멀 맵은 형식이 아니라 쿠킹 swizzle(rg01)이 정한다.
    ChannelSwizzle normal;
    normal.red = SwizzleSource::Red;
    normal.green = SwizzleSource::Green;
    normal.blue = SwizzleSource::Zero;
    normal.alpha = SwizzleSource::One;
    CHECK(DescribeTexturePreview(PixelFormat::BC5Unorm, normal).display ==
          TextureInspectorDisplay::Normal);
    CHECK(DescribeTexturePreview(PixelFormat::RG8Unorm, normal).display ==
          TextureInspectorDisplay::Normal);

    // 정수 형식은 최댓값이 1이 되는 배율이다.
    constexpr float uint8Maximum = 255.0f;
    constexpr float int16Maximum = 32767.0f;
    const TexturePreviewTraits unsignedTraits =
        DescribeTexturePreview(PixelFormat::RGBA8Uint, plain);
    CHECK(unsignedTraits.component == TexturePreviewComponent::Uint);
    CHECK(unsignedTraits.integerScale == 1.0f / uint8Maximum);
    const TexturePreviewTraits signedTraits = DescribeTexturePreview(PixelFormat::R16Sint, plain);
    CHECK(signedTraits.component == TexturePreviewComponent::Int);
    CHECK(signedTraits.integerScale == 1.0f / int16Maximum);
}

// 기본 view는 셰이더 상수의 기본값(옛 그림)과 같다: 켠 채널 RGB, 대상 전체, 십자 펼침.
TEST(TexturePreviewShading_DefaultViewKeepsDefaults) {
    const TextureInspectorConstants defaults;
    const TextureInspectorConstants made =
        MakeTexturePreviewConstants(Info2D(PixelFormat::RGBA8Unorm), TexturePreviewView{});
    for (uint32 index = 0; index < 4; ++index) {
        CHECK(made.filmWhite[index] == defaults.filmWhite[index]);
        CHECK(made.mapping[index] == defaults.mapping[index]);
        CHECK(made.swizzle[index] == static_cast<float>(ChannelSwizzle{}.Channel(index)));
    }

    CHECK(made.exposure[0] == render::TonemapConstants::DefaultExposureScale);
    CHECK(made.integer[1] == static_cast<float>(TestWidth));
    CHECK(made.integer[2] == static_cast<float>(TestHeight));
    CHECK(made.integer[3] == 0.0f);
    CHECK(made.selection[3] == DisplayValue(TextureInspectorDisplay::Ldr));
}

TEST(TexturePreviewShading_CarriesViewValues) {
    TexturePreviewView view;
    view.channels = static_cast<uint32>(render::TextureInspectorChannel::Green) |
                    static_cast<uint32>(render::TextureInspectorChannel::Alpha);
    view.desaturate = true;
    view.exposure = 2.0f;
    view.uvScale = Vec2d(4.0, 2.0);
    view.uvOffset = Vec2d(-1.5, 0.25);
    const TextureInspectorConstants made =
        MakeTexturePreviewConstants(Info2D(PixelFormat::RGBA16Float), view);
    CHECK(made.filmWhite[1] == static_cast<float>(view.channels));
    CHECK(made.filmWhite[2] == 0.0f && made.filmWhite[3] == 1.0f);
    // 노출 두 stop은 네 배다.
    CHECK(made.exposure[0] == render::TonemapConstants::DefaultExposureScale * 4.0f);
    CHECK(made.mapping[0] == 4.0f && made.mapping[1] == 2.0f);
    CHECK(made.mapping[2] == -1.5f && made.mapping[3] == 0.25f);
}

// 논리 mip은 올라간 범위(baseMip–마지막)로 자르고 GPU mip으로 옮긴다. 크기는 논리 mip의 것이다.
TEST(TexturePreviewShading_ClampsMipToUploadedRange) {
    TextureRenderInfo info = Info2D(PixelFormat::RGBA8Unorm);
    info.baseMip = 2;
    TexturePreviewView view;
    TextureInspectorConstants made = MakeTexturePreviewConstants(info, view);
    CHECK(made.selection[0] == 0.0f);
    CHECK(made.integer[1] == static_cast<float>(TestWidth >> 2));

    view.lod = 3.5f;
    made = MakeTexturePreviewConstants(info, view);
    CHECK(made.selection[0] == 1.5f);

    view.lod = 100.0f;
    made = MakeTexturePreviewConstants(info, view);
    CHECK(made.selection[0] == static_cast<float>(TestMips - 1 - info.baseMip));
    CHECK(made.integer[1] == 1.0f && made.integer[2] == 1.0f);

    // 가장 가까운 texel과 정수 형식은 mip 하나를 고른다.
    view.lod = 3.4f;
    view.nearest = true;
    made = MakeTexturePreviewConstants(info, view);
    CHECK(made.selection[0] == 1.0f && made.filmWhite[2] == 1.0f);
    CHECK(made.integer[1] == static_cast<float>(TestWidth >> 3));
    view.nearest = false;
    info.format = PixelFormat::RGBA8Uint;
    CHECK(MakeTexturePreviewConstants(info, view).selection[0] == 1.0f);
}

TEST(TexturePreviewShading_ClampsLayerAndFace) {
    TexturePreviewView view;
    view.layer = 100;
    view.cubeFace = 100;

    TextureRenderInfo array = Info2D(PixelFormat::RGBA8Unorm);
    array.dimension = TextureDimension::Texture2DArray;
    array.slices = 5;
    CHECK(MakeTexturePreviewConstants(array, view).selection[1] == 4.0f);

    TextureRenderInfo cubes = Info2D(PixelFormat::RGBA8Unorm);
    cubes.dimension = TextureDimension::TextureCubeArray;
    cubes.slices = graphics::CubeFaceCount * 3;
    const TextureInspectorConstants cube = MakeTexturePreviewConstants(cubes, view);
    CHECK(cube.selection[1] == 2.0f);
    CHECK(cube.integer[3] == static_cast<float>(graphics::CubeFaceCount));

    // volume 깊이는 고른 mip의 것이다.
    TextureRenderInfo volume = Info2D(PixelFormat::RGBA8Unorm);
    volume.dimension = TextureDimension::Texture3D;
    volume.depth = 32;
    view.lod = 2.0f;
    const TextureInspectorConstants slice = MakeTexturePreviewConstants(volume, view);
    CHECK(slice.selection[1] == 7.0f && slice.selection[2] == 8.0f);

    // 2D는 층이 없다.
    CHECK(MakeTexturePreviewConstants(Info2D(PixelFormat::RGBA8Unorm), view).selection[1] == 0.0f);
}

// 배경: 자리는 표시 상수와 같고, 바둑판을 끄면 표지가 0이다. 칸은 한 픽셀보다 작지 않다.
TEST(TexturePreviewShading_BackgroundFollowsView) {
    TexturePreviewView view;
    view.uvScale = Vec2d(2.0, 3.0);
    view.uvOffset = Vec2d(-0.5, -1.0);
    view.background.color = LinearColor(0.1f, 0.2f, 0.3f, 1.0f);
    view.background.checkerSize = 0.0f;
    render::TexturePreviewBackgroundConstants made = MakeTexturePreviewBackgroundConstants(view);
    CHECK(made.mapping[0] == 2.0f && made.mapping[1] == 3.0f);
    CHECK(made.mapping[2] == -0.5f && made.mapping[3] == -1.0f);
    CHECK(made.color[0] == 0.1f && made.color[1] == 0.2f && made.color[2] == 0.3f);
    CHECK(made.color[3] == 0.0f && made.dark[3] == 0.0f && made.light[3] == 1.0f);

    constexpr float cell = 16.0f;
    view.background.checkerSize = cell;
    view.background.isCheckeredBehind = true;
    view.background.isCheckeredOutside = true;
    view.background.checkerLight = LinearColor(0.5f, 0.6f, 0.7f, 1.0f);
    view.background.checkerDark = LinearColor(0.2f, 0.3f, 0.4f, 1.0f);
    made = MakeTexturePreviewBackgroundConstants(view);
    CHECK(made.color[3] == 1.0f && made.dark[3] == 1.0f && made.light[3] == cell);
    CHECK(made.light[1] == 0.6f && made.dark[2] == 0.4f);
}

TEST(TexturePreviewShading_FindsShaderEntries) {
    for (uint32 index = 0; index < TexturePreviewKindCount; ++index) {
        const TexturePreviewKind& kind = TexturePreviewKindAt(index);
        CHECK(FindTexturePreviewKind(kind.dimension, kind.component) == index);
        CHECK(kind.texture != nullptr);
        for (uint32 other = 0; other < index; ++other) {
            CHECK(TexturePreviewKindAt(other).type.hash != kind.type.hash);
        }
    }

    // 정수 cube 배열은 만드는 곳이 없다.
    CHECK(FindTexturePreviewKind(TextureDimension::TextureCubeArray,
                                 TexturePreviewComponent::Uint) == TexturePreviewKindCount);
}

// render target의 모든 차원과 형식을 보일 수 있다. 정수 cube만 면을 층으로 읽는다.
TEST(TexturePreviewShading_ShowsEveryRenderTarget) {
    for (uint32 format = 0; format <= static_cast<uint32>(RenderTargetTextureFormat::R32Uint);
         ++format) {
        const auto target = static_cast<RenderTargetTextureFormat>(format);
        const TexturePreviewComponent component =
            DescribeTexturePreview(RenderTargetPixelFormat(target), ChannelSwizzle{}).component;
        CHECK((component != TexturePreviewComponent::Float) == IsIntegerRenderTargetFormat(target));
        for (const TextureDimension dimension :
             {TextureDimension::Texture2D, TextureDimension::Texture2DArray,
              TextureDimension::TextureCube, TextureDimension::Texture3D}) {
            const uint32 kind = FindTexturePreviewKind(dimension, component);
            REQUIRE(kind < TexturePreviewKindCount);
            CHECK(ReadsCubeAsArray(TexturePreviewKindAt(kind)) ==
                  (dimension == TextureDimension::TextureCube &&
                   component != TexturePreviewComponent::Float));
        }
    }
}

} // namespace texture_preview_shading_tests_file
