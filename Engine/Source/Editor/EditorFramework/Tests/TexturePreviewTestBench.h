#pragma once

#include "../../../Runtime/RenderBase/Tests/RecordingDevice.h"
#include "../../../Runtime/RenderBase/Tests/RegistryShaderSet.h"
#include "../../../Runtime/WorldIntegration/Tests/TextureRenderCacheRig.h"
#include "../Private/Rendering/TexturePreviewLaneRenderer.h"
#include "../Private/Rendering/TexturePreviewShading.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Rendering/ShellTexturePreview.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SceneLaneRenderer.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <Task/WorkerScheduler.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/UiLaneRenderer.h>
#include <WorldIntegration/Rendering/RenderSceneCaches.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// 텍스처 미리보기 시험의 장치 대역이다(ShellTexturePreviewTests·EditorTexture 화면 시험).
namespace rocks::editor::texture_preview_test {

// 표시 셰이더 엔트리에만 그 텍스처 slot을 적는다(렌더러가 이름으로 찾는다).
inline bool FillInspectorLayout(const shader::ShaderTypeDesc& type,
                                shader::ShaderBindingLayout& layout) noexcept {
    for (uint32 index = 0; index < TexturePreviewKindCount; ++index) {
        const TexturePreviewKind& kind = TexturePreviewKindAt(index);
        if (kind.type.hash != type.nameHash) {
            continue;
        }

        shader::ShaderBindingResource texture;
        texture.kind = shader::ShaderResourceKind::SampledTexture;
        texture.name = kind.texture;
        texture.shape = shader::ShaderResourceShape::Texture2D;
        texture.component = shader::ShaderComponentType::Float;
        return layout.resources.TryPushBack(texture).IsOk();
    }

    return true;
}

// 셰이더 집합과 텍스처 미리보기 렌더러를 여는 lane 처리기다.
class PreviewProcessor final : public render::RenderLaneProcessor {
public:
    PreviewProcessor(Allocator& allocator, graphics::Device& device) noexcept
        : preview(allocator), registry_(allocator) {
        if (!registry_.Register(render::EngineShaderTypes()) || !registry_.Freeze()) {
            return;
        }

        auto made = UniquePtr<render::testing::RegistryShaderSet>::TryMake(
            allocator, allocator, device, registry_, &FillInspectorLayout);
        auto next = UniquePtr<render::testing::RegistryShaderSet>::TryMake(
            allocator, allocator, device, registry_, &FillInspectorLayout);
        if (made && next) {
            shaders_ = Move(made.Value());
            reloaded_ = Move(next.Value());
        }
    }

    Result<void> OnLaneStart(render::RenderLaneContext& context) noexcept override {
        if (!shaders_ || !shaders_->ready) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        auto opened = preview.Open(context, shaders_->set);
        reopened = opened ? preview.Open(context, shaders_->set).Error() : ErrorCode::None;
        return opened;
    }

    void OnLaneStop(render::RenderLaneContext&) noexcept override {
        preview.Close();
        shaders_.Reset();
        reloaded_.Reset();
    }

    // 교체된 집합으로 옮겨 간다(lane이 그 자리에서 도는 Inline이라 시험 스레드가 불러도 된다).
    Result<void> Reload() noexcept {
        return preview.AdoptShaders(reloaded_->set);
    }

    TexturePreviewLaneRenderer preview;
    // 연 렌더러를 다시 연 결과다.
    ErrorCode reopened = ErrorCode::None;

private:
    shader::ShaderTypeRegistry registry_;
    UniquePtr<render::testing::RegistryShaderSet> shaders_;
    UniquePtr<render::testing::RegistryShaderSet> reloaded_;
};

// 쿠킹 텍스처를 실제 텍스처 캐시로 올리는 미리보기 서비스다. 순서는 모두 시험이 정한다:
//   TexturePreviewTestBench bench;
//   REQUIRE(bench.assets.AddTexture({TextureA}));
//   REQUIRE(bench.Start());
//   ... bench.assets.RunFrame();       // 읽기·올리기를 끝낸다
//   bench.textures->Frame();           // 건 그리기를 보낸다
struct TexturePreviewTestBench {
    TexturePreviewTestBench() noexcept
        : processor(assets.allocator, assets.device), uiLane(assets.allocator),
          scheduler(assets.allocator),
          sceneLane(assets.allocator, render::RendererDesc{&scheduler, render::DefaultFrameSlots},
                    render::RendererGpuDesc{}) {
    }

    ~TexturePreviewTestBench() noexcept {
        textures.Reset();
        if (scenes) {
            scenes->AttachConnection(nullptr, nullptr, nullptr);
        }

        connection.Reset();
        caches.Reset();
        scenes.Reset();
        renderer.Reset();
        assets.Close();
    }

    bool Start() noexcept {
        if (!assets.ready || !assets.Start(true, &processor) || !assets.lane.IsReady()) {
            return false;
        }

        Allocator& allocator = assets.allocator;
        auto ui = UniquePtr<ui::LaneUiRenderer>::TryMake(allocator, allocator, assets.lane, uiLane);
        if (!ui) {
            return false;
        }

        renderer = Move(ui.Value());
        auto scene = UniquePtr<ShellSceneRendering>::TryMake(allocator, allocator, assets.lane,
                                                             assets.device, sceneLane, *renderer);
        auto made = UniquePtr<RenderSceneCaches>::TryMake(allocator, allocator, *assets.manager,
                                                          assets.lane, *assets.cache);
        if (!scene || !made) {
            return false;
        }

        scenes = Move(scene.Value());
        caches = Move(made.Value());
        auto linked =
            UniquePtr<RenderSceneConnection>::TryMake(allocator, allocator, *caches, assets.lane);
        auto service = UniquePtr<ShellTexturePreview>::TryMake(allocator, allocator, *scenes,
                                                               processor.preview);
        if (!linked || !service) {
            return false;
        }

        connection = Move(linked.Value());
        textures = Move(service.Value());
        // 텍스처 캐시만 쓴다 — 연결은 시작하지 않는다(기본 머티리얼을 요청하지 않는다).
        scenes->AttachConnection(connection.Get(), caches.Get(), assets.cache.Get());
        return true;
    }

    // 준비를 마친 새 판으로 바꾼다(제품에서는 장면 연결이 프레임을 만들 때 부른다). 바뀐 수다.
    uint32 PublishSaved() noexcept {
        Array<AssetId> changed(assets.allocator);
        return assets.cache->PublishNext(changed);
    }

    uint32 Draws() const noexcept {
        return assets.CountOps(render::testing::RecordingDevice::Op::Draw);
    }

    texture_cache_test::TextureRenderCacheRig assets;
    PreviewProcessor processor;
    ui::UiLaneRenderer uiLane;
    WorkerScheduler scheduler;
    render::SceneLaneRenderer sceneLane;
    UniquePtr<ui::LaneUiRenderer> renderer;
    UniquePtr<ShellSceneRendering> scenes;
    UniquePtr<RenderSceneCaches> caches;
    UniquePtr<RenderSceneConnection> connection;
    UniquePtr<ShellTexturePreview> textures;
};

} // namespace rocks::editor::texture_preview_test
