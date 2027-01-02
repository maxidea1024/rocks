#include "MaterialFlatImage.h"

#include "../EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <MaterialCook/UiMaterialLimit.h>
#include <MaterialSchema/MaterialCollectionValues.h>
#include <RenderData/RenderMaterialDesc.h>
#include <UiCore/Rendering/UiMaterial.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::editor {

namespace {

// artifact가 읽는 컬렉션이 모두 있고 쿠킹 때의 배치 그대로인가다.
bool HasFlatCollections(const render::RenderMaterialDesc& desc,
                        const material::MaterialArtifact& artifact) noexcept {
    for (usize slot = 0; slot < artifact.collections.Size(); ++slot) {
        const uint32 index = artifact.collections[slot];
        if (index >= desc.parameterCollections.Size() ||
            slot >= artifact.collectionLayouts.Size() ||
            desc.parameterCollections[index].collection.IsNull() ||
            !(desc.parameterCollections[index].layout == artifact.collectionLayouts[slot])) {
            return false;
        }
    }

    return true;
}

} // namespace

MaterialFlatImage::MaterialFlatImage(Allocator& allocator, SharedPtr<MaterialFlatAccess> materials,
                                     SharedPtr<MaterialNodeTextureAccess> textures,
                                     ui::UiRenderer& renderer) noexcept
    : allocator_(allocator), materials_(Move(materials)), renderer_(renderer),
      textures_(allocator, Move(textures)), versionTextures_(allocator), shownTextures_(allocator) {
}

MaterialFlatImage::~MaterialFlatImage() noexcept {
    Show({});
    ReleaseRetired();
}

void MaterialFlatImage::Show(AssetId asset) noexcept {
    if (asset == asset_) {
        return;
    }

    brush_.Reset();
    DropTextures(versionTextures_);
    DropTextures(shownTextures_);
    if (isHeld_) {
        materials_->Release(asset_);
    }

    asset_ = asset;
    isHeld_ = false;
    isRefused_ = false;
    version_ = 0;
    needsBrush_ = false;
    isStale_ = false;
    isOld_ = false;
    problem_ = MaterialFlatProblem::None;
}

void MaterialFlatImage::DropTextures(Array<AssetId>& textures) noexcept {
    for (const AssetId& texture : textures) {
        if (!texture.IsNull()) {
            textures_.Drop(texture);
        }
    }

    textures.Clear();
}

void MaterialFlatImage::ReleaseRetired() noexcept {
    textures_.ReleaseRetired();
}

void MaterialFlatImage::Hold() noexcept {
    if (isHeld_ || isRefused_) {
        return;
    }

    auto held = materials_->Acquire(asset_);
    isHeld_ = held.IsOk();
    if (held || held.Error() == ErrorCode::NotReady) {
        return;
    }

    isRefused_ = true;
    Log::Error(LogEditorMaterial, "The material {Asset} could not be previewed ({Error})", asset_,
               ErrorCodeName(held.Error()));
}

bool MaterialFlatImage::Refuse(MaterialFlatProblem problem) noexcept {
    const bool isChanged = problem_ != problem || brush_;
    problem_ = problem;
    brush_.Reset();
    DropTextures(shownTextures_);
    isStale_ = false;
    return isChanged;
}

MaterialFlatProblem
MaterialFlatImage::ProblemOf(const MaterialFlatReading& reading) const noexcept {
    for (const material::MaterialArtifact& artifact : reading.desc->artifacts) {
        if (!HasFlatCollections(*reading.desc, artifact)) {
            return MaterialFlatProblem::ParameterCollection;
        }

        switch (FindUiMaterialLimit(artifact)) {
        case UiMaterialLimit::TextureKind:
            return MaterialFlatProblem::TextureKind;
        case UiMaterialLimit::None:
            break;
        }
    }

    for (const ErrorCode error : reading.textureErrors) {
        if (error != ErrorCode::None) {
            return MaterialFlatProblem::Texture;
        }
    }

    return MaterialFlatProblem::None;
}

Result<void> MaterialFlatImage::BeginVersion(const MaterialFlatReading& reading) noexcept {
    // 준비하던 판이 그림이 되지 못했으면 그 텍스처만 놓는다.
    if (needsBrush_) {
        DropTextures(versionTextures_);
    } else {
        DropTextures(shownTextures_);
        shownTextures_ = Move(versionTextures_);
        versionTextures_ = Array<AssetId>(allocator_);
    }

    version_ = reading.version;
    needsBrush_ = true;
    for (const AssetId& texture : reading.textures) {
        if (!texture.IsNull()) {
            if (auto held = textures_.Hold(texture); !held) {
                return held;
            }
        }

        if (auto added = versionTextures_.TryPushBack(texture); !added) {
            if (!texture.IsNull()) {
                textures_.Drop(texture);
            }

            return added;
        }
    }

    return Result<void>::Success();
}

MaterialNodeTextureState MaterialFlatImage::TextureState() const noexcept {
    MaterialNodeTextureState all = MaterialNodeTextureState::Ready;
    for (const AssetId& texture : versionTextures_) {
        const MaterialNodeTextureState state =
            texture.IsNull() ? MaterialNodeTextureState::Ready : textures_.StateOf(texture);
        if (state == MaterialNodeTextureState::Failed) {
            return state;
        }

        all = state == MaterialNodeTextureState::Waiting ? state : all;
    }

    return all;
}

Result<void> MaterialFlatImage::MakeBrush(const MaterialFlatReading& reading) noexcept {
    Array<ui::UiTextureId> textures(allocator_);
    for (const AssetId& texture : versionTextures_) {
        if (auto added =
                textures.TryPushBack(texture.IsNull() ? ui::NoUiTexture : textures_.Find(texture));
            !added) {
            return added;
        }
    }

    const render::RenderMaterialDesc& source = *reading.desc;
    ui::UiMaterialDesc desc;
    desc.parameters = source.parameters;
    desc.artifacts = source.artifacts;
    desc.formatArtifacts = source.formatArtifacts;
    desc.referencedTextureCount = source.referencedTextureCount;
    desc.parameterCollectionCount = source.parameterCollectionCount;
    desc.parameterCollections = source.parameterCollections;
    desc.referencedSparseVolumeTextureCount = source.referencedSparseVolumeTextureCount;
    desc.virtualTextureCount = static_cast<uint32>(source.virtualTextures.Size());
    desc.textures = textures.View();
    auto made = ui::MaterialBrush::TryCreate(renderer_, desc, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    brush_ = Move(made.Value());
    return Result<void>::Success();
}

bool MaterialFlatImage::Update() noexcept {
    if (asset_.IsNull()) {
        return false;
    }

    Hold();
    if (isRefused_) {
        return Refuse(MaterialFlatProblem::Material);
    }

    const MaterialFlatReading reading = isHeld_ ? materials_->Read(asset_) : MaterialFlatReading{};
    const bool isUi = reading.domain == MaterialDomain::UserInterface;
    isOld_ = reading.isRefreshFailed;
    // 앞 판이 남은 채 새 판이 실패하면 도메인도 앞의 것에 머문다.
    if (reading.state == MaterialFlatState::Failed ||
        (reading.state == MaterialFlatState::Ready && !isUi && reading.isRefreshFailed)) {
        // 고치면 같은 판으로도 다시 온다.
        version_ = 0;
        needsBrush_ = false;
        DropTextures(versionTextures_);
        return Refuse(MaterialFlatProblem::Material);
    }

    const bool canDraw = reading.state == MaterialFlatState::Ready && isUi;
    if (!canDraw && problem_ != MaterialFlatProblem::None) {
        // 고친 판을 기다리는 동안에는 문제가 아니라 준비 중이다. 같은 판이 다시 오면 다시 본다.
        problem_ = MaterialFlatProblem::None;
        version_ = 0;
        return true;
    }

    bool isProblemGone = false;
    if (canDraw && reading.version != version_) {
        if (const MaterialFlatProblem problem = ProblemOf(reading);
            problem != MaterialFlatProblem::None) {
            version_ = reading.version;
            needsBrush_ = false;
            DropTextures(versionTextures_);
            return Refuse(problem);
        }

        if (auto begun = BeginVersion(reading); !begun) {
            Log::Error(LogEditorMaterial, "The material {Asset} could not be previewed ({Error})",
                       asset_, ErrorCodeName(begun.Error()));
            needsBrush_ = false;
            return Refuse(MaterialFlatProblem::Material);
        }

        // 그릴 수 있는 새 판이 왔으므로 텍스처를 읽는 동안에도 앞 판의 문제를 보이지 않는다.
        isProblemGone = problem_ != MaterialFlatProblem::None;
        problem_ = MaterialFlatProblem::None;
    }

    if (textures_.Update() && brush_) {
        isStale_ = true;
        needsBrush_ = true;
    }

    if (!needsBrush_) {
        return false;
    }

    const MaterialNodeTextureState textures = TextureState();
    if (textures == MaterialNodeTextureState::Failed) {
        // 텍스처를 고치면 다시 그린다.
        return Refuse(MaterialFlatProblem::Texture);
    }

    if (!canDraw || textures == MaterialNodeTextureState::Waiting) {
        // 놓을 텍스처를 읽는 그림은 남기지 않는다.
        const bool isDropped = isStale_ && Refuse(MaterialFlatProblem::None);
        return isDropped || isProblemGone;
    }

    needsBrush_ = false;
    if (auto made = MakeBrush(reading); !made) {
        Log::Error(LogEditorMaterial, "The material {Asset} could not be drawn ({Error})", asset_,
                   ErrorCodeName(made.Error()));
        return Refuse(MaterialFlatProblem::Material);
    }

    DropTextures(shownTextures_);
    isStale_ = false;
    problem_ = MaterialFlatProblem::None;
    return true;
}

} // namespace rocks::editor
