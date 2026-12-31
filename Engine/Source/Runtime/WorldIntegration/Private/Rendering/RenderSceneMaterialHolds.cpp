#include "RenderMaterialHoldList.h"

#include <Core/Move.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

// 곧 쓸 머티리얼을 미리 올려 쥔다(Docs/Design/MaterialHold). 목록은 RenderMaterialHoldList이고,
// 여기에는 World의 입구와 장면 연결의 판정이 있다.
namespace rocks {

// --- World ---

Result<RenderMaterialHold>
RenderSceneSubsystem::HoldMaterial(const SceneMaterialRef& material) noexcept {
    using Held = Result<RenderMaterialHold>;
    if (material.IsNull()) {
        return Held::Failure(ErrorCode::InvalidArgument);
    }

    if (world_ == nullptr) {
        return Held::Failure(ErrorCode::ShuttingDown);
    }

    if (!materialHolds_) {
        auto made = SharedPtr<detail::RenderMaterialHoldList>::TryMake(allocator_, allocator_,
                                                                       runtimeMaterials_);
        if (!made) {
            return Held::Failure(made.Error());
        }

        materialHolds_ = Move(made.Value());
        if (connection_ != nullptr) {
            materialHolds_->Attach();
        }
    }

    auto added = materialHolds_->Add(material);
    if (!added) {
        return Held::Failure(added.Error());
    }

    RenderMaterialHold hold;
    hold.list_ = materialHolds_;
    hold.slot_ = added.Value();
    return Held::Success(Move(hold));
}

// --- 연결 ---

SceneMaterialRef
RenderSceneConnection::PolyteOverrideOf(const SceneMaterialRef& material) const noexcept {
    MaterialRenderInfo info;
    const bool isReady = !material.IsNull() && FindMaterial(material, info) &&
                         info.state == MaterialRenderState::Ready;
    return isReady && !info.polyteOverride.IsNull() ? SceneMaterialRef(info.polyteOverride)
                                                    : SceneMaterialRef{};
}

RenderMaterialHoldStatus
RenderSceneConnection::JudgeHeldMaterial(const SceneMaterialRef& material) const noexcept {
    const RenderMaterialHoldStatus loading{RenderMaterialHoldState::Loading};
    const auto failed = [](ErrorCode error) noexcept {
        return RenderMaterialHoldStatus{RenderMaterialHoldState::Failed,
                                        error != ErrorCode::None ? error
                                                                 : ErrorCode::DependencyFailed};
    };

    const Shared* shared = material.IsNull() ? nullptr : materials_.Find(material);
    MaterialRenderInfo info;
    if (shared == nullptr || !FindMaterial(material, info)) {
        return loading;
    }

    if (info.state == MaterialRenderState::Failed) {
        return failed(info.error);
    }

    // 셰이더를 텍스처보다 먼저 본다. 텍스처가 실패했어도 셰이더를 컴파일하는 중이면 아직이다.
    const bool isReady = info.state == MaterialRenderState::Ready;
    const RenderSceneShaderReadiness shaders =
        JudgeMaterialShaderReadiness(shaderHost_, isReady ? info.desc : nullptr);
    if (IsRenderSceneShaderFatal(shaders)) {
        return failed(ErrorCode::DependencyFailed);
    }

    // 실은 추가가 거부되면 다음 packet에서 빠질 수 있으므로, 받아들여진 뒤에만 준비된 것이다.
    if (!isReady || !shared->added || shaders == RenderSceneShaderReadiness::Waiting) {
        return loading;
    }

    ErrorCode values = ErrorCode::None;
    if (material.IsRuntime()) {
        auto latest = runtimeMaterials_.CheckLatest(material.runtime);
        values = latest ? ErrorCode::None : latest.Error();
        if (values == ErrorCode::NotReady) {
            return loading;
        }

        if (values != ErrorCode::None && values != ErrorCode::DependencyFailed) {
            return failed(values);
        }
    }

    bool lacksTexture = values != ErrorCode::None || LacksSparseVolume(material, *shared, info);
    if (!JudgeHeldTextures(info, lacksTexture)) {
        return loading;
    }

    return RenderMaterialHoldStatus{RenderMaterialHoldState::Ready,
                                    lacksTexture ? ErrorCode::DependencyFailed : ErrorCode::None};
}

bool RenderSceneConnection::JudgeHeldTextures(const MaterialRenderInfo& info,
                                              bool& lacksTexture) const noexcept {
    // 새 판을 준비하는 텍스처(refreshing)는 지금 판을 그리고 있으면 기다리지 않는다.
    const auto isLoading = [](const TextureRenderInfo& texture) noexcept {
        return texture.state == TextureRenderState::Loading ||
               texture.state == TextureRenderState::Uploading;
    };
    for (usize index = 0; index < info.textureAssets.Size(); ++index) {
        const AssetId asset = info.textureAssets[index];
        if (asset.IsNull()) {
            lacksTexture = lacksTexture || (index < info.textureErrors.Size() &&
                                            info.textureErrors[index] != ErrorCode::None);
            continue;
        }

        TextureRenderInfo texture;
        if (!resources_.FindTexture(asset, TextureUserKind::Full, texture) || isLoading(texture)) {
            return false;
        }

        // 준비된 텍스처의 칸이 비었으면 차원이 달라 이 머티리얼이 읽지 못한다. 새 판이 오는
        // 중이면 그 판이 맞을 수 있으므로 기다린다.
        const bool isUnread =
            texture.state == TextureRenderState::Ready &&
            (index >= info.desc->textures.Size() || info.desc->textures[index].IsNull());
        if (isUnread && texture.refreshing) {
            return false;
        }

        lacksTexture = lacksTexture || isUnread || texture.state == TextureRenderState::Failed;
    }

    for (const RuntimeRenderTargetId target : info.renderTargets) {
        TextureRenderInfo texture;
        if (target.IsNull()) {
            continue;
        }

        if (!resources_.FindTexture(target, TextureUserKind::Full, texture) || isLoading(texture)) {
            return false;
        }

        lacksTexture = lacksTexture || texture.state == TextureRenderState::Failed;
    }

    return true;
}

bool RenderSceneConnection::LacksSparseVolume(const SceneMaterialRef& material,
                                              const Shared& shared,
                                              const MaterialRenderInfo& info) const noexcept {
    // 새 판의 목록을 아직 잡지 않았으면 요청의 거부는 모른다.
    const Array<AssetId>* const used =
        shared.sparseVolumesStale ? nullptr : materialSparseVolumes_.Find(material);
    for (usize index = 0; index < info.sparseVolumeTextureAssets.Size(); ++index) {
        const AssetId asset = info.sparseVolumeTextureAssets[index];
        if (asset.IsNull()) {
            continue;
        }

        const bool isRefused = used != nullptr && index < used->Size() && (*used)[index].IsNull();
        SparseVolumeTextureRenderInfo volume;
        if (isRefused || (resources_.FindSparseVolumeTexture(asset, volume) &&
                          volume.state == SparseVolumeTextureRenderState::Failed)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
