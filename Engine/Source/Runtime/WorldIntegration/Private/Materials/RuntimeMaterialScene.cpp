#include <WorldIntegration/Materials/RuntimeMaterialScene.h>

#include <Core/Optional.h>
#include <MaterialRuntime/MaterialParameterLookup.h>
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
    case RuntimeMaterialValueKind::VirtualTexture:
        return material::MaterialParameterType::RuntimeVirtualTexture;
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
    // 모르는 번호와 빈 이름은 저장소가 거부한다(부모에 묻기 전에 — 빈 이름은 NotFound가 아니다).
    const RenderSceneConnection* connection = scene_.Connection();
    if (!parameter.IsValid() || parameter.IsNone()) {
        return Admission{true, ErrorCode::None};
    }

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

    return StoreTexture(id, parameter,
                        RuntimeMaterialTexture(*handle, scene_.TerrainTextureExtent(texture)),
                        missing);
}

Result<void> RuntimeMaterialScene::SetRenderTarget(RuntimeMaterialId id, Name parameter,
                                                   RuntimeRenderTargetId target,
                                                   RuntimeMaterialMissing missing) noexcept {
    if (target.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 머티리얼이 그 파라미터를 받지 않아 값을 적지 않아도 틀린 번호는 알린다.
    if (scene_.RenderTargets().Store().Find(target) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return StoreTexture(id, parameter, RuntimeMaterialTexture(target), missing);
}

Result<void> RuntimeMaterialScene::SetVirtualTexture(RuntimeMaterialId id, Name parameter,
                                                     AssetId texture,
                                                     RuntimeMaterialMissing missing) noexcept {
    const Admission admission =
        Admit(id, parameter, material::MaterialParameterType::RuntimeVirtualTexture, missing);
    if (!admission.store) {
        return admission.error == ErrorCode::None ? Result<void>::Success()
                                                  : Result<void>::Failure(admission.error);
    }

    return scene_.RuntimeMaterials().SetVirtualTexture(id, parameter, texture,
                                                       IsRuntimeMaterialValueOptional(missing));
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

Result<const RuntimeMaterialValue*>
RuntimeMaterialScene::ReadValue(RuntimeMaterialId id, Name parameter,
                                material::MaterialParameterType type) const noexcept {
    using Read = Result<const RuntimeMaterialValue*>;
    const RuntimeMaterialStore& store = scene_.RuntimeMaterials();
    if (store.Find(id) == nullptr) {
        return Read::Failure(ErrorCode::NotFound);
    }

    // 부모를 알면 실제로 그려지는 값이다. 버린 값(없는 이름·다른 종류)은 읽히지 않는다.
    if (const RenderSceneConnection* connection = scene_.Connection()) {
        auto applied = connection->RuntimeMaterials().AppliedValue(id, parameter, type);
        if (applied || applied.Error() != ErrorCode::NotReady) {
            return applied;
        }
    }

    const RuntimeMaterialValue* value = store.FindValue(id, parameter);
    if (value == nullptr) {
        return Read::Failure(ErrorCode::NotReady);
    }

    return value->type == type ? Read::Success(value) : Read::Failure(ErrorCode::TypeMismatch);
}

Result<void> RuntimeMaterialScene::ReadNumbers(
    RuntimeMaterialId id, Name parameter, material::MaterialParameterType type,
    double (&out)[material::MaterialParameterComponents]) const noexcept {
    auto value = ReadValue(id, parameter, type);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const double* numbers = nullptr;
    if (value.Value() != nullptr) {
        numbers = value.Value()->numbers;
    } else {
        // 바꾼 값이 없다고 알았으면 연결과 부모가 있다.
        auto parent = scene_.Connection()->RuntimeMaterials().ParentParameter(id, parameter, type);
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
    auto value = ReadValue(id, parameter, material::MaterialParameterType::Texture);
    if (!value) {
        return Result<AssetId>::Failure(value.Error());
    }

    if (value.Value() == nullptr) {
        // 바꾼 값이 없다고 알았으면 연결과 부모가 있다.
        return scene_.Connection()->RuntimeMaterials().ParentTextureAsset(id, parameter);
    }

    const RuntimeMaterialTexture& texture = value.Value()->texture;
    return texture.lane.IsNull() && texture.renderTarget.IsNull()
               ? Result<AssetId>::Success(texture.asset)
               : Result<AssetId>::Failure(ErrorCode::Unsupported);
}

Result<AssetId> RuntimeMaterialScene::GetVirtualTexture(RuntimeMaterialId id,
                                                        Name parameter) const noexcept {
    auto value = ReadValue(id, parameter, material::MaterialParameterType::RuntimeVirtualTexture);
    if (!value) {
        return Result<AssetId>::Failure(value.Error());
    }

    // 바꾼 값이 없다고 알았으면 연결과 부모가 있다.
    return value.Value() != nullptr
               ? Result<AssetId>::Success(value.Value()->texture.asset)
               : scene_.Connection()->RuntimeMaterials().ParentVirtualTexture(id, parameter);
}

Result<RuntimeRenderTargetId> RuntimeMaterialScene::GetRenderTarget(RuntimeMaterialId id,
                                                                    Name parameter) const noexcept {
    using Found = Result<RuntimeRenderTargetId>;
    auto value = ReadValue(id, parameter, material::MaterialParameterType::Texture);
    if (!value) {
        return Found::Failure(value.Error());
    }

    // 바꾼 값이 없으면 부모의 텍스처이고, 부모는 에셋만 가리킨다.
    return value.Value() != nullptr && !value.Value()->texture.renderTarget.IsNull()
               ? Found::Success(value.Value()->texture.renderTarget)
               : Found::Failure(ErrorCode::Unsupported);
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

    auto slot = material::FindMaterialParameter(info.desc->parameters, parameter);
    return slot && info.desc->parameters[slot.Value()].type == type
               ? RuntimeMaterialParameterState::Found
               : RuntimeMaterialParameterState::Missing;
}

Result<uint32>
RuntimeMaterialScene::FindPrimitiveDataIndex(const SceneMaterialRef& material, Name parameter,
                                             RuntimeMaterialValueKind kind) const noexcept {
    // 번호는 쿠킹한 표에 있고 런타임 머티리얼은 표를 바꾸지 않는다.
    const AssetId asset =
        material.IsRuntime() ? RuntimeMaterialParent(material.runtime) : material.asset;
    const RenderSceneConnection* connection = scene_.Connection();
    MaterialRenderInfo info;
    if (connection == nullptr || asset.IsNull() || !connection->FindMaterial(asset, info)) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    if (info.desc == nullptr) {
        // 실패한 머티리얼은 엔진 기본 머티리얼로 그린다. 기다려도 답이 달라지지 않는다.
        return Result<uint32>::Failure(
            info.state == MaterialRenderState::Failed ? ErrorCode::NotFound : ErrorCode::NotReady);
    }

    const material::MaterialParameterType type = RuntimeParameterTypeOf(kind);
    for (const material::MaterialParameterInfo& entry : info.desc->parameters) {
        if (entry.name == parameter && entry.type == type && entry.primitiveDataIndex >= 0) {
            return Result<uint32>::Success(static_cast<uint32>(entry.primitiveDataIndex));
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
