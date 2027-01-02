#include "PlantBarkMaterial.h"

#include "PlantAssetAccess.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Material/MaterialInstance.generated.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialInstanceParameterList.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>

namespace rocks::plant {

namespace {

struct BarkAlias {
    PlantBarkChannel channel;
    StringView name;
};

// 소문자이고 빈칸과 밑줄과 줄표가 없다.
constexpr BarkAlias BarkAliases[] = {
    {PlantBarkChannel::BaseColor, "basecolor"},
    {PlantBarkChannel::BaseColor, "albedo"},
    {PlantBarkChannel::BaseColor, "alb"},
    {PlantBarkChannel::BaseColor, "diffuse"},
    {PlantBarkChannel::BaseColor, "col"},
    {PlantBarkChannel::BaseColor, "color"},
    {PlantBarkChannel::AmbientOcclusion, "ao"},
    {PlantBarkChannel::AmbientOcclusion, "ambientocclusion"},
    {PlantBarkChannel::AmbientOcclusion, "occlusion"},
    {PlantBarkChannel::AmbientOcclusion, "occ"},
    {PlantBarkChannel::Normal, "normal"},
    {PlantBarkChannel::Normal, "norm"},
    {PlantBarkChannel::Normal, "nor"},
    {PlantBarkChannel::Displacement, "displacement"},
    {PlantBarkChannel::Displacement, "disp"},
    {PlantBarkChannel::Displacement, "height"},
    {PlantBarkChannel::Bump, "bump"},
    {PlantBarkChannel::Bump, "bum"},
    {PlantBarkChannel::Cavity, "cavity"},
    {PlantBarkChannel::Cavity, "cav"},
    {PlantBarkChannel::Gloss, "gloss"},
    {PlantBarkChannel::Gloss, "gls"},
    {PlantBarkChannel::Roughness, "roughness"},
    {PlantBarkChannel::Roughness, "rough"},
    {PlantBarkChannel::Specular, "specular"},
    {PlantBarkChannel::Specular, "spec"},
};

// name에서 빈칸과 밑줄과 줄표를 빼고 소문자로 바꾸면 alias인지다.
bool IsBarkAlias(StringView name, StringView alias) noexcept {
    usize matched = 0;
    for (usize at = 0; at < name.ByteCount(); ++at) {
        char letter = name.Data()[at];
        if (letter == ' ' || letter == '_' || letter == '-') {
            continue;
        }

        letter = letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
        if (matched == alias.ByteCount() || alias.Data()[matched] != letter) {
            return false;
        }

        ++matched;
    }

    return matched == alias.ByteCount();
}

} // namespace

bool IsPlantBarkParameter(StringView parameter, PlantBarkChannel channel,
                          StringView customName) noexcept {
    if (channel == PlantBarkChannel::Custom) {
        return parameter == customName;
    }

    for (const BarkAlias& alias : BarkAliases) {
        if (alias.channel == channel && IsBarkAlias(parameter, alias.name)) {
            return true;
        }
    }

    return false;
}

Result<void> PlantBarkMaterial::Open(const SoftObjectRef<MaterialInstance>& material) noexcept {
    auto object = OpenPlantAsset(packages_, material);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    material_ = object.Value();
    parameters_.Clear();
    Allocator& allocator = parameters_.GetAllocator();
    ObjectRegistry& registry = packages_.Registry();
    MaterialCookCatalog catalog(allocator, *registry.Names());
    if (auto ready = catalog.Initialize(); !ready) {
        return ready;
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(packages_, opens);
    const MaterialCookGatherContext gather{.registry = &registry,
                                           .access = packages_.Access(),
                                           .opener = &opener,
                                           .nodes = &catalog.Nodes()};
    Array<MaterialInstanceParameter> listed(allocator);
    if (auto step = ListMaterialInstanceParameters(gather, catalog, nullptr, material_, listed);
        !step) {
        return step;
    }

    for (MaterialInstanceParameter& parameter : listed) {
        if (parameter.type != material::MaterialParameterType::Texture) {
            continue;
        }

        if (auto added = parameters_.TryPushBack(Move(parameter)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<AssetId> PlantBarkMaterial::Shown(const MaterialInstanceParameter& parameter) noexcept {
    ObjectRegistry& registry = packages_.Registry();
    MaterialParameterValue value;
    auto read = ReadPlantAsset<MaterialInstance>(
        registry, packages_.Access(), material_, [&](const MaterialInstance& instance) noexcept {
            auto found = FindMaterialParameterOverride(registry, packages_.Access(), instance,
                                                       parameter, value);
            return found ? Result<void>::Success() : Result<void>::Failure(found.Error());
        });
    return read ? Result<AssetId>::Success(AssetId{value.asset})
                : Result<AssetId>::Failure(read.Error());
}

Result<void> PlantBarkMaterial::Show(const MaterialInstanceParameter& parameter, AssetId texture,
                                     ObjectHandle object) noexcept {
    MaterialParameterValue value;
    value.asset = texture.value;
    auto changed = SetMaterialParameterOverride(packages_.Registry(), packages_.Access(), material_,
                                                parameter, value, object);
    return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
}

} // namespace rocks::plant
