#include "BakeMaterialValueBuild.h"

#include "BakeMaterialConstantBlock.h"

#include <AssetRuntime/OutermostPackage.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/ParameterCollectionFlatten.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialTranslationLinker.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <Object/ObjectRegistry.h>

namespace rocks::bake_material_value_build {

namespace {

using bake_material::BakeMaterialCollection;
using bake_material::BakeMaterialValueInputs;
using bake_material::BakeMaterialValues;
using bake_material::BakeMaterialValueStatus;
using StatusResult = Result<BakeMaterialValueStatus>;

// 할당 실패는 추출을 멈추고, 그 밖의 실패는 조합 진단이다.
StatusResult FailWith(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory
               ? StatusResult::Failure(error)
               : StatusResult::Success(BakeMaterialValueStatus::LinkFailed);
}

// 번역 텍스처 slot의 텍스처다: 파라미터 slot은 override를 덮은 값, 없으면 번역의 기본 텍스처다.
// 번호 공간은 slot 종류가 정한다(sparse volume texture는 SVT 표 — MaterialSystem 6.14절 8항).
// 핸들은 패키지를 닫으면 죽으므로 에셋 id로 남긴다.
Result<void>
FillSlotTextures(const BakeMaterialValueInputs& inputs, Span<const material::IrTexture> slots,
                 const MaterialArtifactLinks& links, const MaterialReferenceTables& references,
                 Span<const ObjectHandle> parameterTextures, BakeMaterialValues& out) noexcept {
    for (usize slot = 0; slot < links.textures.Size(); ++slot) {
        ObjectHandle texture{};
        const uint32 parameter = links.textureParameters[slot];
        if (parameter != material::NoMaterialReference) {
            texture = parameterTextures[parameter];
        }

        if (texture.IsNull()) {
            const bool sparseVolume =
                slots[slot].kind == material::IrTextureKind::SparseVolumeTexture;
            texture = sparseVolume ? references.sparseVolumeTextures[links.textures[slot]]
                                   : references.textures[links.textures[slot]];
        }

        AssetId asset;
        if (!texture.IsNull()) {
            auto package = OutermostPackageId(*inputs.registry, inputs.access, texture);
            if (!package && package.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(package.Error());
            }

            asset = package ? package.Value() : AssetId{};
        }

        if (auto pushed = out.slotTextures.TryPushBack(asset); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 번역 컬렉션마다 에셋의 기본값을 펼친다. layout 크기가 번역과 다르면 CorruptData다(번역 뒤 에셋이
// 바뀐 경우 — 한 추출 안에서는 없다).
Result<void> FillCollections(Allocator& allocator, const BakeMaterialValueInputs& inputs,
                             const MaterialArtifactLinks& links,
                             const MaterialReferenceTables& references,
                             BakeMaterialValues& out) noexcept {
    const Span<const material::IrCollection> collections = inputs.module->Collections();
    FlattenedParameterCollection flat(allocator);
    for (usize index = 0; index < collections.Size(); ++index) {
        const ObjectHandle object = references.collections[links.collections[index]];
        if (auto done = FlattenParameterCollection(*inputs.registry, inputs.access, object, flat);
            !done) {
            return done;
        }

        if (flat.vectors.Size() != collections[index].vectors) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const BakeMaterialCollection entry{collections[index].asset,
                                           static_cast<uint32>(out.collectionVectors.Size()),
                                           collections[index].vectors};
        if (auto pushed = out.collections.TryPushBack(entry); !pushed) {
            return pushed;
        }

        if (auto appended = out.collectionVectors.TryAppend(flat.vectors.View()); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace rocks::bake_material_value_build

namespace rocks::bake_material {

Result<BakeMaterialValueStatus> BuildBakeMaterialValues(Allocator& allocator,
                                                        const BakeMaterialValueInputs& inputs,
                                                        BakeMaterialValues& out) noexcept {
    using namespace bake_material_value_build;
    out.parameters.Clear();
    out.program.floatVectors = 0;
    out.program.constants.Clear();
    out.program.program.Clear();
    out.program.parameters.Clear();
    out.program.textures.Clear();
    out.constants.Clear();
    out.slotTextures.Clear();
    out.slotSources.Clear();
    out.slotExtents.Clear();
    out.collections.Clear();
    out.collectionVectors.Clear();
    out.overriddenProfile = AssetId{};

    ObjectRegistry& registry = *inputs.registry;
    const MaterialReferenceTables& references = inputs.prepared->References();
    // 쿠킹과 같은 표와 연결이다. subsurface profile 행은 늘 기본 행이라(IGD53) 단계는 잇지 않는다
    // (MakeBakeMaterialConstants가 기본 profile로 잇는다).
    MaterialTranslationLinkSource source;
    source.origins = inputs.module->ParameterOrigins();
    source.parameters = inputs.module->Parameters();
    source.textures = inputs.module->Textures();
    source.collections = inputs.module->Collections();
    MaterialTranslationLinker linker(allocator,
                                     inputs.prepared->LinkInputs(*inputs.catalog, inputs.asset));
    if (auto added = linker.AddOrigins(source.origins); !added) {
        return FailWith(added.Error());
    }

    Array<material::MaterialParameterInfo> table(allocator);
    auto conflict = linker.Finish(*registry.Names(), table);
    if (!conflict) {
        return FailWith(conflict.Error());
    }

    if (conflict.Value()) {
        return StatusResult::Success(BakeMaterialValueStatus::ParameterConflict);
    }

    auto links = linker.Link(source);
    if (!links) {
        return FailWith(links.Error());
    }

    Array<ObjectHandle> parameterTextures(allocator);
    if (auto applied = ApplyMaterialInstanceOverrides(
            registry, inputs.access, inputs.representative, table.View(), references,
            out.parameters, parameterTextures);
        !applied) {
        return FailWith(applied.Error());
    }

    if (auto made =
            MakeBakeMaterialConstants(allocator, *inputs.module, links.Value(), out.program);
        !made) {
        return FailWith(made.Error());
    }

    if (auto filled = FillSlotTextures(inputs, source.textures, links.Value(), references,
                                       parameterTextures.View(), out);
        !filled) {
        return FailWith(filled.Error());
    }

    if (auto filled = FillCollections(allocator, inputs, links.Value(), references, out); !filled) {
        return FailWith(filled.Error());
    }

    auto profile =
        ResolveMaterialSubsurfaceProfileOverride(registry, inputs.access, inputs.representative);
    if (!profile) {
        return FailWith(profile.Error());
    }

    if (!profile.Value().IsNull()) {
        auto asset = OutermostPackageId(registry, inputs.access, profile.Value());
        if (!asset) {
            return FailWith(asset.Error());
        }

        out.overriddenProfile = asset.Value();
    }

    return StatusResult::Success(BakeMaterialValueStatus::Ready);
}

} // namespace rocks::bake_material
