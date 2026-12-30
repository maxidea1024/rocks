#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/VirtualTextureEnums.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RuntimeVirtualTextures.h>
#include <Renderer/VirtualTextureProducer.h>
#include <Renderer/VirtualTextureSampling.h>

namespace rocks::render {

class RenderGraph;
class VirtualTextureGpu;
struct SceneGpuFrame;

// 머티리얼의 가상 텍스처 slot 하나가 읽는 상수 블록이다(Docs/Design/VirtualTexture 7.2절,
// VirtualTextureMaterial.rsh). 모두 0이면 비어 있는 것이다.
struct alignas(16) RuntimeVirtualTextureConstants {
    VirtualTextureLookupConstants lookup{};
    // 볼륨 원점의 tile(MaterialDouble3)과 높이의 범위(cm)다.
    Vec4 originTile{0.0f, 0.0f, 0.0f, 0.0f};
    // 볼륨 원점의 offset과 높이의 최솟값이다.
    Vec4 originOffset{0.0f, 0.0f, 0.0f, 0.0f};
    // 세계의 거리를 곱하면 U와 V가 되는 축이다.
    Vec4 axisU{0.0f, 0.0f, 0.0f, 0.0f};
    Vec4 axisV{0.0f, 0.0f, 0.0f, 0.0f};
};

// shape의 볼륨을 읽는 상수를 만든다.
ROCKS_RENDERER_API RuntimeVirtualTextureConstants MakeRuntimeVirtualTextureConstants(
    const VirtualTextureLookupConstants& lookup, const RuntimeVirtualTextureShape& shape) noexcept;

// slot 하나에 묶을 것이다. 묶을 것이 없어도 자원은 모두 있다.
struct RuntimeVirtualTextureBinding {
    GraphTexture pageTable;
    // 풀에 없는 layer는 검정이다.
    GraphTexture layers[VirtualTextureMaxLayers];
    GraphConstantBuffer constants;
    // 거짓이면 비어 있는 것이다.
    bool isBound = false;
    // 가상 텍스처는 있지만 셰이더가 읽는 배치가 아니라 비워 두었다.
    bool isMismatched = false;
};

// 머티리얼 pass가 읽을 런타임 가상 텍스처를 찾아 준다(Docs/Design/VirtualTexture 7.8절). 같은
// 장면의 같은 가상 텍스처는 한 번만 준비한다. 장면을 열지 않은 동안에는 모두 비어 있는 것이다.
// 페이지를 그리는 pass처럼 가상 텍스처를 읽으면 안 되는 곳이 그렇다.
//
// 사용 예(장면마다):
//   bindings.BeginGraph(frameNumber);
//   ...                                    // 페이지보다 먼저 기록하는 pass
//   bindings.OpenScene(frame, scene, runtimeTextures, textures);
//   auto found = bindings.Find(graph, texture, VirtualTextureContent::BaseColor, false);
//   ...                                    // 장면을 그리는 pass
//   bindings.CloseScene();
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RuntimeVirtualTextureBindings {
public:
    explicit RuntimeVirtualTextureBindings(Allocator& allocator) noexcept;

    RuntimeVirtualTextureBindings(const RuntimeVirtualTextureBindings&) = delete;
    RuntimeVirtualTextureBindings& operator=(const RuntimeVirtualTextureBindings&) = delete;

    // 그래프의 첫 장면에서 앞 그래프의 자원과 통계를 버린다. 같은 프레임의 다음 장면에서는 하는
    // 일이 없다.
    void BeginGraph(uint64 frame) noexcept;

    // 이제부터 scene의 가상 텍스처를 찾는다. 이 장면의 페이지를 그리는 pass를 모두 더한 뒤에
    // 부른다. 받은 것은 CloseScene까지 살아 있어야 한다.
    void OpenScene(const SceneGpuFrame& frame, const RenderSceneId& scene,
                   const RuntimeVirtualTextures& runtimeTextures,
                   VirtualTextureGpu& textures) noexcept;

    void CloseScene() noexcept;

    // texture를 content와 isAdaptive의 배치로 읽는 slot에 묶을 것이다. 배치가 다르면 비어 있는
    // 것이다. 오류: 그래프의 오류, 할당 실패.
    Result<RuntimeVirtualTextureBinding> Find(RenderGraph& graph, RenderVirtualTextureId texture,
                                              VirtualTextureContent content,
                                              bool isAdaptive) noexcept;

    // 이 그래프에서 Find가 가상 텍스처를 준 수와 비어 있는 것을 준 수다(통계와 시험).
    uint32 BoundCount() const noexcept {
        return boundCount_;
    }

    uint32 EmptyCount() const noexcept {
        return emptyCount_;
    }

private:
    // 장면의 가상 텍스처 하나를 준비한 것이다.
    struct Entry {
        RenderVirtualTextureId texture;
        VirtualTextureContent content = VirtualTextureContent::BaseColor;
        bool isAdaptive = false;
        RuntimeVirtualTextureBinding binding;
    };

    // 비어 있는 것이다. 처음 쓸 때 만든다.
    Result<RuntimeVirtualTextureBinding> Empty(RenderGraph& graph) noexcept;
    // 장면에 보이는 것이 없거나 아직 읽을 수 없으면 binding이 비어 있다.
    Result<const Entry*> Prepare(RenderGraph& graph, RenderVirtualTextureId texture) noexcept;

    Array<Entry> entries_;
    RuntimeVirtualTextureBinding empty_;
    const SceneGpuFrame* frame_ = nullptr;
    const RuntimeVirtualTextures* runtimeTextures_ = nullptr;
    VirtualTextureGpu* textures_ = nullptr;
    RenderSceneId scene_;
    uint64 graphFrame_ = 0;
    uint32 boundCount_ = 0;
    uint32 emptyCount_ = 0;
    bool hasGraph_ = false;
};

} // namespace rocks::render
