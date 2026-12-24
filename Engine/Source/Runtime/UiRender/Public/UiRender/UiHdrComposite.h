#pragma once

#include <Graphics/Device.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <UiCore/Rendering/ColorVision.h>
#include <UiCore/Rendering/UiHdrOutput.h>

namespace rocks::ui {

// 창의 장면 층과 UI 층을 합치는 pass의 입력이다(Docs/Design/Renderer 51.8.17절).
struct UiHdrCompositeInputs {
    // 장면 층이다: 대상 크기, 선형 sRGB 원색, 1.0 = paper white. 없으면 검정이다.
    render::GraphTexture scene{};
    // UI 층이다: 대상 크기, 알파를 미리 곱한 선형 색. 그래프 밖 텍스처면 uiExternal에 준다. 둘 다
    // 없으면 장면만 낸다. 장면과 UI 가운데 하나는 있어야 한다.
    render::GraphTexture ui{};
    graphics::TextureHandle uiExternal{};
    // 대상이다. 둘 가운데 하나만 준다. 대상 전체를 덮는다.
    graphics::SwapChainHandle swapChain{};
    render::GraphTexture target{};
    graphics::PixelFormat format = graphics::PixelFormat::RGBA8UnormSrgb;
    uint32 width = 0;
    uint32 height = 0;
    // 대상에 쓸 부호화다. Srgb면 두 층을 0–1에서 덮은 SDR 그림이다.
    graphics::SwapChainColorSpace colorSpace = graphics::SwapChainColorSpace::Srgb;
    UiHdrOutputSettings settings;
    ColorVisionSettings colorVision;
};

// 합성 파이프라인을 대상 형식마다 하나씩 들고 있다. 렌더 lane 전용이다. 버리기 전에 Retire를
// 부른다.
//
// 사용 예:
//   UiHdrComposite composite;
//   UiHdrCompositeInputs inputs;
//   inputs.scene = scene;  inputs.ui = layer;
//   inputs.swapChain = swapChain;  inputs.width = width;  inputs.height = height;
//   inputs.colorSpace = graphics::SwapChainColorSpace::Hdr10;
//   inputs.format = graphics::SwapChainFormat(inputs.colorSpace);
//   inputs.settings = settings;
//   composite.AddPass(graph, device, shaders, inputs);
class ROCKS_UIRENDER_API UiHdrComposite {
public:
    UiHdrComposite() noexcept = default;
    UiHdrComposite(const UiHdrComposite&) = delete;
    UiHdrComposite& operator=(const UiHdrComposite&) = delete;

    // format 대상의 파이프라인을 만든다(있으면 아무 일도 없다). 실패하면 Error를 한 번 남기고
    // Retire할 때까지 같은 오류를 돌려준다. 실패: 셰이더가 없음 NotFound, 형식이 너무 많음
    // CapacityExceeded, 장치 오류.
    Result<void> Prepare(graphics::Device& device, render::ShaderSet& shaders,
                         graphics::PixelFormat format) noexcept;
    // 합성 pass를 넣는다. 실패: 입력이 규칙에 어긋남 InvalidArgument, Prepare의 오류, 그래프 오류.
    Result<void> AddPass(render::RenderGraph& graph, graphics::Device& device,
                         render::ShaderSet& shaders, const UiHdrCompositeInputs& inputs) noexcept;
    // 파이프라인을 놓고 다시 만들 수 있게 둔다(셰이더 교체·닫기).
    void Retire(graphics::Device& device) noexcept;

private:
    // SDR 창·보관 표면·HDR10·scRGB다.
    static constexpr usize MaxFormats = 4;

    struct Entry {
        graphics::PixelFormat format = graphics::PixelFormat::Unknown;
        graphics::PipelineHandle pipeline{};
    };

    const Entry* Find(graphics::PixelFormat format) const noexcept;

    Entry entries_[MaxFormats];
    usize count_ = 0;
    uint32 sceneSlot_ = graphics::MaxResourceSlots;
    uint32 layerSlot_ = graphics::MaxResourceSlots;
    ErrorCode failure_ = ErrorCode::None;
};

} // namespace rocks::ui
