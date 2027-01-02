#include "MaterialCookLog.h"
#include "MaterialCookParameterTable.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Material/MaterialReferenceTables.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialTranslationLinker.h>
#include <MaterialSchema/MaterialAssetReferenceRole.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/MaterialReferenceIndex.h>

// 번역의 파라미터 표와 표 번호 연결이다(Docs/Design/MaterialSystem 12.8절 MS3d3, Docs/Design/Ignis
// 결정 IGD55).
namespace rocks {

namespace material_translation_linker_file {

namespace {

// 참조 번호 공간 종류다.
enum class LinkTable : uint8 {
    Textures,
    Collections,
    SubsurfaceProfiles,
    SparseVolumeTextures,
    VirtualTextures,
    ToonProfiles,
    SpecularProfiles,
    PhysicalMaterials
};

// role이 table의 참조인가(텍스처는 Texture·CurveAtlas, 컬렉션은 Collection, profile은
// SubsurfaceProfile, SVT는 SparseVolumeTexture, toon·specular profile은 ToonProfile·
// SpecularProfile, 물리 재질은 PhysicalMaterial 역할).
bool InLinkTable(material::MaterialAssetReferenceRole role, LinkTable table) noexcept {
    switch (table) {
    case LinkTable::Textures:
        return role == material::MaterialAssetReferenceRole::Texture ||
               role == material::MaterialAssetReferenceRole::CurveAtlas;
    case LinkTable::Collections:
        return role == material::MaterialAssetReferenceRole::Collection;
    case LinkTable::SubsurfaceProfiles:
        return role == material::MaterialAssetReferenceRole::SubsurfaceProfile;
    case LinkTable::SparseVolumeTextures:
        return role == material::MaterialAssetReferenceRole::SparseVolumeTexture;
    case LinkTable::VirtualTextures:
        return role == material::MaterialAssetReferenceRole::VirtualTexture;
    case LinkTable::ToonProfiles:
        return role == material::MaterialAssetReferenceRole::ToonProfile;
    case LinkTable::SpecularProfiles:
        return role == material::MaterialAssetReferenceRole::SpecularProfile;
    case LinkTable::PhysicalMaterials:
        return role == material::MaterialAssetReferenceRole::PhysicalMaterial;
    }

    return false;
}

// 모은 참조의 AssetId → 참조 필드 번호다(table 역할 — 없으면 NoMaterialReference).
uint32 ReferenceIndex(const MaterialTranslationLinkInputs& inputs, Span<const ObjectHandle> field,
                      Guid asset, LinkTable table) noexcept {
    for (const MaterialCookReference& reference : inputs.sources->References()) {
        if (!InLinkTable(reference.role, table) || !(reference.asset.value == asset) ||
            reference.object.IsNull()) {
            continue;
        }

        for (usize index = 0; index < field.Size(); ++index) {
            if (field[index] == reference.object) {
                return static_cast<uint32>(index);
            }
        }
    }

    return material::NoMaterialReference;
}

// 텍스처 slot 종류의 테이블이다.
LinkTable TextureTable(material::IrTextureKind kind) noexcept {
    if (kind == material::IrTextureKind::SparseVolumeTexture) {
        return LinkTable::SparseVolumeTextures;
    }

    return kind == material::IrTextureKind::RuntimeVirtualTexture ? LinkTable::VirtualTextures
                                                                  : LinkTable::Textures;
}

// 텍스처 파라미터 종류의 테이블이다.
LinkTable TextureTable(material::MaterialParameterType type) noexcept {
    if (type == material::MaterialParameterType::SparseVolumeTexture) {
        return LinkTable::SparseVolumeTextures;
    }

    return type == material::MaterialParameterType::RuntimeVirtualTexture
               ? LinkTable::VirtualTextures
               : LinkTable::Textures;
}

// 텍스처 asset의 번호다. 번호 공간은 종류가 정한다(MaterialSystem 6.14절 2항).
uint32 TextureReferenceIndex(const MaterialTranslationLinkInputs& inputs, LinkTable table,
                             Guid asset) noexcept {
    const MaterialReferenceTables& references = *inputs.references;
    const Array<ObjectHandle>& field =
        table == LinkTable::SparseVolumeTextures ? references.sparseVolumeTextures
        : table == LinkTable::VirtualTextures    ? references.virtualTextures
                                                 : references.textures;
    return ReferenceIndex(inputs, field.View(), asset, table);
}

// 정체의 출처다(정체 순 — 이진 탐색). 없으면 null이다.
const material::IrParameterOrigin* FindOrigin(Span<const material::IrParameterOrigin> origins,
                                              Guid identity) noexcept {
    usize low = 0;
    usize high = origins.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const Guid at = origins[middle].identity;
        if (at == identity) {
            return &origins[middle];
        }

        if (GuidLess(at, identity)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return nullptr;
}

// 노드마다 profile이 따로인 연산 op의 단계마다 field 번호를 links에 더한다. null은 profile이 없는
// 노드라 none이 된다. subsurface profile과 달리 첫 profile로 바꾸지 않는다(UE 상수 0 — ToonShading
// 4.2절, LayeredSurface 12.3절). label은 오류 문구의 종류 이름이다.
Result<void> LinkNodeProfiles(const MaterialTranslationLinkInputs& inputs,
                              Span<const material::IrValue> steps, material::IrOp op,
                              Span<const ObjectHandle> field, LinkTable table, uint64 none,
                              StringView label, Array<uint32>& links) noexcept {
    links.Clear();
    for (const material::IrValue& step : steps) {
        if (step.op != op) {
            continue;
        }

        const Guid profile{step.immediate[0], step.immediate[1]};
        uint32 index = static_cast<uint32>(none);
        if (!(profile == Guid{})) {
            index = ReferenceIndex(inputs, field, profile, table);
            if (index == material::NoMaterialReference) {
                Log::Error(LogMaterialCook,
                           "Material {Asset}: {Kind} profile {Profile} is not in the material's "
                           "profile list",
                           inputs.asset, label, AssetId{profile});
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        if (auto pushed = links.TryPushBack(index); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// collection을 번역할 때 쓴 layout이다. 없거나 float4 수가 다르면 null이다.
const material::MaterialCollectionLayout*
CollectionLayout(const MaterialTranslationLinkInputs& inputs,
                 const material::IrCollection& collection) noexcept {
    for (const material::MaterialCollectionLayout& layout : inputs.sources->Collections()) {
        if (layout.asset == collection.asset) {
            return layout.vectors == collection.vectors ? &layout : nullptr;
        }
    }

    return nullptr;
}

detail::ParameterTableInputs TableInputs(const MaterialTranslationLinkInputs& inputs) noexcept {
    return detail::ParameterTableInputs{inputs.catalog, inputs.root, inputs.rootAsset,
                                        inputs.sources};
}

} // namespace

} // namespace material_translation_linker_file

MaterialTranslationLinker::MaterialTranslationLinker(
    Allocator& allocator, const MaterialTranslationLinkInputs& inputs) noexcept
    : allocator_(&allocator), inputs_(inputs), parameterLinks_(allocator), textureLinks_(allocator),
      textureParameterLinks_(allocator), collectionLinks_(allocator), collectionLayouts_(allocator),
      profileLinks_(allocator), toonProfileLinks_(allocator), specularProfileLinks_(allocator),
      physicalMaterialLinks_(allocator) {
}

MaterialTranslationLinker::~MaterialTranslationLinker() = default;

Result<void> MaterialTranslationLinker::EnsureTable() noexcept {
    if (table_) {
        return Result<void>::Success();
    }

    if (inputs_.catalog == nullptr || inputs_.root == nullptr || inputs_.sources == nullptr ||
        inputs_.references == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<detail::ParameterTable>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    table_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void>
MaterialTranslationLinker::AddOrigins(Span<const material::IrParameterOrigin> origins) noexcept {
    if (finished_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = EnsureTable(); !ready) {
        return ready;
    }

    const detail::ParameterTableInputs table =
        material_translation_linker_file::TableInputs(inputs_);
    for (const material::IrParameterOrigin& origin : origins) {
        auto added = table_->AddOrigin(table, origin);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        conflict_ = conflict_ || added.Value();
    }

    return Result<void>::Success();
}

Result<bool>
MaterialTranslationLinker::Finish(NamePool& names,
                                  Array<material::MaterialParameterInfo>& parameters) noexcept {
    using namespace material_translation_linker_file;
    if (finished_) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = EnsureTable(); !ready) {
        return Result<bool>::Failure(ready.Error());
    }

    if (!inputs_.translatedOnly) {
        auto primitive = table_->AddPrimitiveData(TableInputs(inputs_));
        if (!primitive) {
            return Result<bool>::Failure(primitive.Error());
        }

        conflict_ = conflict_ || primitive.Value();
    }

    // 칠 layer weight가 만든 파라미터와 이름이 같은 파라미터도 충돌이다(지형 14.6.2절).
    conflict_ = conflict_ || table_->HasReservedName(TableInputs(inputs_));
    if (conflict_) {
        return Result<bool>::Success(true);
    }

    const auto textureIndex = [this](material::MaterialParameterType type, Guid asset) noexcept {
        return TextureReferenceIndex(inputs_, TextureTable(type), asset);
    };
    if (auto emitted = table_->Emit(names, textureIndex, parameters); !emitted) {
        return Result<bool>::Failure(emitted.Error());
    }

    finished_ = true;
    return Result<bool>::Success(false);
}

uint32 MaterialTranslationLinker::ParameterIndex(const MaterialTranslationLinkSource& source,
                                                 Guid identity) const noexcept {
    using namespace material_translation_linker_file;
    const material::IrParameterOrigin* origin = FindOrigin(source.origins, identity);
    return origin != nullptr ? table_->IndexOf(TableInputs(inputs_), *origin)
                             : material::NoMaterialReference;
}

Result<void>
MaterialTranslationLinker::LinkParameters(const MaterialTranslationLinkSource& source) noexcept {
    parameterLinks_.Clear();
    for (const material::IrParameter& parameter : source.parameters) {
        const uint32 index = ParameterIndex(source, parameter.id);
        if (index == material::NoMaterialReference) {
            Log::Error(LogMaterialCook,
                       "Material {Asset}: IR parameter {Parameter} has no parameter table entry",
                       inputs_.asset, parameter.id);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = parameterLinks_.TryPushBack(index); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void>
MaterialTranslationLinker::LinkTextures(const MaterialTranslationLinkSource& source) noexcept {
    using namespace material_translation_linker_file;
    textureLinks_.Clear();
    textureParameterLinks_.Clear();
    for (const material::IrTexture& slot : source.textures) {
        uint32 parameter = material::NoMaterialReference;
        Guid textureAsset = slot.id;
        if (slot.source == material::IrTextureSource::Parameter) {
            parameter = ParameterIndex(source, slot.id);
            if (parameter == material::NoMaterialReference) {
                Log::Error(LogMaterialCook,
                           "Material {Asset}: texture parameter {Parameter} has no parameter "
                           "table entry",
                           inputs_.asset, slot.id);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            textureAsset = table_->DefaultTexture(parameter);
        }

        const LinkTable table = TextureTable(slot.kind);
        const uint32 texture = TextureReferenceIndex(inputs_, table, textureAsset);
        if (texture == material::NoMaterialReference) {
            Log::Error(LogMaterialCook,
                       "Material {Asset}: texture {Texture} of slot {Slot} is not in the "
                       "material's referenced {Table}",
                       inputs_.asset, textureAsset, slot.id,
                       table == LinkTable::SparseVolumeTextures ? "sparse volume textures"
                       : table == LinkTable::VirtualTextures    ? "virtual textures"
                                                                : "textures");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = textureParameterLinks_.TryPushBack(parameter); !pushed) {
            return pushed;
        }

        if (auto pushed = textureLinks_.TryPushBack(texture); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void>
MaterialTranslationLinker::LinkCollections(const MaterialTranslationLinkSource& source) noexcept {
    using namespace material_translation_linker_file;
    collectionLinks_.Clear();
    collectionLayouts_.Clear();
    for (const material::IrCollection& collection : source.collections) {
        const uint32 index = ReferenceIndex(inputs_, inputs_.references->collections.View(),
                                            collection.asset, LinkTable::Collections);
        if (index == material::NoMaterialReference) {
            Log::Error(LogMaterialCook,
                       "Material {Asset}: parameter collection {Collection} is not in the "
                       "material's parameter collections",
                       inputs_.asset, AssetId{collection.asset});
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 번역이 쓴 layout이다(모은 참조가 번역의 입력이다).
        const material::MaterialCollectionLayout* const layout =
            CollectionLayout(inputs_, collection);
        if (layout == nullptr) {
            Log::Error(LogMaterialCook,
                       "Material {Asset}: the layout of parameter collection {Collection} is not "
                       "the one the translation used",
                       inputs_.asset, AssetId{collection.asset});
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = collectionLayouts_.TryPushBack(
                material::MaterialCollectionSignature(layout->entries, layout->vectors));
            !pushed) {
            return pushed;
        }

        if (auto pushed = collectionLinks_.TryPushBack(index); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void>
MaterialTranslationLinker::LinkProfiles(const MaterialTranslationLinkSource& source) noexcept {
    using namespace material_translation_linker_file;
    profileLinks_.Clear();
    // SubsurfaceProfile 단계마다 주인 profile 번호다(Renderer 32.6.5절). null(머티리얼 기본)은 단계
    // 순 첫 profile, 그것도 없으면 기본 행이다.
    Guid defaultProfile{};
    for (const material::IrValue& step : source.steps) {
        const Guid profile{step.immediate[0], step.immediate[1]};
        if (step.op == material::IrOp::SubsurfaceProfile && !(profile == Guid{})) {
            defaultProfile = profile;
            break;
        }
    }

    for (const material::IrValue& step : source.steps) {
        if (step.op != material::IrOp::SubsurfaceProfile) {
            continue;
        }

        Guid profile{step.immediate[0], step.immediate[1]};
        profile = profile == Guid{} ? defaultProfile : profile;
        uint32 index = static_cast<uint32>(material::DefaultSubsurfaceProfileReference);
        if (!(profile == Guid{})) {
            index = ReferenceIndex(inputs_, inputs_.references->subsurfaceProfiles.View(), profile,
                                   LinkTable::SubsurfaceProfiles);
            if (index == material::NoMaterialReference) {
                Log::Error(LogMaterialCook,
                           "Material {Asset}: subsurface profile {Profile} is not in the "
                           "material's subsurface profiles",
                           inputs_.asset, AssetId{profile});
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        if (auto pushed = profileLinks_.TryPushBack(index); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void>
MaterialTranslationLinker::LinkToonProfiles(const MaterialTranslationLinkSource& source) noexcept {
    using namespace material_translation_linker_file;
    return LinkNodeProfiles(inputs_, source.steps, material::IrOp::ToonProfile,
                            inputs_.references->toonProfiles.View(), LinkTable::ToonProfiles,
                            material::DefaultToonProfileReference, "toon", toonProfileLinks_);
}

Result<void> MaterialTranslationLinker::LinkSpecularProfiles(
    const MaterialTranslationLinkSource& source) noexcept {
    using namespace material_translation_linker_file;
    return LinkNodeProfiles(inputs_, source.steps, material::IrOp::SpecularProfile,
                            inputs_.references->specularProfiles.View(),
                            LinkTable::SpecularProfiles, material::DefaultSpecularProfileReference,
                            "specular", specularProfileLinks_);
}

Result<void> MaterialTranslationLinker::LinkPhysicalMaterials(
    const MaterialTranslationLinkSource& source) noexcept {
    using namespace material_translation_linker_file;
    physicalMaterialLinks_.Clear();
    for (const Guid asset : source.physicalMaterialOutputs) {
        const uint32 index = ReferenceIndex(inputs_, inputs_.references->physicalMaterials.View(),
                                            asset, LinkTable::PhysicalMaterials);
        if (index == material::NoMaterialReference) {
            Log::Error(LogMaterialCook,
                       "Material {Asset}: physical material {PhysicalMaterial} is not in the "
                       "material's referenced physical materials",
                       inputs_.asset, AssetId{asset});
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = physicalMaterialLinks_.TryPushBack(index); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<MaterialArtifactLinks>
MaterialTranslationLinker::Link(const MaterialTranslationLinkSource& source) noexcept {
    using LinkResult = Result<MaterialArtifactLinks>;
    if (!finished_) {
        return LinkResult::Failure(ErrorCode::InvalidArgument);
    }

    if (auto linked = LinkParameters(source); !linked) {
        return LinkResult::Failure(linked.Error());
    }

    if (auto linked = LinkTextures(source); !linked) {
        return LinkResult::Failure(linked.Error());
    }

    if (auto linked = LinkCollections(source); !linked) {
        return LinkResult::Failure(linked.Error());
    }

    if (auto linked = LinkProfiles(source); !linked) {
        return LinkResult::Failure(linked.Error());
    }

    if (auto linked = LinkToonProfiles(source); !linked) {
        return LinkResult::Failure(linked.Error());
    }

    if (auto linked = LinkSpecularProfiles(source); !linked) {
        return LinkResult::Failure(linked.Error());
    }

    if (auto linked = LinkPhysicalMaterials(source); !linked) {
        return LinkResult::Failure(linked.Error());
    }

    MaterialArtifactLinks links;
    links.parameters = parameterLinks_.View();
    links.textures = textureLinks_.View();
    links.textureParameters = textureParameterLinks_.View();
    links.collections = collectionLinks_.View();
    links.collectionLayouts = collectionLayouts_.View();
    links.subsurfaceProfiles = profileLinks_.View();
    links.toonProfiles = toonProfileLinks_.View();
    links.specularProfiles = specularProfileLinks_.View();
    links.physicalMaterialOutputs = physicalMaterialLinks_.View();
    return LinkResult::Success(links);
}

} // namespace rocks
