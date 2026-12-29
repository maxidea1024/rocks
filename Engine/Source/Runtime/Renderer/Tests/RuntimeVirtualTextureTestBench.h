#pragma once

#include "../../RenderBase/Tests/RegistryShaderSet.h"
#include "../../RenderGraph/Tests/GraphTestSupport.h"

#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>
#include <RenderData/SceneChangeList.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderVirtualTextureVolumeTable.h>
#include <Renderer/RuntimeVirtualTextures.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualTextureGpu.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <TestSupport/NFailAllocator.h>

// 볼륨 표에서 런타임 가상 텍스처를 만드는 시험이 함께 쓰는 장면이다. 기록 장치로 돌고, 그리는 쪽은
// 받은 페이지를 적기만 한다.
//
// 사용 예:
//   Bench bench;
//   REQUIRE(bench.opened && bench.Add(VolumeDesc()) && bench.Frames(2));
//   CHECK(!bench.Visible().IsNull());
namespace rocks::render::virtual_texture_test {

inline constexpr RenderSceneId FirstScene{1, 1, 0};
inline constexpr RenderSceneId SecondScene{1, 1, 1};
inline constexpr RenderVirtualTextureId Texture{AssetId{Guid{0x5254, 1}}};
inline TraceScopeName PaintName("RuntimeVirtualTexturesTests.Paint");

// 타일 4 × 4개이고 가장 거친 level은 한 타일이다. 1 MB 풀에는 타일 49개가 든다.
inline RenderVirtualTextureVolumeDesc VolumeDesc() noexcept {
    RenderVirtualTextureVolumeDesc desc;
    desc.texture = Texture;
    desc.values.content = VirtualTextureContent::BaseColor;
    desc.values.tileSize = VirtualTextureTileSize::Texels64;
    desc.values.tileCountLog2 = 2;
    desc.localToWorld.scale = Vec3d(1000.0, 1000.0, 500.0);
    desc.order = 1;
    return desc;
}

struct RecordingPainter final : public RuntimeVirtualTexturePainter {
    Result<void> Open(const SceneGpuFrame&, const RuntimeVirtualTextureShape&) noexcept override {
        return openError == ErrorCode::None ? Result<void>::Success()
                                            : Result<void>::Failure(openError);
    }

    bool Prepare(const RuntimeVirtualTextureSurface& surface,
                 const VirtualTexturePage&) noexcept override {
        lastAsked = surface.shape.localToWorld.translation;
        return ready;
    }

    Result<void> Paint(const RuntimeVirtualTextureSurface& surface,
                       const VirtualTextureProduceContext& context,
                       Span<const VirtualTexturePageTarget> pages) noexcept override {
        painted += pages.Size();
        lastSurface = surface;
        GraphPassAccesses accesses(context.graph);
        for (const GraphTexture& layer : context.layers) {
            accesses.Texture(layer, graphics::ResourceAccess::CopyDestination);
        }

        auto pass = context.graph.AddPass(PaintName, GraphPassKind::Copy, GraphPassFlags::None,
                                          accesses, [](GraphPassContext&) noexcept {});
        return pass ? Result<void>::Success() : Result<void>::Failure(pass.Error());
    }

    bool ready = true;
    ErrorCode openError = ErrorCode::None;
    usize painted = 0;
    Vec3d lastAsked;
    RuntimeVirtualTextureSurface lastSurface;
};

// 게임과 렌더러가 나눠 갖는 미리 부르기 하나다. 렌더러 몫은 bench에 넘긴다.
struct TestPreload {
    bool IsReady() const noexcept {
        return static_cast<bool>(state);
    }

    VirtualTexturePreloadState State() const noexcept {
        return state->State();
    }

    ErrorCode Error() const noexcept {
        return state->Error();
    }

    void Cancel() const noexcept {
        state->Cancel();
    }

    SharedPtr<VirtualTexturePreload> state;
};

// 볼륨 전체를 덮는 상자다.
inline Box<double> PreloadBox() noexcept {
    return Box<double>(Vec3d(0.0, 0.0, 0.0), Vec3d(1000.0, 1000.0, 500.0));
}

struct Bench {
    Bench() noexcept {
        graphs.device.MutableCaps().limits.textureSize2D = 16384;
        graphs.device.MutableCaps().limits.texelBufferElements = 1u << 27;
        settings.textures.poolSizeMegabytes = 1;
        opened = registered && shaders.ready && textures.Open(shaders.set).IsOk();
    }

    ~Bench() {
        textures.Release(graphs.device, retired);
    }

    static bool Register(shader::ShaderTypeRegistry& registry) noexcept {
        return registry.Register(EngineShaderTypes()) && registry.Register(RendererShaderTypes()) &&
               registry.RegisterVertexInputTypes(RendererVertexInputTypes()) && registry.Freeze();
    }

    static bool Apply(RenderVirtualTextureVolumeTable& table,
                      const SceneChangeList& changes) noexcept {
        if (!table.Reserve(changes)) {
            return false;
        }

        table.Apply(changes);
        table.Choose(true);
        return true;
    }

    static RenderVirtualTextureVolumeId VolumeId(uint32 index) noexcept {
        return RenderVirtualTextureVolumeId{SlotHandle{index, 1}};
    }

    bool Add(const RenderVirtualTextureVolumeDesc& desc, uint32 index = 0) noexcept {
        const RenderVirtualTextureVolumeAdd add{VolumeId(index), desc};
        SceneChangeList changes;
        changes.virtualTextureVolumeAdds = Span<const RenderVirtualTextureVolumeAdd>(&add, 1);
        return Apply(volumes, changes);
    }

    bool Change(const RenderVirtualTextureVolumeDesc& desc, uint32 index = 0) noexcept {
        const RenderVirtualTextureVolumeUpdate update{VolumeId(index), desc};
        SceneChangeList changes;
        changes.virtualTextureVolumeUpdates =
            Span<const RenderVirtualTextureVolumeUpdate>(&update, 1);
        return Apply(volumes, changes);
    }

    bool Remove(uint32 index = 0) noexcept {
        const RenderVirtualTextureVolumeId id = VolumeId(index);
        SceneChangeList changes;
        changes.virtualTextureVolumeRemoves = Span<const RenderVirtualTextureVolumeId>(&id, 1);
        return Apply(volumes, changes);
    }

    // 프레임 하나를 돈다. 그래프까지 성공했는지를 돌려준다.
    bool Frame() noexcept {
        return Frame([](const SceneGpuFrame&) noexcept {});
    }

    // 장면을 그리는 자리에서 record(frame)를 부른다.
    template <typename Record>
    bool Frame(Record&& record) noexcept {
        RenderGraph graph(graphs.Next());
        const SceneGpuFrame frame{graphs.device, graphs.handles, graph,       cache,
                                  shaders.set,   retired,        graphs.frame};
        textures.SetSettings(settings.textures);
        textures.BeginFrame(frame);
        runtimeTextures.Update(frame, scene, volumes, settings, textures);
        textures.Update(scene, frame.number);
        bool succeeded = textures.AddPasses(frame, scene).IsOk();
        record(frame);
        succeeded = succeeded && graph.Execute().IsOk();
        textures.Complete(succeeded);
        return succeeded;
    }

    bool Frames(uint32 count) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            if (!Frame()) {
                return false;
            }
        }

        return true;
    }

    // 장면이 받은 것처럼 넘긴다. 실패하면 IsReady가 거짓이다.
    TestPreload Preload(const Box<double>& world, uint32 level,
                        RenderVirtualTextureId texture = Texture) noexcept {
        auto state = SharedPtr<VirtualTexturePreload>::TryMake(graphs.allocator);
        if (!state) {
            return {};
        }

        auto source =
            SharedPtr<VirtualTexturePreloadSource>::TryMake(graphs.allocator, state.Value());
        Array<VirtualTexturePreloadRequest> requests(graphs.allocator);
        if (!source || !requests.TryPushBack(VirtualTexturePreloadRequest{texture, world, level,
                                                                          Move(source.Value())})) {
            return {};
        }

        runtimeTextures.TakePreloads(scene, requests);
        return TestPreload{state.Value()};
    }

    VirtualTextureId Visible(RenderVirtualTextureId texture = Texture) const noexcept {
        return runtimeTextures.Visible(scene, texture);
    }

    VirtualTextureId Preparing(RenderVirtualTextureId texture = Texture) const noexcept {
        return runtimeTextures.Preparing(scene, texture);
    }

    testing::GraphBench graphs;
    shader::ShaderTypeRegistry registry{graphs.allocator};
    bool registered = Register(registry);
    testing::RegistryShaderSet shaders{graphs.allocator, graphs.device, registry};
    PipelineCache cache{graphs.allocator, graphs.device};
    Array<RenderHandle> retired{graphs.allocator};
    test::NFailAllocator memory{graphs.allocator};
    RuntimeVirtualTextureSettings settings;
    RenderVirtualTextureVolumeTable volumes{graphs.allocator};
    RecordingPainter painter;
    VirtualTextureGpu textures{memory};
    RuntimeVirtualTextures runtimeTextures{memory, painter};
    RenderSceneId scene = FirstScene;
    bool opened = false;
};

} // namespace rocks::render::virtual_texture_test
