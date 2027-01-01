#include <Plume/PlumeRendererMaterialAccess.h>

#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <Plume/PlumeSpriteRendererProperties.h>

namespace rocks {

bool PlumeSingleMaterialOf(const PlumeRendererProperties& properties,
                           PlumeSingleMaterialFields& out) noexcept {
    out = PlumeSingleMaterialFields{};
    if (const PlumeSpriteRendererProperties* sprite = properties.AsSprite()) {
        out.material = &sprite->material;
        out.userBinding = &sprite->materialUserParamBinding;
        out.parameters = &sprite->materialParameters;
        return true;
    }

    if (const PlumeRibbonRendererProperties* ribbon = properties.AsRibbon()) {
        out.material = &ribbon->material;
        out.userBinding = &ribbon->materialUserParamBinding;
        out.parameters = &ribbon->materialParameters;
        out.ribbon = true;
        return true;
    }

    return false;
}

ObjectRef<MaterialBase>* PlumeSingleMaterialRefOf(PlumeRendererProperties& properties) noexcept {
    // As* 는 자기 객체를 돌려주므로 같은 객체의 쓰기 참조로 되돌린다.
    if (properties.AsSprite() != nullptr) {
        return &static_cast<PlumeSpriteRendererProperties&>(properties).material;
    }

    if (properties.AsRibbon() != nullptr) {
        return &static_cast<PlumeRibbonRendererProperties&>(properties).material;
    }

    return nullptr;
}

const PlumeRendererMaterialParameters*
PlumeRendererMaterialParametersOf(const PlumeRendererProperties& properties) noexcept {
    if (const PlumeSpriteRendererProperties* sprite = properties.AsSprite()) {
        return &sprite->materialParameters;
    }

    if (const PlumeRibbonRendererProperties* ribbon = properties.AsRibbon()) {
        return &ribbon->materialParameters;
    }

    if (const PlumeMeshRendererProperties* mesh = properties.AsMesh()) {
        return &mesh->materialParameters;
    }

    return nullptr;
}

PlumeRendererMaterialParameters*
PlumeRendererMaterialParametersOf(PlumeRendererProperties& properties) noexcept {
    if (properties.AsSprite() != nullptr) {
        return &static_cast<PlumeSpriteRendererProperties&>(properties).materialParameters;
    }

    if (properties.AsRibbon() != nullptr) {
        return &static_cast<PlumeRibbonRendererProperties&>(properties).materialParameters;
    }

    if (properties.AsMesh() != nullptr) {
        return &static_cast<PlumeMeshRendererProperties&>(properties).materialParameters;
    }

    return nullptr;
}

} // namespace rocks
