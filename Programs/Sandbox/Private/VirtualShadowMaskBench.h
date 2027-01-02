#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderData/ViewDesc.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightGrid.h>
#include <Renderer/VirtualShadowMaskGpu.h>
#include <Renderer/VirtualShadowReads.h>
#include <Renderer/VirtualShadowVisualizeGpu.h>
#include <ShaderCore/ShaderParameterTypes.h>

#include "VirtualShadowMaskPages.h"
#include "VirtualShadowMaskWorld.h"

namespace sandbox {

// 가상 그림자 화면 마스크의 GPU 시험에서 장치의 일을 맡는다: 장면의 자료를 올리고, pass를 돌리고,
// 마스크를 읽어 온다. 방향광과 지역 광원의 시험이 함께 쓴다.
//
// 사용 예:
//   if (bench.Open()) {
//       bench.BeginRound(round);
//       if (bench.Run(frame) && bench.ReadLocal(texels)) { ... 기대값과 견준다 ... }
//       bench.EndRound();
//   }
//   bench.Close();
class VirtualShadowMaskBench {
public:
    // 한 판의 입력이다. 가리키는 것은 Run이 끝날 때까지 살아 있어야 한다.
    struct Frame {
        const VirtualShadowMaskWorld* world = nullptr;
        const VirtualShadowMaskPages* pages = nullptr;
        rocks::Span<const rocks::shader::ShaderFloat4> lightData;
        rocks::uint32 directionalCount = 0;
        // 방향광의 마스크를 만들 광원 번호다. 비어 있으면 만들지 않는다.
        rocks::Span<const rocks::render::VirtualShadowMaskLight> directionalLights;
        rocks::uint32 localCount = 0;
        // light grid다. layout이 null이면 지역 광원의 마스크를 만들지 않는다.
        const rocks::render::LightGridLayout* layout = nullptr;
        rocks::Span<const rocks::uint32> grid;
        rocks::render::VirtualShadowRayCounts counts;
        double screenRayLength = 0.0;
        rocks::uint32 noiseFrame = 0;
        // None이 아니면 마스크 대신 시각화(13.6절)를 colorSize 크기로 그린다. pages는
        // CopyWithDraws로 만든 것이어야 한다.
        rocks::render::VirtualShadowVisualization visualization =
            rocks::render::VirtualShadowVisualization::None;
        rocks::IntVec2 colorSize;
    };

    VirtualShadowMaskBench(const char* name, rocks::graphics::Device& device,
                           rocks::Allocator& allocator, rocks::render::ShaderSet& shaders) noexcept;

    bool Open() noexcept;
    void BeginRound(rocks::uint32 round) noexcept;
    bool Run(const Frame& frame) noexcept;
    // 마지막 Run의 마스크를 읽는다. 방향광은 층마다 ViewPixels개다.
    bool ReadDirectional(rocks::uint32 layers, rocks::Array<float>& out) noexcept;
    // 화소마다 채널 넷이다.
    bool ReadLocal(rocks::Array<rocks::uint16>& out) noexcept;
    // 마지막 Run의 시각화(RGBA8)를 읽는다. size는 Frame::colorSize다.
    bool ReadColors(const rocks::IntVec2& size, rocks::Array<rocks::uint32>& out) noexcept;
    void EndRound() noexcept;
    void Close() noexcept;

    // 거짓이면 실패를 적는다. condition을 그대로 돌려준다.
    bool Check(bool condition, const char* what) noexcept;

    rocks::uint32 Failures() const noexcept {
        return failures_;
    }

private:
    // 마스크와 시각화가 함께 읽는 자원이다.
    struct Uploads {
        rocks::render::VirtualShadowReads reads;
        rocks::render::GraphBufferView lightData;
        rocks::render::GraphTexture depth;
        rocks::render::GraphTexture gbufferA;
        rocks::render::GraphTexture gbufferB;
    };

    bool CommitView(const Frame& frame) noexcept;
    template <typename Get>
    rocks::Result<rocks::render::GraphTexture>
    UploadScreen(rocks::render::RenderGraph& graph, const VirtualShadowMaskWorld& world,
                 rocks::graphics::PixelFormat format, const char* name, bool layered,
                 const Get& get) noexcept;
    bool Upload(rocks::render::RenderGraph& graph, const Frame& frame, Uploads& out) noexcept;
    bool AddColors(rocks::render::RenderGraph& graph, const Frame& frame,
                   rocks::render::GraphTexture& out) noexcept;
    bool AddMasks(rocks::render::RenderGraph& graph, const Frame& frame,
                  rocks::render::VirtualShadowMaskTargets& out) noexcept;
    bool Read(rocks::render::RenderHandle handle, rocks::Span<rocks::uint8> out) noexcept;
    void Release(rocks::render::RenderHandle& handle) noexcept;

    const char* name_;
    rocks::graphics::Device& device_;
    rocks::Allocator& allocator_;
    rocks::render::ShaderSet& shaders_;
    rocks::render::RenderHandleTable handles_;
    rocks::render::GraphResourcePool pool_;
    rocks::FrameArena arena_;
    rocks::render::PipelineCache cache_;
    rocks::render::ConstantBlock viewBlock_;
    rocks::render::SharedConstantBindings bindings_;
    rocks::render::VirtualShadowMaskShaders mask_;
    rocks::render::VirtualShadowVisualizeShaders visualize_;
    rocks::Array<rocks::uint32> texels_;
    rocks::render::RenderHandle directional_;
    rocks::render::RenderHandle local_;
    rocks::render::RenderHandle colors_;
    rocks::uint32 round_ = 0;
    rocks::uint32 failures_ = 0;
};

} // namespace sandbox
