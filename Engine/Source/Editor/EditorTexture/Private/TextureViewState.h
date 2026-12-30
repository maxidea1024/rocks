#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <EditorFramework/Rendering/ShellTexturePreview.h>
#include <Object/AssetId.h>
#include <RenderBase/EngineShaderTypes.h>

namespace rocks {

struct TextureRenderInfo;

} // namespace rocks

namespace rocks::editor {

class TextureViewLayout;
struct TextureEditorSettings;

// 색·알파 네 채널을 모두 켠 비트다.
inline constexpr uint32 TextureViewAllChannels =
    render::TextureInspectorColorChannels |
    static_cast<uint32>(render::TextureInspectorChannel::Alpha);
// 노출(stop)의 범위다(UE 텍스처 편집기 ExposureBias — −10..10).
inline constexpr float TextureViewMinExposure = -10.0f;
inline constexpr float TextureViewMaxExposure = 10.0f;

// 텍스처 편집기 창 하나의 보기 상태다(Docs/Design/TextureEditor.ko.md 3장 — 창마다 다르고 저장하지
// 않는다. 배경·표본처럼 모든 창이 나누는 값은 TextureEditorSettings다).
struct TextureViewState {
    // 켠 채널이다(render::TextureInspectorChannel 비트).
    uint32 channels = render::TextureInspectorColorChannels;
    // mip을 고정한다(끄면 배율에 맞는 mip이다).
    bool fixedMip = false;
    uint32 mip = 0;
    // 노출(stop)이다. HDR 텍스처에만 쓴다.
    float exposure = 0.0f;
    // 배열 층·cube 배열의 cube·volume 깊이(mip 0의 깊이 — 작은 mip에서는 같은 자리의 층을
    // 보인다)다.
    uint32 slice = 0;
    // cube 면이다(0 펼침, 1–6은 graphics::CubeFace + 1).
    uint32 face = 0;
    // 회색으로 보인다.
    bool desaturate = false;
};

// channel을 뒤집은 채널 비트다.
uint32 ToggleTextureChannel(uint32 channels, render::TextureInspectorChannel channel) noexcept;
// channel만 켠 채널 비트다. 이미 그 채널만 켜져 있으면 restored(창을 열 때의 채널)로 돌아간다
// (TXD5 — Alt 누르기).
uint32 SoloTextureChannel(uint32 channels, render::TextureInspectorChannel channel,
                          uint32 restored) noexcept;

// 보이는 그림의 크기다(mip 0 texel 수 — cube를 펼치면 면의 4 × 3배).
IntVec2 TextureViewContentSize(const TextureRenderInfo& info,
                               const TextureViewState& state) noexcept;
// 고를 수 있는 층 수다(배열 층, cube 배열의 cube, mip 0의 volume 깊이 — 그 밖은 1).
uint32 TextureViewSliceCount(const TextureRenderInfo& info) noexcept;
// mip에서 읽을 층이다. volume은 mip마다 깊이가 줄어들므로 고른 깊이를 그 비율로 옮긴다.
uint32 TextureViewLayer(const TextureRenderInfo& info, const TextureViewState& state,
                        uint32 mip) noexcept;
// 화면에 보이는 mip이다(고른 mip이나 배율에 맞는 mip을 올라간 mip 범위로 자른 값).
uint32 TextureViewShownMip(const TextureRenderInfo& info, const TextureViewState& state,
                           const TextureViewLayout& layout) noexcept;
// 채널 단추가 듣는가다. 한 성분을 RGB에 펼친 텍스처(회색조·알파 압축)는 늘 불투명한 회색이다.
bool TextureViewUsesChannels(const TextureRenderInfo& info) noexcept;

// 미리보기 그리기 값이다. info는 Ready인 텍스처, dpiScale은 논리 픽셀당 물리 픽셀(바둑판 칸
// 크기)이다. 범위 밖 mip·층은 자른다.
TexturePreviewView MakeTextureEditorView(AssetId texture, const TextureRenderInfo& info,
                                         const TextureViewState& state,
                                         const TextureEditorSettings& settings,
                                         const TextureViewLayout& layout, float dpiScale) noexcept;

} // namespace rocks::editor
