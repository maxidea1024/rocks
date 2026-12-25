#include "MaterialFlatAccess.h"

#include <Core/Move.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneShaderReadiness.h>

namespace rocks::editor {

namespace {

class ShellMaterialAccess final : public MaterialFlatAccess {
public:
    explicit ShellMaterialAccess(ShellSceneRendering& scenes) noexcept : scenes_(scenes) {
    }

    Result<void> Acquire(AssetId material) noexcept override {
        return scenes_.AcquireMaterial(material);
    }

    void Release(AssetId material) noexcept override {
        scenes_.ReleaseMaterial(material);
    }

    MaterialFlatReading Read(AssetId material) const noexcept override {
        const MaterialRenderCache* materials = scenes_.Materials();
        const RenderSceneConnection* connection = scenes_.SceneConnection();
        MaterialRenderInfo info;
        if (materials == nullptr || connection == nullptr || !materials->Find(material, info)) {
            return {};
        }

        MaterialFlatReading reading;
        reading.version = info.version;
        // 고친 판을 준비하는 동안에는 앞 실패를 말하지 않는다.
        reading.isRefreshFailed = info.refreshFailed && !info.isRefreshing;
        if (info.state == MaterialRenderState::Failed) {
            if (info.isRefreshing) {
                return reading;
            }

            reading.state = MaterialFlatState::Failed;
            return reading;
        }

        if (info.state != MaterialRenderState::Ready || info.desc == nullptr) {
            return reading;
        }

        const RenderSceneShaderReadiness shaders = connection->ShaderReadinessOf(material);
        if (shaders == RenderSceneShaderReadiness::Waiting) {
            return reading;
        }

        const Optional<MaterialDomain> domain = ReadMaterialRenderDomain(*info.desc);
        if (IsRenderSceneShaderFatal(shaders) || !domain) {
            reading.state = MaterialFlatState::Failed;
            return reading;
        }

        reading.state = MaterialFlatState::Ready;
        reading.domain = *domain;
        reading.desc = info.desc;
        reading.textures = info.textureAssets;
        reading.textureErrors = info.textureErrors;
        return reading;
    }

private:
    ShellSceneRendering& scenes_;
};

} // namespace

Optional<MaterialDomain> ReadMaterialRenderDomain(const render::RenderMaterialDesc& desc) noexcept {
    material::MaterialRenderState state;
    // 도메인은 머티리얼의 성질이라 모든 형식이 같다.
    if (desc.artifacts.IsEmpty() || !material::MakeMaterialRenderState(desc.artifacts[0], state)) {
        return {};
    }

    return Optional<MaterialDomain>(state.domain);
}

Result<SharedPtr<MaterialFlatAccess>>
MakeShellMaterialAccess(Allocator& allocator, ShellSceneRendering& scenes) noexcept {
    auto made = SharedPtr<ShellMaterialAccess>::TryMake(allocator, scenes);
    if (!made) {
        return Result<SharedPtr<MaterialFlatAccess>>::Failure(made.Error());
    }

    return Result<SharedPtr<MaterialFlatAccess>>::Success(
        SharedPtr<MaterialFlatAccess>(Move(made.Value())));
}

} // namespace rocks::editor
