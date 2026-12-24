#include <WorldIntegration/Materials/SceneMaterialInstance.h>

#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Platform/Memory.h>

#include "../WorldIntegrationAllocator.h"

namespace rocks {

using material::MaterialParameterComponents;
using material::MaterialParameterType;
using material::ParameterKey;

Result<SharedPtr<SceneMaterialInstance>> SceneMaterialInstance::TryCreate(AssetId parent) noexcept {
    if (parent.IsNull()) {
        return Result<SharedPtr<SceneMaterialInstance>>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = detail::WorldIntegrationAllocator();
    return SharedPtr<SceneMaterialInstance>::TryMake(allocator, ConstructionKey(), parent,
                                                     allocator);
}

SceneMaterialInstance::SceneMaterialInstance(ConstructionKey, AssetId parent,
                                             Allocator& allocator) noexcept
    : allocator_(allocator), parent_(parent), parameters_(allocator) {
}

Result<void> SceneMaterialInstance::SetScalar(StringView name, float value) noexcept {
    return Store({name}, MaterialParameterType::Scalar,
                 {static_cast<double>(value), 0.0, 0.0, 0.0});
}

Result<void> SceneMaterialInstance::SetScalar(const ParameterKey& key, float value) noexcept {
    return Store({{}, &key}, MaterialParameterType::Scalar,
                 {static_cast<double>(value), 0.0, 0.0, 0.0});
}

Result<void> SceneMaterialInstance::SetVector(StringView name, const LinearColor& value) noexcept {
    return Store({name}, MaterialParameterType::Vector,
                 {static_cast<double>(value.r), static_cast<double>(value.g),
                  static_cast<double>(value.b), static_cast<double>(value.a)});
}

Result<void> SceneMaterialInstance::SetVector(const ParameterKey& key,
                                              const LinearColor& value) noexcept {
    return Store({{}, &key}, MaterialParameterType::Vector,
                 {static_cast<double>(value.r), static_cast<double>(value.g),
                  static_cast<double>(value.b), static_cast<double>(value.a)});
}

Result<void> SceneMaterialInstance::SetDoubleVector(StringView name, const Vec4d& value) noexcept {
    return Store({name}, MaterialParameterType::DoubleVector, {value.x, value.y, value.z, value.w});
}

Result<void> SceneMaterialInstance::SetDoubleVector(const ParameterKey& key,
                                                    const Vec4d& value) noexcept {
    return Store({{}, &key}, MaterialParameterType::DoubleVector,
                 {value.x, value.y, value.z, value.w});
}

Result<void> SceneMaterialInstance::SetBool(StringView name, bool value) noexcept {
    return Store({name}, MaterialParameterType::DynamicBool, {value ? 1.0 : 0.0, 0.0, 0.0, 0.0});
}

Result<void> SceneMaterialInstance::SetBool(const ParameterKey& key, bool value) noexcept {
    return Store({{}, &key}, MaterialParameterType::DynamicBool,
                 {value ? 1.0 : 0.0, 0.0, 0.0, 0.0});
}

Result<void> SceneMaterialInstance::SetTexture(StringView name, AssetId texture) noexcept {
    return StoreTexture({name}, texture, false, {}, {});
}

Result<void> SceneMaterialInstance::SetTexture(const ParameterKey& key, AssetId texture) noexcept {
    return StoreTexture({{}, &key}, texture, false, {}, {});
}

Result<void>
SceneMaterialInstance::SetRenderTexture(StringView name, render::RenderTextureRef texture,
                                        const render::RenderTextureExtent& extent) noexcept {
    return StoreTexture({name}, AssetId{}, true, texture, extent);
}

Result<void>
SceneMaterialInstance::SetRenderTexture(const ParameterKey& key, render::RenderTextureRef texture,
                                        const render::RenderTextureExtent& extent) noexcept {
    return StoreTexture({{}, &key}, AssetId{}, true, texture, extent);
}

Result<void>
SceneMaterialInstance::Store(const Target& target, MaterialParameterType type,
                             const double (&values)[MaterialParameterComponents]) noexcept {
    auto found = FindOrAdd(target, type);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    Parameter& parameter = *found.Value();
    bool changed = false;
    for (usize component = 0; component < MaterialParameterComponents; ++component) {
        // 비트 비교다(DynamicMaterialInstance와 같다 — NaN도 같은 비트면 같다).
        changed = changed || platform::BitCast<uint64>(parameter.values[component]) !=
                                 platform::BitCast<uint64>(values[component]);
    }

    if (!NeedsStore(parameter, changed)) {
        return Result<void>::Success();
    }

    for (usize component = 0; component < MaterialParameterComponents; ++component) {
        parameter.values[component] = values[component];
    }

    parameter.revision = ++revision_;
    return Result<void>::Success();
}

Result<void>
SceneMaterialInstance::StoreTexture(const Target& target, AssetId texture, bool usesRenderTexture,
                                    render::RenderTextureRef renderTexture,
                                    const render::RenderTextureExtent& extent) noexcept {
    auto found = FindOrAdd(target, MaterialParameterType::Texture);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    Parameter& parameter = *found.Value();
    const bool changed =
        !(parameter.texture == texture) || parameter.usesRenderTexture != usesRenderTexture ||
        !(parameter.renderTexture == renderTexture) || !(parameter.renderTextureExtent == extent);
    if (!NeedsStore(parameter, changed)) {
        return Result<void>::Success();
    }

    parameter.texture = texture;
    parameter.usesRenderTexture = usesRenderTexture;
    parameter.renderTexture = renderTexture;
    parameter.renderTextureExtent = extent;
    parameter.revision = ++revision_;
    return Result<void>::Success();
}

bool SceneMaterialInstance::NeedsStore(const Parameter& parameter, bool changed) const noexcept {
    // 같은 파라미터를 이름과 키로 모두 넣었으면 나중 값이 이겨야 한다. 둘이 같은 파라미터인지는
    // 부모를 읽어야 알므로, 마지막에 넣은 값이 아니면 같은 값이어도 새로 넣은 것으로 본다.
    if (changed || parameter.revision == 0) {
        return true;
    }

    if (parameter.revision == revision_) {
        return false;
    }

    for (const Parameter& other : parameters_) {
        if (other.name.IsEmpty() != parameter.name.IsEmpty() && other.type == parameter.type &&
            other.revision > parameter.revision) {
            return true;
        }
    }

    return false;
}

Result<SceneMaterialInstance::Parameter*>
SceneMaterialInstance::FindOrAdd(const Target& target, MaterialParameterType type) noexcept {
    using Found = Result<Parameter*>;
    if (target.key == nullptr && NameTextEquals(target.name, StringView())) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    for (Parameter& parameter : parameters_) {
        const bool same =
            target.key != nullptr
                ? parameter.name.IsEmpty() && CompareParameterKeys(parameter.key, *target.key) == 0
                : !parameter.name.IsEmpty() && NameTextEquals(parameter.name.View(), target.name);
        if (same && parameter.type == type) {
            return Found::Success(&parameter);
        }
    }

    Parameter added(allocator_);
    added.type = type;
    if (target.key != nullptr) {
        added.key.ownerAssetId = target.key->ownerAssetId;
        added.key.parameterId = target.key->parameterId;
        added.key.scope.kind = target.key->scope.kind;
        added.key.scope.layer = target.key->scope.layer;
        if (auto copied = added.key.scope.callPath.TryAppend(target.key->scope.callPath.View());
            !copied) {
            return Found::Failure(copied.Error());
        }
    } else if (auto named = added.name.TryAssign(target.name); !named) {
        return Found::Failure(named.Error());
    }

    if (auto pushed = parameters_.TryPushBack(Move(added)); !pushed) {
        return Found::Failure(pushed.Error());
    }

    return Found::Success(&parameters_[parameters_.Size() - 1]);
}

} // namespace rocks
