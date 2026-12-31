#include "ExtractState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/HashMap.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialCook/MaterialTextureKind.h>
#include <Object/ObjectRegistry.h>
#include <Texture/RenderTargetTexture.h>

// 머티리얼 텍스처 검사다(Docs/Design/Ignis 14.9.4절 "검사와 빌드를 나눈다" — 결정 IGD58): 조합마다
// 굽기가 닿는 slot(BakeMaterialScan::textures)의 텍스처를 한 번씩 검사하고, slot의 검사 결과 번호와
// 크기를 채운다. byte는 읽지 않는다. 게임 스레드에서 한다.
namespace rocks::bake_extract {

namespace extract_material_textures {

namespace {

// slot 하나의 검사 결과다: 이유가 0이면 쓸 수 있고 source가 검사 결과 번호다.
struct SlotCheck {
    uint64 reason = 0;
    AssetDiagnosticCode cause = AssetDiagnosticCode::None;
    uint32 source = bake_material::NoBakeTextureSource;

    uint64 Detail() const noexcept {
        return MaterialTextureFailureDetail(reason, cause);
    }
};

// 검사 단계의 공유 값이다.
struct TexturePass {
    ExtractState& state;
    // 텍스처 → ExtractState::materialTextures 번호다.
    HashMap<ObjectHandle, uint32> sources;
};

// 텍스처의 검사 결과 번호를 찾거나 만든다. 원본 없는 텍스처는 처음 만난 조합에 IGN023을 낸다.
Result<uint32> SourceOf(TexturePass& pass, const MaterialRecord& record, ObjectHandle texture,
                        Guid node) noexcept {
    ExtractState& state = pass.state;
    if (const uint32* found = pass.sources.Find(texture); found != nullptr) {
        return Result<uint32>::Success(*found);
    }

    bake_texture::BakeTextureSource source(state.allocator);
    if (auto described = bake_texture::DescribeBakeTexture(state.allocator, state.packages,
                                                           state.profile, texture, source);
        !described) {
        return Result<uint32>::Failure(described.Error());
    }

    if (source.cooked && !source.failure.failed) {
        if (auto added = AddMaterialDiagnostic(
                state, record, IgnisDiagnosticCode::TextureSourceMissing,
                IgnisDiagnosticSeverity::Warning, MaterialTextureDetail, node);
            !added) {
            return Result<uint32>::Failure(added.Error());
        }
    }

    const uint32 index = static_cast<uint32>(state.materialTextures.Size());
    if (auto pushed = state.materialTextures.TryPushBack(Move(source)); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    if (auto inserted = pass.sources.Insert(texture, index); !inserted) {
        return Result<uint32>::Failure(inserted.Error());
    }

    return Result<uint32>::Success(index);
}

// slot의 텍스처를 검사한다. 오류: 할당 실패.
Result<SlotCheck> CheckSlot(TexturePass& pass, const MaterialRecord& record,
                            const material::IrTexture& slot, ObjectHandle texture,
                            Guid node) noexcept {
    ExtractState& state = pass.state;
    SlotCheck check;
    if (texture.IsNull()) {
        // 에디터 패키지 집합은 없는 의존을 null로 잇는다. id가 있는데 손잡이가 비면 열 수 없는
        // 것이다.
        const bool empty = slot.defaultAsset == Guid{};
        check.reason = empty ? MaterialTextureEmptySlot : MaterialTextureCannotBuild;
        check.cause = empty ? AssetDiagnosticCode::None : AssetDiagnosticCode::MissingDependency;
        return Result<SlotCheck>::Success(check);
    }

    auto type = state.packages.Registry().AcquireType(state.packages.Access(), texture);
    if (!type) {
        if (type.Error() == ErrorCode::OutOfMemory) {
            return Result<SlotCheck>::Failure(type.Error());
        }

        check.reason = MaterialTextureCannotBuild;
        return Result<SlotCheck>::Success(check);
    }

    material::IrTextureKind kind = material::IrTextureKind::None;
    if (!MaterialTextureKindOf(type.Value(), kind) || kind != slot.kind) {
        check.reason = MaterialTextureWrongClass;
        return Result<SlotCheck>::Success(check);
    }

    if (TextureDimension dimension = TextureDimension::Texture2D;
        RenderTargetDimensionOf(type.Value(), dimension)) {
        check.reason = MaterialTextureRenderTarget;
        return Result<SlotCheck>::Success(check);
    }

    auto index = SourceOf(pass, record, texture, node);
    if (!index) {
        return Result<SlotCheck>::Failure(index.Error());
    }

    const bake_texture::BakeTextureSource& source = state.materialTextures[index.Value()];
    if (source.failure.failed) {
        check.reason = source.failure.missing ? MaterialTextureNoData : MaterialTextureCannotBuild;
        check.cause = source.failure.cause;
        return Result<SlotCheck>::Success(check);
    }

    // 쿠킹 데이터의 차원이 클래스와 다르면(손상된 에셋) 표본할 수 없다.
    if (source.kind != slot.kind) {
        check.reason = MaterialTextureCannotBuild;
        check.cause = AssetDiagnosticCode::TypeMismatch;
        return Result<SlotCheck>::Success(check);
    }

    check.source = index.Value();
    return Result<SlotCheck>::Success(check);
}

// 텍스처 자리들에 slot과 같은 자리이거나 같은 텍스처이면서 자료를 얻지 못한 것이 있는지다.
bool HasFailed(const material::IrModule& module, const bake_material::BakeMaterialValues& values,
               Span<const bake_material::BakeScanTexture> textures, const material::IrTexture& slot,
               const ObjectHandle& texture) noexcept {
    for (const bake_material::BakeScanTexture& scanned : textures) {
        if (values.slotSources[scanned.slot] != bake_material::NoBakeTextureSource) {
            continue;
        }

        const material::IrTexture& other = module.Textures()[scanned.slot];
        const bool sameSlot = other.source == slot.source && other.id == slot.id;
        const bool sameTexture = !texture.IsNull() && texture == values.slotTextures[scanned.slot];
        if (sameSlot || sameTexture) {
            return true;
        }
    }

    return false;
}

// surface는 같은 재질을 표면으로 번역해 이미 해석한 기록이다(없으면 null). 거기서 알린 텍스처는
// 다시 알리지 않는다. 진단은 재질과 텍스처마다 하나다.
Result<void> ResolveRecord(TexturePass& pass, MaterialRecord& record,
                           const MaterialRecord* surface = nullptr) noexcept {
    ExtractState& state = pass.state;
    if (!record.values) {
        return Result<void>::Success();
    }

    bake_material::BakeMaterialValues& values = *record.values;
    const MaterialTranslationRecord& translation = *state.translations[record.translation];
    const material::IrModule& module = translation.translation.module;
    const usize slots = values.slotTextures.Size();
    if (auto sized = values.slotSources.TryResize(slots); !sized) {
        return sized;
    }

    if (auto sized = values.slotExtents.TryResize(slots); !sized) {
        return sized;
    }

    for (usize slot = 0; slot < slots; ++slot) {
        values.slotSources[slot] = bake_material::NoBakeTextureSource;
        values.slotExtents[slot] = material::MaterialTextureExtent{};
    }

    const Span<const bake_material::BakeScanTexture> textures = translation.scan.textures.View();
    for (usize index = 0; index < textures.Size(); ++index) {
        const bake_material::BakeScanTexture& texture = textures[index];
        auto check = CheckSlot(pass, record, module.Textures()[texture.slot],
                               values.slotTextures[texture.slot], texture.node);
        if (!check) {
            return Result<void>::Failure(check.Error());
        }

        if (check.Value().reason == 0) {
            const uint32 source = check.Value().source;
            values.slotSources[texture.slot] = source;
            values.slotExtents[texture.slot] = state.materialTextures[source].Extent();
            continue;
        }

        const material::IrTexture& slot = module.Textures()[texture.slot];
        const ObjectHandle& handle = values.slotTextures[texture.slot];
        if (HasFailed(module, values,
                      Span<const bake_material::BakeScanTexture>(textures.Data(), index), slot,
                      handle)) {
            continue;
        }

        if (surface != nullptr) {
            const MaterialTranslationRecord& base = *state.translations[surface->translation];
            if (HasFailed(base.translation.module, *surface->values, base.scan.textures.View(),
                          slot, handle)) {
                continue;
            }
        }

        if (auto added = AddMaterialDiagnostic(
                state, record, IgnisDiagnosticCode::MaterialTextureMissing,
                IgnisDiagnosticSeverity::Error, check.Value().Detail(), texture.node);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace extract_material_textures

Result<void> ResolveMaterialTextures(ExtractState& state) noexcept {
    extract_material_textures::TexturePass pass{state,
                                                HashMap<ObjectHandle, uint32>(state.allocator)};
    for (MaterialRecord& record : state.materials) {
        if (auto resolved = extract_material_textures::ResolveRecord(pass, record); !resolved) {
            return resolved;
        }
    }

    // sky 재질의 기록은 값이 있는 표면 조합마다 하나다.
    for (const MaterialRecord& surface : state.materials) {
        if (surface.skyMaterial == NoSkyMaterial) {
            continue;
        }

        if (auto resolved = extract_material_textures::ResolveRecord(
                pass, state.skyMaterials[surface.skyMaterial], &surface);
            !resolved) {
            return resolved;
        }
    }

    // 구름이 없으면 값도 없어 아무 일도 하지 않는다.
    return extract_material_textures::ResolveRecord(pass, state.cloudMaterial);
}

} // namespace rocks::bake_extract
