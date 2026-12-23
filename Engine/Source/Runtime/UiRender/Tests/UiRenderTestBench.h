#pragma once

#include "../../RenderBase/Tests/RecordingDevice.h"
#include "../../RenderBase/Tests/RegistryShaderSet.h"

#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/RenderLane.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <UiRender/UiLaneRenderer.h>
#include <UiRender/UiShaderTypes.h>

// UiRender 시험이 함께 쓰는 기록 장치 bench와 시험 셰이더 집합이다(LaneUiRenderer·stencil clip
// pass 시험). 기록 장치는 OS 창을 보지 않고, 시험 셰이더 집합은 UI 픽셀 셰이더가 이름으로 찾는
// slot을 모두 선언한다.
namespace rocks::ui::testing {

using RecordingDevice = render::testing::RecordingDevice;

// Inline 렌더 lane과 UI lane 렌더러다.
struct LaneBench {
    SystemAllocator allocator;
    RecordingDevice device{allocator};
    render::RenderLane lane{allocator, device};
    UiLaneRenderer laneRenderer{allocator};

    bool Start() noexcept {
        render::RenderLaneConfig config;
        config.mode = render::RenderLaneMode::Inline;
        config.hangTimeoutMs = 0;
        return lane.Start(config).IsOk();
    }

    bool Settle() noexcept {
        auto marker = lane.PostMarker();
        return marker && lane.WaitMarker(marker.Value());
    }
};

// UI 렌더러 고정 파이프라인 수다(UiLaneRenderer::Pipelines — 묶음 하나).
inline constexpr uint64 UiFixedPipelineCount = 15;
// 렌더러가 열려 있을 때의 고정 파이프라인 수다(감마·선형 두 묶음 — 53.8절 4항).
inline constexpr uint64 UiOpenPipelineCount = 2 * UiFixedPipelineCount;
// 기본 렌더 타깃(감마)의 형식과, 그와 다른 묶음으로 그리는 창(선형)의 형식이다. 창과 표면의 묶음을
// 가려 보는 시험은 렌더러를 LinearWindow로 연다.
inline constexpr graphics::PixelFormat SurfaceFormat = graphics::PixelFormat::RGBA8Unorm;
inline constexpr graphics::PixelFormat LinearWindow = graphics::PixelFormat::RGBA8UnormSrgb;
// 바인딩 layout 상수 버퍼 크기다(유리 모양 배열 자리 — 기록 장치는 내용을 보지 않는다).
inline constexpr uint32 FakeConstantBufferBytes = 16;

// UI 픽셀 셰이더가 이름으로 찾는 slot을 모두 선언한다. 같은 slot 규칙(UiTexture 하나, 사슬 입력
// 하나)을 만족하도록 모든 픽셀 단계에 같은 표를 준다. 복사 셰이더의 Source(창 zone 프레임 복사 —
// 45.7절 SH-F4b)도 넣는다.
inline bool FillUiLayout(const shader::ShaderTypeDesc& type,
                         shader::ShaderBindingLayout& layout) noexcept {
    if (type.stage != shader::ShaderStagePixel) {
        return true;
    }

    shader::ShaderBindingResource shapes;
    shapes.kind = shader::ShaderResourceKind::ConstantBuffer;
    shapes.slot = 0;
    shapes.name = UiGlassShapesName;
    shapes.constantBufferBytes = FakeConstantBufferBytes;
    if (!layout.resources.TryPushBack(shapes)) {
        return false;
    }

    const char* const textures[] = {
        UiTextureName,           UiBackdropName,   UiBlurResultName,
        UiBlurSourceName,        UiGlassFieldName, render::CopyTextureSourceName,
        UiColorVisionSourceName, UiHdrSceneName,   UiHdrLayerName};
    for (uint16 slot = 0; slot < sizeof(textures) / sizeof(textures[0]); ++slot) {
        shader::ShaderBindingResource texture;
        texture.kind = shader::ShaderResourceKind::SampledTexture;
        texture.slot = slot;
        texture.name = textures[slot];
        texture.shape = shader::ShaderResourceShape::Texture2D;
        texture.component = shader::ShaderComponentType::Float;
        if (!layout.resources.TryPushBack(texture)) {
            return false;
        }
    }

    return true;
}

// 엔진·UI 셰이더 타입을 등록한 표다.
struct UiShaderRegistry {
    explicit UiShaderRegistry(Allocator& allocator) noexcept : registry(allocator) {
        ready = registry.Register(render::EngineShaderTypes()) &&
                registry.Register(UiShaderTypes()) && registry.Freeze();
    }

    shader::ShaderTypeRegistry registry;
    bool ready = false;
};

} // namespace rocks::ui::testing
