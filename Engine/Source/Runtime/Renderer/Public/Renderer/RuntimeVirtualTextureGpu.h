#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/RuntimeVirtualTextureBindings.h>
#include <Renderer/RuntimeVirtualTextureFeedback.h>
#include <Renderer/RuntimeVirtualTexturePageGpu.h>
#include <Renderer/RuntimeVirtualTextureProgress.h>
#include <Renderer/RuntimeVirtualTextureWaits.h>
#include <Renderer/RuntimeVirtualTextures.h>
#include <Renderer/VirtualTextureGpu.h>
#include <Renderer/VirtualTextureProducer.h>
#include <Renderer/VirtualTextureSettings.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

class PostCanvasText;
class RenderMaterialTable;
class RenderMeshTable;
class RenderScene;
class ShaderSet;
struct SceneGpuFrame;

// 이 프레임에 그려야 하는 페이지들이다. 가상 텍스처 하나의 것이다.
struct RuntimeVirtualTexturePaint {
    // 다음 RuntimeVirtualTextureGpu::Update까지 산다.
    const RuntimeVirtualTextureSurface* surface = nullptr;
    // 그래프의 메모리에 있다.
    Span<const VirtualTexturePageTarget> pages;
    // 풀의 layer다. surface의 layout.pool.layerCount개다.
    GraphTexture layers[VirtualTextureMaxLayers];
    uint32 poolColumns = 1;
};

// 렌더러가 쓰는 런타임 가상 텍스처 전부다(Docs/Design/VirtualTexture 6.7절). 볼륨에서 가상 텍스처를
// 만들고, 이 프레임에 그릴 페이지를 고르고, 그린 페이지를 풀에 넣는다. 페이지에 물체를 그리는 일은
// 머티리얼 pass를 아는 RendererGpu가 한다. 렌더러 하나에 하나이고 모든 장면이 함께 쓴다.
//
// 사용 예(장면마다, 장면의 변경을 적용한 뒤):
//   auto updated = virtualTextures.Update(frame, renderScene, materials, meshes, canDraw);
//   for (const RuntimeVirtualTexturePaint& paint : virtualTextures.Paints()) {
//       // 페이지마다 SetMissing, 격자마다 CreateTextures → 그리는 pass →
//       virtualTextures.AddStorePasses(frame, paint, textures, pages);
//   }
//   ... // 장면을 그리는 pass
//   // 그래프가 끝난 뒤 한 번
//   virtualTextures.Complete(executed);
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RuntimeVirtualTextureGpu final : private RuntimeVirtualTexturePainter {
public:
    explicit RuntimeVirtualTextureGpu(Allocator& allocator) noexcept;

    RuntimeVirtualTextureGpu(const RuntimeVirtualTextureGpu&) = delete;
    RuntimeVirtualTextureGpu& operator=(const RuntimeVirtualTextureGpu&) = delete;

    // 셰이더를 연다. 엔진 셰이더를 바꿀 때마다 부른다. 실패하면 닫혀 있고, 다음 Update가 있던 가상
    // 텍스처를 없앤다. 오류: 이 형식에 셰이더가 없음 NotFound, 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    // 이 장치에서 쓸 수 있는가다. 셰이더가 닫혔거나, 픽셀 단계의 저장 이미지(피드백), target마다의
    // 블렌드, compute 가운데 하나라도 없으면 거짓이다.
    bool IsSupported(const graphics::Device& device) const noexcept;

    // 셰이더와 상관없이 장치가 허락하는지다.
    static bool IsDeviceSupported(const graphics::Device& device) noexcept;

    // 다음 Update부터 쓴다.
    void SetSettings(const RuntimeVirtualTextureSettings& settings) noexcept {
        settings_ = settings;
    }

    // 장면의 볼륨에 가상 텍스처를 맞추고, 바뀐 범위와 미리 부르기를 받고, 이 프레임의 페이지를
    // 고른다. 만들지 못한 가상 텍스처는 볼륨 표에 적는다. canDraw가 거짓이면(그릴 view나 머티리얼
    // 셰이더가 없음) 페이지는 고르지 않는다. 한 프레임의 장면들은 그래프 하나를 함께 쓰고, 장면
    // 하나의 pass를 모두 더한 뒤 다음 장면의 Update를 부른다. materials와 meshes는 덜 그린 페이지가
    // 기다리는 것이 끝났는지 보는 데만 쓴다.
    // 오류: 그래프와 할당의 오류. Paints를 그리지 않고 FailPages를 부른다. 장면의 나머지는 그려도
    // 된다.
    Result<void> Update(const SceneGpuFrame& frame, RenderScene& scene,
                        const RenderMaterialTable& materials, const RenderMeshTable& meshes,
                        bool canDraw) noexcept;

    // 마지막 Update가 고른, 그려야 할 것이다.
    Span<const RuntimeVirtualTexturePaint> Paints() const noexcept {
        return paints_.View();
    }

    // paint의 page를 그리면서 missing이 빠졌다(6.6절). 그리는 페이지마다 한 번 부른다. 빠진 것이
    // 없으면 빈 목록이다. 오류: 할당 실패.
    Result<void> SetMissing(const RuntimeVirtualTexturePaint& paint,
                            const VirtualTexturePageTarget& page,
                            Span<const RuntimeVirtualTextureWait> missing) noexcept;

    // 그래프를 실행하는 동안 페이지에 그리지 못한 것의 수를 더할 자리다(atomic). 0이 아니면 이
    // 프레임의 페이지를 몇 번 다시 그려 본다.
    uint32* DrawFailures() noexcept {
        return &drawFailures_;
    }

    // textures에 그린 pages를 풀에 넣는다. pages는 paint.pages의 한 구간이고 칸의 순서다. 오류는
    // RuntimeVirtualTexturePageGpu::AddStorePasses와 같다.
    Result<void> AddStorePasses(const SceneGpuFrame& frame, const RuntimeVirtualTexturePaint& paint,
                                const RuntimeVirtualTexturePageTextures& textures,
                                Span<const VirtualTexturePageTarget> pages) noexcept;

    // 이 프레임에 장면이 pass를 다 더하지 못했다. 고른 페이지가 덜 그려졌을 수 있으므로 그래프가
    // 성공해도 그 장면의 것은 버리고, 이 프레임에는 묶지 않는다. 다른 장면은 그대로다.
    void Fail(const RenderSceneId& scene) noexcept {
        textures_.Fail(scene);
    }

    // 장면의 페이지를 error로 그리지 못했다. Fail하고 Error를 남긴다. 그 장면이 다시 성공할 때까지
    // 이어지는 실패는 처음 한 번만 남긴다.
    void FailPages(const RenderSceneId& scene, ErrorCode error) noexcept;

    // 그래프의 결과를 알린다. Update하지 않은 프레임에 불러도 된다.
    void Complete(bool executed) noexcept;

    // 장면의 것을 없앤다. 장면의 Update와 그 프레임의 Complete 사이에는 부르지 않는다.
    void RemoveScene(graphics::Device& device, const RenderSceneId& scene,
                     Array<RenderHandle>& retired) noexcept;

    // 가진 것을 모두 놓는다. 셰이더도 닫는다.
    void Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept;

    // 장면의 머티리얼 pass가 이 장면의 가상 텍스처를 읽게 한다. 장면의 페이지를 그리는 pass를 모두
    // 더한 뒤에 부른다.
    void OpenBindings(const SceneGpuFrame& frame, const RenderSceneId& scene,
                      RuntimeVirtualTextureBindings& bindings) noexcept {
        bindings.OpenScene(frame, scene, runtimeTextures_, textures_);
    }

    // 장면의 머티리얼 pass가 피드백을 적게 한다. 부르는 때는 OpenBindings와 같다. renderSizes는
    // RuntimeVirtualTextureFeedback::OpenScene의 것이다.
    void OpenFeedback(const SceneGpuFrame& frame, const RenderSceneId& scene,
                      Span<const IntVec2> renderSizes,
                      RuntimeVirtualTextureFeedback& feedback) noexcept {
        feedback.OpenScene(frame, scene, renderSizes, textures_);
    }

    // 통계를 화면에 적는 설정(render.virtual_texture.stats)이 켜졌는지다.
    bool ShowsStatistics() const noexcept {
        return settings_.showStatistics;
    }

    // 장면의 통계를 크기가 size인 화면의 오른쪽 위에 적는다(9.1.5절). 이 장면의 Update 뒤, 다음
    // 장면의 Update 앞에 부른다. 이 프레임에 페이지를 고르지 않은 장면이면 페이지의 수는 0이다.
    void AddStatisticsText(const graphics::Device& device, const RenderSceneId& scene, IntVec2 size,
                           PostCanvasText& canvas) const noexcept;

    const RuntimeVirtualTextures& Textures() const noexcept {
        return runtimeTextures_;
    }

    const VirtualTextureGpu& Pages() const noexcept {
        return textures_;
    }

    // 덜 그린 채 보이는 페이지다.
    const RuntimeVirtualTextureWaits& Waits() const noexcept {
        return waits_;
    }

    // 장면의 가상 텍스처가 자리 잡는 일이 어디까지 갔는지다. 그래프의 결과를 알린 뒤에 읽는다.
    RuntimeVirtualTextureProgress Progress(const RenderSceneId& scene) const noexcept;

    // 장면의 가상 텍스처가 더 바뀔 일이 없는지다(4.6절). 덜 그린 페이지도 없어야 한다.
    bool IsSettled(const RenderSceneId& scene, uint32 cleanBoards) const noexcept {
        return waits_.Count(scene) == 0 && textures_.System().IsSettled(scene, cleanBoards);
    }

private:
    Result<void> Open(const SceneGpuFrame& frame,
                      const RuntimeVirtualTextureShape& shape) noexcept override;
    bool Prepare(const RuntimeVirtualTextureSurface& surface,
                 const VirtualTexturePage& page) noexcept override;
    // 그리지 않고 paints_에 적는다. 그리는 것은 이 Update를 부른 쪽이다.
    Result<void> Paint(const RuntimeVirtualTextureSurface& surface,
                       const VirtualTextureProduceContext& context,
                       Span<const VirtualTexturePageTarget> pages) noexcept override;

    // SetMissing한 페이지다. 이 프레임의 것이다.
    struct DrawnPage {
        RenderSceneId scene;
        VirtualTexturePageRef page;
    };

    // FailPages한 뒤 아직 성공하지 못한 장면이다.
    struct FailingScene {
        RenderSceneId scene;
        // 이 프레임에 다시 골랐고 아직 실패하지 않았다.
        bool isRetried = false;
    };

    // 없으면 null이다.
    FailingScene* FindFailing(const RenderSceneId& scene) noexcept;

    // 프레임에 한 번 돈다.
    void BeginFrame(const SceneGpuFrame& frame) noexcept;

    RuntimeVirtualTextureSettings settings_;
    VirtualTextureGpu textures_;
    RuntimeVirtualTexturePageGpu pages_;
    RuntimeVirtualTextures runtimeTextures_;
    Array<RuntimeVirtualTexturePaint> paints_;
    RuntimeVirtualTextureWaits waits_;
    Array<DrawnPage> drawn_;
    Array<FailingScene> failingScenes_;
    uint32 drawFailures_ = 0;
    // BeginFrame을 부른 프레임이다.
    uint64 frame_ = 0;
    // System().Statistics()가 어느 장면의 것인가다. 마지막 Update가 페이지를 고르지 않았으면
    // 거짓이다.
    RenderSceneId statisticsScene_;
    bool hasStatistics_ = false;
    // BeginFrame 뒤 Complete를 기다린다.
    bool isPending_ = false;
    bool isOpen_ = false;
};

} // namespace rocks::render
