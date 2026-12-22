#include <WorldIntegration/Materials/RuntimeMaterialScene.h>

#include <Core/Optional.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Materials/RuntimeMaterialRenderCache.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks {

namespace {

material::MaterialParameterType RuntimeParameterTypeOf(RuntimeMaterialValueKind kind) noexcept {
    switch (kind) {
    case RuntimeMaterialValueKind::Scalar:
        return material::MaterialParameterType::Scalar;
    case RuntimeMaterialValueKind::Vector:
        return material::MaterialParameterType::Vector;
    case RuntimeMaterialValueKind::DoubleVector:
        return material::MaterialParameterType::DoubleVector;
    case RuntimeMaterialValueKind::Bool:
        return material::MaterialParameterType::DynamicBool;
    case RuntimeMaterialValueKind::Texture:
        return material::MaterialParameterType::Texture;
    }

    return material::MaterialParameterType::Scalar;
}

bool IsRuntimeMaterialValueOptional(RuntimeMaterialMissing missing) noexcept {
    return missing == RuntimeMaterialMissing::Ignore;
}

} // namespace

Result<RuntimeMaterialId> RuntimeMaterialScene::CreateRuntimeMaterial(AssetId parent) noexcept {
    return scene_.RuntimeMaterials().Create(parent);
}

Result<void> RuntimeMaterialScene::AddRuntimeMaterialUser(RuntimeMaterialId id) noexcept {
    return scene_.RuntimeMaterials().AddUser(id);
}

void RuntimeMaterialScene::ReleaseRuntimeMaterial(RuntimeMaterialId id) noexcept {
    (void)scene_.RuntimeMaterials().Release(id);
}

AssetId RuntimeMaterialScene::RuntimeMaterialParent(RuntimeMaterialId id) const noexcept {
    const RuntimeMaterialStore::Record* record = scene_.RuntimeMaterials().Find(id);
    return record != nullptr ? record->parent : AssetId{};
}

RuntimeMaterialScene::Admission
RuntimeMaterialScene::Admit(RuntimeMaterialId id, Name parameter,
                            material::MaterialParameterType type,
                            RuntimeMaterialMissing missing) const noexcept {
    // 모르는 번호와 빈 이름은 저장소가 거부한다.
    const RenderSceneConnection* connection = scene_.Connection();
    if (connection == nullptr || scene_.RuntimeMaterials().Find(id) == nullptr) {
        return Admission{true, ErrorCode::None};
    }

    const auto checked =
        connection->RuntimeMaterials().Check(id, RuntimeMaterialParameter(parameter), type);
    if (checked) {
        return Admission{true, ErrorCode::None};
    }

    return Admission{false,
                     missing == RuntimeMaterialMissing::Ignore ? ErrorCode::None : checked.Error()};
}

Result<void> RuntimeMaterialScene::SetScalar(RuntimeMaterialId id, Name parameter, float value,
                                             RuntimeMaterialMissing missing) noexcept {
    const Admission admission =
        Admit(id, parameter, material::MaterialParameterType::Scalar, missing);
    if (!admission.store) {
        return admission.error == ErrorCode::None ? Result<void>::Success()
                                                  : Result<void>::Failure(admission.error);
    }

    return scene_.RuntimeMaterials().SetScalar(id, parameter, value,
                                               IsRuntimeMaterialValueOptional(missing));
}

Result<void> RuntimeMaterialScene::SetVector(RuntimeMaterialId id, Name parameter,
                                             const LinearColor& value,
                                             RuntimeMaterialMissing missing) noexcept {
    const Admission admission =
        Admit(id, parameter, material::MaterialParameterType::Vector, missing);
    if (!admission.store) {
        return admission.error == ErrorCode::None ? Result<void>::Success()
                                                  : Result<void>::Failure(admission.error);
    }

    return scene_.RuntimeMaterials().SetVector(id, parameter, value,
                                               IsRuntimeMaterialValueOptional(missing));
}

Result<void> RuntimeMaterialScene::SetDoubleVector(RuntimeMaterialId id, Name parameter,
                                                   const Vec4d& value,
                                                   RuntimeMaterialMissing missing) noexcept {
    const Admission admission =
        Admit(id, parameter, material::MaterialParameterType::DoubleVector, missing);
    if (!admission.store) {
        return admission.error == ErrorCode::None ? Result<void>::Success()
                                                  : Result<void>::Failure(admission.error);
    }

    const double numbers[material::MaterialParameterComponents] = {value.x, value.y, value.z,
                                                                   value.w};
    return scene_.RuntimeMaterials().SetDoubleVector(id, parameter, numbers,
                                                     IsRuntimeMaterialValueOptional(missing));
}

Result<void> RuntimeMaterialScene::SetBool(RuntimeMaterialId id, Name parameter, bool value,
                                           RuntimeMaterialMissing missing) noexcept {
    const Admission admission =
        Admit(id, parameter, material::MaterialParameterType::DynamicBool, missing);
    if (!admission.store) {
        return admission.error == ErrorCode::None ? Result<void>::Success()
                                                  : Result<void>::Failure(admission.error);
    }

    return scene_.RuntimeMaterials().SetBool(id, parameter, value,
                                             IsRuntimeMaterialValueOptional(missing));
}

Result<void> RuntimeMaterialScene::StoreTexture(RuntimeMaterialId id, Name parameter,
                                                const RuntimeMaterialTexture& texture,
                                                RuntimeMaterialMissing missing) noexcept {
    const Admission admission =
        Admit(id, parameter, material::MaterialParameterType::Texture, missing);
    if (!admission.store) {
        return admission.error == ErrorCode::None ? Result<void>::Success()
                                                  : Result<void>::Failure(admission.error);
    }

    return scene_.RuntimeMaterials().SetTexture(id, parameter, texture,
                                                IsRuntimeMaterialValueOptional(missing));
}

Result<void> RuntimeMaterialScene::SetTexture(RuntimeMaterialId id, Name parameter, AssetId texture,
                                              RuntimeMaterialMissing missing) noexcept {
    return StoreTexture(id, parameter, RuntimeMaterialTexture(texture), missing);
}

Result<void> RuntimeMaterialScene::SetInsertedTexture(RuntimeMaterialId id, Name parameter,
                                                      SlotHandle texture,
                                                      RuntimeMaterialMissing missing) noexcept {
    const Optional<render::RenderHandle> handle = scene_.FindTerrainTexture(texture);
    if (!handle) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    return StoreTexture(id, parameter, RuntimeMaterialTexture(*handle), missing);
}

Result<void> RuntimeMaterialScene::ClearValue(RuntimeMaterialId id, Name parameter) noexcept {
    return scene_.RuntimeMaterials().Clear(id, parameter);
}

Result<void> RuntimeMaterialScene::ClearValues(RuntimeMaterialId id) noexcept {
    return scene_.RuntimeMaterials().ClearAll(id);
}

Result<void> RuntimeMaterialScene::CopyValues(RuntimeMaterialId from,
                                              RuntimeMaterialId to) noexcept {
    return scene_.RuntimeMaterials().CopyValues(from, to);
}

Result<void> RuntimeMaterialScene::ReadNumbers(
    RuntimeMaterialId id, Name parameter, material::MaterialParameterType type,
    double (&out)[material::MaterialParameterComponents]) const noexcept {
    const RuntimeMaterialStore& store = scene_.RuntimeMaterials();
    if (store.Find(id) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const double* numbers = nullptr;
    if (const RuntimeMaterialValue* value = store.FindValue(id, parameter)) {
        if (value->type != type) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        numbers = value->numbers;
    } else {
        const RenderSceneConnection* connection = scene_.Connection();
        if (connection == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        auto parent = connection->RuntimeMaterials().ParentParameter(id, parameter, type);
        if (!parent) {
            return Result<void>::Failure(parent.Error());
        }

        numbers = parent.Value()->defaults;
    }

    for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
        out[index] = numbers[index];
    }

    return Result<void>::Success();
}

Result<float> RuntimeMaterialScene::GetScalar(RuntimeMaterialId id, Name parameter) const noexcept {
    double numbers[material::MaterialParameterComponents] = {};
    if (auto read = ReadNumbers(id, parameter, material::MaterialParameterType::Scalar, numbers);
        !read) {
        return Result<float>::Failure(read.Error());
    }

    return Result<float>::Success(static_cast<float>(numbers[0]));
}

Result<LinearColor> RuntimeMaterialScene::GetVector(RuntimeMaterialId id,
                                                    Name parameter) const noexcept {
    double numbers[material::MaterialParameterComponents] = {};
    if (auto read = ReadNumbers(id, parameter, material::MaterialParameterType::Vector, numbers);
        !read) {
        return Result<LinearColor>::Failure(read.Error());
    }

    return Result<LinearColor>::Success(
        LinearColor(static_cast<float>(numbers[0]), static_cast<float>(numbers[1]),
                    static_cast<float>(numbers[2]), static_cast<float>(numbers[3])));
}

Result<AssetId> RuntimeMaterialScene::GetTexture(RuntimeMaterialId id,
                                                 Name parameter) const noexcept {
    const RuntimeMaterialStore& store = scene_.RuntimeMaterials();
    if (store.Find(id) == nullptr) {
        return Result<AssetId>::Failure(ErrorCode::NotFound);
    }

    if (const RuntimeMaterialValue* value = store.FindValue(id, parameter)) {
        if (value->type != material::MaterialParameterType::Texture) {
            return Result<AssetId>::Failure(ErrorCode::TypeMismatch);
        }

        return value->texture.lane.IsNull() ? Result<AssetId>::Success(value->texture.asset)
                                            : Result<AssetId>::Failure(ErrorCode::Unsupported);
    }

    const RenderSceneConnection* connection = scene_.Connection();
    return connection != nullptr ? connection->RuntimeMaterials().ParentTextureAsset(id, parameter)
                                 : Result<AssetId>::Failure(ErrorCode::NotReady);
}

RuntimeMaterialParameterState
RuntimeMaterialScene::FindParameter(const SceneMaterialRef& material, Name parameter,
                                    RuntimeMaterialValueKind kind) const noexcept {
    const RenderSceneConnection* connection = scene_.Connection();
    if (connection == nullptr) {
        return RuntimeMaterialParameterState::Unknown;
    }

    const material::MaterialParameterType type = RuntimeParameterTypeOf(kind);
    if (material.IsRuntime()) {
        auto found =
            connection->RuntimeMaterials().ParentParameter(material.runtime, parameter, type);
        if (found) {
            return RuntimeMaterialParameterState::Found;
        }

        return found.Error() == ErrorCode::NotReady ? RuntimeMaterialParameterState::Unknown
                                                    : RuntimeMaterialParameterState::Missing;
    }

    MaterialRenderInfo info;
    if (!connection->FindMaterial(material, info) || info.desc == nullptr) {
        return RuntimeMaterialParameterState::Unknown;
    }

    for (const material::MaterialParameterInfo& candidate : info.desc->parameters) {
        if (candidate.key.scope.kind == material::ParameterScopeKind::Global &&
            candidate.name == parameter && candidate.type == type) {
            return RuntimeMaterialParameterState::Found;
        }
    }

    return RuntimeMaterialParameterState::Missing;
}

} // namespace rocks
