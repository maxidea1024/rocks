#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceTextureCheck.h"

#include "../Parameters/MaterialParameterList.h"
#include "MaterialInstanceAssets.h"
#include "MaterialInstanceRow.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>
#include <MaterialCompiler/MaterialTextureFacts.h>
#include <MaterialCompiler/MaterialTextureSamplerType.h>
#include <MaterialCook/ReadMaterialTextureFacts.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::editor {

namespace {

using material::IrTextureKind;
using material::MaterialTextureFacts;
using material::SamplerType;

constexpr StringView TextureField = "texture";
constexpr StringView TextureIdField = "assetId";
constexpr StringView SamplerTypeField = "samplerType";

constexpr TextLiteral UnusableText =
    Loc("MaterialEditor.Instance.Texture.Unusable",
        "This texture is missing or cannot be used in a material.");
constexpr TextLiteral WrongKindText =
    Loc("MaterialEditor.Instance.Texture.WrongKind",
        "This parameter needs a {Needed}, but the texture is a {Found}.");
constexpr TextLiteral NeedsVirtualText =
    Loc("MaterialEditor.Instance.Texture.NeedsVirtual",
        "This parameter needs a texture with Virtual Texture Streaming on.");
constexpr TextLiteral NeedsNonVirtualText =
    Loc("MaterialEditor.Instance.Texture.NeedsNonVirtual",
        "This parameter needs a texture with Virtual Texture Streaming off.");
constexpr TextLiteral SamplerTypeText =
    Loc("MaterialEditor.Instance.Texture.SamplerType",
        "The material samples this texture as {Sampler}, but its settings are for {Texture}.");
constexpr TextLiteral SrgbText = Loc("MaterialEditor.Instance.Texture.Srgb",
                                     "Turn off sRGB in this texture to sample it as {Sampler}.");

// 파라미터 노드가 텍스처를 읽는 방법이다.
struct TextureNeeds {
    AssetId original{};
    SamplerType sampler = SamplerType::Color;
};

bool IsVirtualSampler(SamplerType type) noexcept {
    return type >= SamplerType::VirtualColor && type <= SamplerType::VirtualLinearGrayscale;
}

// UE의 클래스 이름이 아니라 에셋의 종류 이름이다.
StringView KindName(IrTextureKind kind) noexcept {
    switch (kind) {
    case IrTextureKind::Texture2D:
        return "Texture 2D";
    case IrTextureKind::TextureCube:
        return "Texture Cube";
    case IrTextureKind::Texture2DArray:
        return "Texture 2D Array";
    case IrTextureKind::TextureCubeArray:
        return "Texture Cube Array";
    case IrTextureKind::Texture3D:
        return "Volume Texture";
    case IrTextureKind::External:
        return "External Texture";
    case IrTextureKind::SparseVolumeTexture:
        return "Sparse Volume Texture";
    case IrTextureKind::RuntimeVirtualTexture:
        return "Runtime Virtual Texture";
    case IrTextureKind::None:
        break;
    }

    return {};
}

// 노드의 속성을 읽는다. 샘플러 종류가 없는 노드거나 속성이 깨졌으면 비었다.
Optional<TextureNeeds> ReadNeeds(const material::MaterialNodeCatalog& catalog,
                                 const MaterialInstanceRow& row) noexcept {
    const material::MaterialNodeDefinition* definition = catalog.Find(row.parameter.nodeType);
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return {};
    }

    const TypeSchema& schema = definition->propertiesSchema();
    if (!HasMaterialNodeField(schema, SamplerTypeField) ||
        !HasMaterialNodeField(schema, TextureField)) {
        return {};
    }

    SystemAllocator scratch;
    auto reader =
        nodegraph::NodePropertyReader::Open(scratch, row.parameter.properties.View(), schema);
    if (!reader) {
        return {};
    }

    const auto sampler = reader.Value().ReadInteger(SamplerTypeField, 0);
    auto reference = reader.Value().OpenStruct(
        TextureField, GeneratedType<material::MaterialAssetReference>::Schema());
    if (!sampler || !reference || sampler.Value() < 0 ||
        sampler.Value() > static_cast<int64>(SamplerType::VirtualLinearGrayscale)) {
        return {};
    }

    const auto original = reference.Value().ReadGuid(TextureIdField, Guid{});
    return original ? Optional<TextureNeeds>(
                          TextureNeeds{.original = AssetId{original.Value()},
                                       .sampler = static_cast<SamplerType>(sampler.Value())})
                    : Optional<TextureNeeds>();
}

// texture의 사실이다. 열지 못하거나 머티리얼에 쓸 수 없는 에셋이면 비었다.
Optional<MaterialTextureFacts> ReadFacts(EditorPackageSet& packages, AssetId texture) noexcept {
    const auto object = OpenMaterialAsset(packages, texture);
    if (!object || object.Value().IsNull()) {
        return {};
    }

    MaterialTextureFacts facts;
    const auto read = ReadMaterialTextureFacts(packages.Registry(), packages.Access(),
                                               texture.value, object.Value(), facts);
    return read && read.Value() ? Optional<MaterialTextureFacts>(facts)
                                : Optional<MaterialTextureFacts>();
}

MaterialTextureFinding Compare(const TextureNeeds& needs, const MaterialTextureFacts& facts,
                               const Optional<MaterialTextureFacts>& original) noexcept {
    MaterialTextureFinding found{.kind = facts.kind,
                                 .sampler = needs.sampler,
                                 .textureSampler = MaterialTextureSamplerType(facts)};
    // 셰이더는 노드의 처음 텍스처로 종류를 정한다.
    if (original && original->kind != facts.kind) {
        found.problem = MaterialTextureProblem::WrongKind;
        found.neededKind = original->kind;
    } else if (IsVirtualSampler(needs.sampler) && !facts.virtualTexture) {
        found.problem = MaterialTextureProblem::NeedsVirtual;
    } else if (!IsVirtualSampler(needs.sampler) && IsVirtualSampler(found.textureSampler)) {
        // Data처럼 가상 텍스처인지를 가리지 않는 종류도 있어 종류로 견준다.
        found.problem = MaterialTextureProblem::NeedsNonVirtual;
    } else if (found.textureSampler != needs.sampler) {
        found.problem = MaterialTextureProblem::SamplerType;
    } else if (facts.srgb &&
               (needs.sampler == SamplerType::Normal || needs.sampler == SamplerType::Masks)) {
        found.problem = MaterialTextureProblem::Srgb;
    }

    return found.problem == MaterialTextureProblem::None ? MaterialTextureFinding{} : found;
}

} // namespace

Result<MaterialTextureFinding>
CheckMaterialInstanceTexture(EditorPackageSet& packages,
                             const material::MaterialNodeCatalog& catalog,
                             const MaterialInstanceRow& row, Array<AssetId>& used) noexcept {
    using FindingResult = Result<MaterialTextureFinding>;
    const AssetId texture{row.own.value.asset};
    if (row.cell != MaterialInstanceCell::Texture || texture.IsNull()) {
        return FindingResult::Success({});
    }

    const Optional<TextureNeeds> needs = ReadNeeds(catalog, row);
    if (!needs) {
        return FindingResult::Success({});
    }

    const AssetId read[] = {texture, needs->original};
    for (const AssetId& asset : read) {
        if (asset.IsNull() || used.Contains(asset)) {
            continue;
        }

        if (auto added = used.TryPushBack(asset); !added) {
            return FindingResult::Failure(added.Error());
        }
    }

    const Optional<MaterialTextureFacts> facts = ReadFacts(packages, texture);
    if (!facts) {
        return FindingResult::Success({.problem = MaterialTextureProblem::Unusable});
    }

    const Optional<MaterialTextureFacts> original =
        needs->original.IsNull()     ? Optional<MaterialTextureFacts>()
        : needs->original == texture ? facts
                                     : ReadFacts(packages, needs->original);
    return FindingResult::Success(Compare(*needs, *facts, original));
}

Text DescribeMaterialTextureFinding(const MaterialTextureFinding& finding) noexcept {
    switch (finding.problem) {
    case MaterialTextureProblem::Unusable:
        return Text(UnusableText);
    case MaterialTextureProblem::WrongKind:
        return Text::Format(Text(WrongKindText),
                            {{"Needed", Text::FromValue(KindName(finding.neededKind))},
                             {"Found", Text::FromValue(KindName(finding.kind))}});
    case MaterialTextureProblem::NeedsVirtual:
        return Text(NeedsVirtualText);
    case MaterialTextureProblem::NeedsNonVirtual:
        return Text(NeedsNonVirtualText);
    case MaterialTextureProblem::SamplerType:
        return Text::Format(
            Text(SamplerTypeText),
            {{"Sampler", Text::FromValue(material::SamplerTypeDisplayName(finding.sampler))},
             {"Texture",
              Text::FromValue(material::SamplerTypeDisplayName(finding.textureSampler))}});
    case MaterialTextureProblem::Srgb:
        return Text::Format(
            Text(SrgbText),
            {{"Sampler", Text::FromValue(material::SamplerTypeDisplayName(finding.sampler))}});
    case MaterialTextureProblem::None:
        break;
    }

    return Text();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
