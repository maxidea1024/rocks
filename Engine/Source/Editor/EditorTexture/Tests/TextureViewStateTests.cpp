#include "../Private/TextureViewLayout.h"
#include "../Private/TextureViewState.h"

#include <EditorTexture/TextureEditorSettings.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

// 텍스처 편집기 보기 상태의 시험이다(Docs/Design/TextureEditor.ko.md 7.4절): 채널 켜기·단독 켜기,
// 펼친 cube의 크기, 층 수, 보이는 mip, 그리기 값.

using namespace rocks;

namespace texture_view_state_tests_file {

using editor::MakeTextureEditorView;
using editor::SoloTextureChannel;
using editor::TextureEditorSettings;
using editor::TexturePreviewView;
using editor::TextureViewBackground;
using editor::TextureViewLayout;
using editor::TextureViewSampling;
using editor::TextureViewState;
using editor::ToggleTextureChannel;
using render::TextureInspectorChannel;

constexpr uint32 Red = static_cast<uint32>(TextureInspectorChannel::Red);
constexpr uint32 Alpha = static_cast<uint32>(TextureInspectorChannel::Alpha);

TextureRenderInfo MakeInfo(graphics::TextureDimension dimension, uint32 width, uint32 height,
                           uint32 mips) noexcept {
    TextureRenderInfo info;
    info.state = TextureRenderState::Ready;
    info.dimension = dimension;
    info.format = graphics::PixelFormat::RGBA8UnormSrgb;
    info.width = width;
    info.height = height;
    info.mips = mips;
    return info;
}

TEST(TextureViewState_TogglesAndSolosChannels) {
    const uint32 colors = render::TextureInspectorColorChannels;
    CHECK(ToggleTextureChannel(colors, TextureInspectorChannel::Alpha) == (colors | Alpha));
    CHECK(ToggleTextureChannel(colors, TextureInspectorChannel::Red) == (colors & ~Red));

    const uint32 solo = SoloTextureChannel(colors, TextureInspectorChannel::Red, colors);
    CHECK(solo == Red);
    // 한 번 더 누르면 처음 채널로 돌아간다.
    CHECK(SoloTextureChannel(solo, TextureInspectorChannel::Red, colors | Alpha) ==
          (colors | Alpha));
    // 다른 채널이면 그 채널로 옮긴다.
    CHECK(SoloTextureChannel(solo, TextureInspectorChannel::Alpha, colors) == Alpha);
}

TEST(TextureViewState_ContentSizeUnfoldsCubes) {
    TextureViewState state;
    const TextureRenderInfo cube = MakeInfo(graphics::TextureDimension::TextureCube, 256, 256, 9);
    CHECK(editor::TextureViewContentSize(cube, state) == IntVec2(1024, 768));
    state.face = 1;
    CHECK(editor::TextureViewContentSize(cube, state) == IntVec2(256, 256));

    // 2D는 면을 보지 않는다.
    state.face = 0;
    const TextureRenderInfo flat = MakeInfo(graphics::TextureDimension::Texture2D, 64, 32, 7);
    CHECK(editor::TextureViewContentSize(flat, state) == IntVec2(64, 32));
}

TEST(TextureViewState_SliceCountFollowsDimension) {
    TextureRenderInfo info = MakeInfo(graphics::TextureDimension::Texture2D, 64, 64, 7);
    CHECK(editor::TextureViewSliceCount(info) == 1);

    info.dimension = graphics::TextureDimension::Texture2DArray;
    info.slices = 5;
    CHECK(editor::TextureViewSliceCount(info) == 5);

    info.dimension = graphics::TextureDimension::TextureCubeArray;
    info.slices = 12;
    CHECK(editor::TextureViewSliceCount(info) == 2);

    info.dimension = graphics::TextureDimension::Texture3D;
    info.slices = 1;
    info.depth = 32;
    CHECK(editor::TextureViewSliceCount(info) == 32);
}

TEST(TextureViewState_LayerFollowsVolumeMip) {
    TextureRenderInfo info = MakeInfo(graphics::TextureDimension::Texture3D, 64, 64, 6);
    info.depth = 32;
    TextureViewState state;
    state.slice = 20;
    CHECK(editor::TextureViewLayer(info, state, 0) == 20);
    // 깊이 8인 mip 2에서는 같은 자리의 층이다.
    CHECK(editor::TextureViewLayer(info, state, 2) == 5);
    CHECK(editor::TextureViewLayer(info, state, 9) == 0);
    state.slice = 100;
    CHECK(editor::TextureViewLayer(info, state, 0) == 31);

    // 배열은 mip이 줄어도 층 수가 그대로다.
    info.dimension = graphics::TextureDimension::Texture2DArray;
    info.depth = 1;
    info.slices = 5;
    state.slice = 4;
    CHECK(editor::TextureViewLayer(info, state, 3) == 4);
}

TEST(TextureViewState_ShownMipStaysResident) {
    TextureRenderInfo info = MakeInfo(graphics::TextureDimension::Texture2D, 1024, 1024, 11);
    TextureViewLayout layout;
    layout.SetContentSize({1024, 1024});
    layout.SetViewportSize({256, 256});
    TextureViewState state;
    CHECK(editor::TextureViewShownMip(info, state, layout) == 2);

    state.fixedMip = true;
    state.mip = 5;
    CHECK(editor::TextureViewShownMip(info, state, layout) == 5);
    state.mip = 40;
    CHECK(editor::TextureViewShownMip(info, state, layout) == 10);

    // 건너뛴 mip은 고를 수 없다.
    info.baseMip = 3;
    state.mip = 0;
    CHECK(editor::TextureViewShownMip(info, state, layout) == 3);
    state.fixedMip = false;
    CHECK(editor::TextureViewShownMip(info, state, layout) == 3);
}

TEST(TextureViewState_MakesPreviewValues) {
    const TextureRenderInfo info =
        MakeInfo(graphics::TextureDimension::Texture2DArray, 512, 512, 10);
    TextureViewLayout layout;
    layout.SetContentSize({512, 512});
    layout.SetViewportSize({256, 256});
    TextureViewState state;
    state.channels = Red | Alpha;
    state.slice = 9;
    state.face = 4;
    state.exposure = 100.0f;
    state.desaturate = true;
    TextureEditorSettings settings;
    settings.sampling = TextureViewSampling::NearestPoint;
    settings.background = TextureViewBackground::CheckeredFill;
    settings.checkerSize = 10;

    TexturePreviewView view = MakeTextureEditorView(AssetId{}, info, state, settings, layout, 1.5f);
    CHECK(view.channels == (Red | Alpha));
    // 층이 하나뿐이고 2D 배열에는 면이 없다.
    CHECK(view.layer == 0);
    CHECK(view.cubeFace == 0);
    CHECK(view.exposure == editor::TextureViewMaxExposure);
    CHECK(view.nearest);
    CHECK(view.desaturate);
    CHECK(view.lod == 1.0f);
    CHECK(view.uvScale.x == 1.0);
    CHECK(view.background.checkerSize == 15.0f);
    CHECK(view.background.isCheckeredBehind);
    CHECK(view.background.isCheckeredOutside);

    settings.background = TextureViewBackground::Checkered;
    settings.checkerSize = 0;
    view = MakeTextureEditorView(AssetId{}, info, state, settings, layout, 1.0f);
    CHECK(view.background.isCheckeredBehind);
    CHECK(!view.background.isCheckeredOutside);
    CHECK(view.background.checkerSize == 2.0f);

    settings.background = TextureViewBackground::SolidColor;
    view = MakeTextureEditorView(AssetId{}, info, state, settings, layout, 1.0f);
    CHECK(!view.background.isCheckeredBehind);
}

TEST(TextureViewState_SingleComponentTexturesIgnoreChannels) {
    TextureRenderInfo info = MakeInfo(graphics::TextureDimension::Texture2D, 64, 64, 1);
    CHECK(editor::TextureViewUsesChannels(info));
    info.swizzle.green = graphics::SwizzleSource::Red;
    info.swizzle.blue = graphics::SwizzleSource::Red;
    CHECK(!editor::TextureViewUsesChannels(info));

    TextureViewState state;
    state.channels = Alpha;
    const TexturePreviewView view = MakeTextureEditorView(
        AssetId{}, info, state, TextureEditorSettings{}, TextureViewLayout{}, 1.0f);
    CHECK(view.channels == render::TextureInspectorColorChannels);
}

} // namespace texture_view_state_tests_file
