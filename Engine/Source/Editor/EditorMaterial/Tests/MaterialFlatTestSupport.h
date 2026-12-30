#pragma once

#include "../Private/Preview/MaterialFlatAccess.h"
#include "../Private/Preview/MaterialFlatPreview.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <RenderData/RenderMaterialDesc.h>
#include <UiCore/Rendering/NullUiRenderer.h>

// 평면 미리보기 시험의 대역이다(Docs/Design/MaterialEditor 12.6절 ME6e): 머티리얼 캐시와 텍스처를
// 시험이 정한 때에 준비한다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::material_flat_test {

using editor::MaterialFlatReading;
using editor::MaterialFlatState;
using editor::MaterialNodeTextureReading;
using editor::MaterialNodeTextureState;

// 에셋 하나의 판을 시험이 정하는 캐시다.
struct FakeFlatMaterials final : editor::MaterialFlatAccess {
    explicit FakeFlatMaterials(Allocator& allocator) noexcept
        : artifacts(allocator), textures(allocator), textureErrors(allocator),
          references(allocator), extents(allocator) {
    }

    Result<void> Acquire(AssetId material) noexcept override {
        if (refusal != ErrorCode::None) {
            return Result<void>::Failure(refusal);
        }

        ++held;
        last = material;
        return Result<void>::Success();
    }

    void Release(AssetId) noexcept override {
        --held;
    }

    MaterialFlatReading Read(AssetId) const noexcept override {
        MaterialFlatReading shown = reading;
        shown.desc = &desc;
        shown.textures = textures.View();
        shown.textureErrors = textureErrors.View();
        return shown;
    }

    // 새 판이 준비됐다. used는 읽는 텍스처다.
    bool Finish(MaterialDomain domain, Span<const AssetId> used = {}) noexcept {
        textures.Clear();
        textureErrors.Clear();
        references.Clear();
        extents.Clear();
        for (const AssetId& texture : used) {
            if (!textures.TryPushBack(texture) || !textureErrors.TryPushBack(ErrorCode::None) ||
                !references.TryEmplaceBack() || !extents.TryEmplaceBack()) {
                return false;
            }
        }

        desc.artifacts = artifacts.View();
        desc.textures = references.View();
        desc.textureExtents = extents.View();
        desc.referencedTextureCount = static_cast<uint32>(used.Size());
        reading.state = MaterialFlatState::Ready;
        reading.domain = domain;
        reading.isRefreshFailed = false;
        ++reading.version;
        return true;
    }

    MaterialFlatReading reading{};
    render::RenderMaterialDesc desc{};
    Array<material::MaterialArtifact> artifacts;
    Array<AssetId> textures;
    Array<ErrorCode> textureErrors;
    Array<render::RenderTextureRef> references;
    Array<render::RenderTextureExtent> extents;
    ErrorCode refusal = ErrorCode::None;
    AssetId last{};
    int32 held = 0;
};

// 모든 텍스처가 같은 상태인 대역이다.
struct FakeFlatTextures final : editor::MaterialNodeTextureAccess {
    explicit FakeFlatTextures(ui::UiRenderer& used) noexcept : renderer(used) {
    }

    Result<void> Acquire(AssetId) noexcept override {
        ++held;
        return Result<void>::Success();
    }

    void Release(AssetId) noexcept override {
        --held;
    }

    MaterialNodeTextureReading Read(AssetId) const noexcept override {
        return reading;
    }

    Result<ui::UiTextureId> Share(AssetId) noexcept override {
        const uint8 pixel[] = {255, 255, 255, 255};
        return renderer.CreateTexture({.width = 1, .height = 1}, pixel);
    }

    void Unshare(ui::UiTextureId texture) noexcept override {
        renderer.ReleaseTexture(texture);
    }

    void Finish(uint32 version) noexcept {
        reading.state = MaterialNodeTextureState::Ready;
        reading.handle.slot.index = version;
        reading.handle.slot.generation = 1;
    }

    ui::UiRenderer& renderer;
    MaterialNodeTextureReading reading{};
    int32 held = 0;
};

// 두 대역과 그리지 않는 렌더러다. allocator가 오래 산다.
struct FlatFakes {
    explicit FlatFakes(Allocator& allocator) noexcept : renderer(allocator) {
        auto madeMaterials = SharedPtr<FakeFlatMaterials>::TryMake(allocator, allocator);
        auto madeTextures = SharedPtr<FakeFlatTextures>::TryMake(allocator, renderer);
        ok = madeMaterials && madeTextures;
        if (ok) {
            materials = madeMaterials.Value();
            textures = madeTextures.Value();
        }
    }

    editor::MaterialFlatServices Services() noexcept {
        editor::MaterialFlatServices services;
        services.materials = materials;
        services.textures = textures;
        services.renderer = &renderer;
        return services;
    }

    // 놓은 뒤 렌더러와 캐시에 남은 것이 없다.
    bool IsClean() const noexcept {
        return renderer.LiveMaterials() == 0 && renderer.LiveTextures() == 0 &&
               materials->held == 0 && textures->held == 0;
    }

    ui::NullUiRenderer renderer;
    SharedPtr<FakeFlatMaterials> materials;
    SharedPtr<FakeFlatTextures> textures;
    bool ok = false;
};

} // namespace rocks::material_flat_test

#endif // ROCKS_WITH_EDITOR_DATA
