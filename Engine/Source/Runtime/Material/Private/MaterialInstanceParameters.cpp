#include <Core/Diagnostics/Log.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <MaterialSchema/ParameterKey.h>
#include <Object/ObjectRegistry.h>

// 인스턴스 파라미터의 부모 사슬 해석이다(Docs/Design/MaterialSystem 12.9절 MS6a).
namespace rocks {

namespace {

constexpr LogCategory LogMaterialInstance{"Material.Instance"};

// 정렬된 루트 표에서 key의 번호다(없으면 NoMaterialReference — 표는 CompareParameterKeys 순·유일,
// 로드 검증 ValidateMaterialParameterTable).
uint32 FindParameter(const Array<material::MaterialParameterInfo>& table,
                     const material::ParameterKey& key) noexcept {
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int32 order = material::CompareParameterKeys(table[middle].key, key);
        if (order == 0) {
            return static_cast<uint32>(middle);
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return material::NoMaterialReference;
}

Result<void> CopyParameter(const material::MaterialParameterInfo& source,
                           material::MaterialParameterInfo& target) noexcept {
    target.key.ownerAssetId = source.key.ownerAssetId;
    target.key.parameterId = source.key.parameterId;
    target.key.scope.kind = source.key.scope.kind;
    target.key.scope.layer = source.key.scope.layer;
    target.key.scope.callPath.Clear();
    if (auto copied = target.key.scope.callPath.TryAppend(source.key.scope.callPath.View());
        !copied) {
        return copied;
    }

    target.name = source.name;
    target.type = source.type;
    target.primitiveDataIndex = source.primitiveDataIndex;
    for (usize component = 0; component < material::MaterialParameterComponents; ++component) {
        target.defaults[component] = source.defaults[component];
    }

    target.texture = source.texture;
    return Result<void>::Success();
}

// 인스턴스 하나의 override를 표에 적용한다(먼 쪽부터 부르므로 가까운 인스턴스가 이긴다 — 한
// 인스턴스 안의 같은 키는 처음 것이 이기도록 뒤에서부터 적용한다).
class OverrideApplier {
public:
    OverrideApplier(const MaterialInstance& instance,
                    Array<material::MaterialParameterInfo>& parameters,
                    Array<ObjectHandle>& textures) noexcept
        : instance_(instance), parameters_(parameters), textures_(textures) {
    }

    void Apply() noexcept {
        // static 변형 인스턴스는 쿠킹이 자기 셰이더 집합(staticPermutation — MS6b2)을 만들지만
        // 로드가 아직 그것을 고르지 않아 부모 것을 쓴다(MS6b3) — 쿠킹하지 않는
        // 경로(에디터·Tryout)도 여기서 알린다.
        if (!instance_.staticSwitchOverrides.IsEmpty() ||
            !instance_.staticComponentMaskOverrides.IsEmpty() ||
            !instance_.staticEnumOverrides.IsEmpty() ||
            instance_.traitOverrides.HasStaticPermutationOverrides()) {
            Log::Warning(LogMaterialInstance,
                         "Material instance {Asset} has static overrides, which are not applied "
                         "yet; the parent shader set is used",
                         instance_.Id());
        }

        const auto numeric = [&](const material::ParameterKey& key,
                                 material::MaterialParameterType type, const double* values,
                                 usize count) noexcept {
            material::MaterialParameterInfo* parameter = Matching(key, type);
            if (parameter == nullptr) {
                return;
            }

            for (usize component = 0; component < count; ++component) {
                parameter->defaults[component] = values[component];
            }
        };

        for (usize at = instance_.scalarOverrides.Size(); at-- > 0;) {
            const auto& item = instance_.scalarOverrides[at];
            const double values[] = {static_cast<double>(item.value)};
            numeric(item.key, material::MaterialParameterType::Scalar, values, 1);
        }

        for (usize at = instance_.vectorOverrides.Size(); at-- > 0;) {
            const auto& item = instance_.vectorOverrides[at];
            const double values[] = {item.value.r, item.value.g, item.value.b, item.value.a};
            numeric(item.key, material::MaterialParameterType::Vector, values, 4);
        }

        for (usize at = instance_.doubleVectorOverrides.Size(); at-- > 0;) {
            const auto& item = instance_.doubleVectorOverrides[at];
            const double values[] = {item.x, item.y, item.z, item.w};
            numeric(item.key, material::MaterialParameterType::DoubleVector, values, 4);
        }

        for (usize at = instance_.dynamicBoolOverrides.Size(); at-- > 0;) {
            const auto& item = instance_.dynamicBoolOverrides[at];
            const double values[] = {item.value ? 1.0 : 0.0};
            numeric(item.key, material::MaterialParameterType::DynamicBool, values, 1);
        }

        for (usize at = instance_.textureOverrides.Size(); at-- > 0;) {
            const auto& item = instance_.textureOverrides[at];
            // 값이 없는 override는 건너뛴다(UE IsValidParameterValue — 부모 값으로 내려간다).
            if (item.value.Handle().IsNull()) {
                continue;
            }

            if (Matching(item.key, material::MaterialParameterType::Texture) != nullptr) {
                textures_[index_] = item.value.Handle();
            }
        }

        // 아직 적용하지 않는 종류(MS6 후속)는 맞는 파라미터가 있으면 Warning이다.
        Pending(instance_.textureCollectionOverrides,
                material::MaterialParameterType::TextureCollection);
        Pending(instance_.virtualTextureOverrides,
                material::MaterialParameterType::RuntimeVirtualTexture);
        Pending(instance_.sparseVolumeTextureOverrides,
                material::MaterialParameterType::SparseVolumeTexture);
        Pending(instance_.collectionOverrides,
                material::MaterialParameterType::ParameterCollection);
        Pending(instance_.fontOverrides, material::MaterialParameterType::Font);
    }

private:
    // key의 루트 파라미터가 type이면 그 항목이다. 표에 없으면 null(UE처럼 무시), 종류가 다르면
    // Warning 뒤 null이다.
    material::MaterialParameterInfo* Matching(const material::ParameterKey& key,
                                              material::MaterialParameterType type) noexcept {
        const uint32 index = FindParameter(parameters_, key);
        if (index == material::NoMaterialReference) {
            return nullptr;
        }

        material::MaterialParameterInfo& parameter = parameters_[index];
        if (parameter.type != type) {
            Log::Warning(LogMaterialInstance,
                         "Material instance {Asset} overrides parameter {Parameter} with a "
                         "{Override} value but the parameter is {Type}; the override is ignored",
                         instance_.Id(), parameter.key.parameterId, static_cast<uint32>(type),
                         static_cast<uint32>(parameter.type));
            return nullptr;
        }

        index_ = index;
        return &parameter;
    }

    template <typename List>
    void Pending(const List& overrides, material::MaterialParameterType type) noexcept {
        for (const auto& item : overrides) {
            if (Matching(item.key, type) == nullptr) {
                continue;
            }

            Log::Warning(LogMaterialInstance,
                         "Material instance {Asset} overrides parameter {Parameter} of kind "
                         "{Type}, which is not applied yet; the parent value is used",
                         instance_.Id(), item.key.parameterId, static_cast<uint32>(type));
        }
    }

    const MaterialInstance& instance_;
    Array<material::MaterialParameterInfo>& parameters_;
    Array<ObjectHandle>& textures_;
    uint32 index_ = 0;
};

// 루트 표를 사본으로 옮기고 텍스처 표를 루트 참조로 채운다.
Result<void> CopyRoot(const Material& root, Array<material::MaterialParameterInfo>& parameters,
                      Array<ObjectHandle>& textures) noexcept {
    parameters.Clear();
    textures.Clear();
    if (auto reserved = parameters.TryReserve(root.parameters.Size()); !reserved) {
        return reserved;
    }

    for (const material::MaterialParameterInfo& source : root.parameters) {
        material::MaterialParameterInfo copy(parameters.GetAllocator());
        if (auto copied = CopyParameter(source, copy); !copied) {
            return copied;
        }

        if (auto pushed = parameters.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }

        ObjectHandle texture{};
        if (source.type == material::MaterialParameterType::Texture &&
            source.texture != material::NoMaterialReference) {
            if (source.texture >= root.referencedTextures.Size()) {
                Log::Error(LogMaterialInstance,
                           "Material {Asset} parameter {Parameter} names referenced texture "
                           "{Index} of {Count}",
                           root.Id(), source.key.parameterId, source.texture,
                           static_cast<uint64>(root.referencedTextures.Size()));
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            texture = root.referencedTextures[source.texture];
        }

        if (auto pushed = textures.TryPushBack(texture); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<ObjectHandle> ResolveMaterialInstanceParameters(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle material,
    Array<material::MaterialParameterInfo>& parameters, Array<ObjectHandle>& textures) noexcept {
    using HandleResult = Result<ObjectHandle>;
    if (material.IsNull()) {
        return HandleResult::Failure(ErrorCode::InvalidArgument);
    }

    // 잎 → 루트 인스턴스 handle이다.
    ObjectHandle chain[MaxMaterialInstanceChain];
    usize depth = 0;
    AssetId origin{};
    // 부모가 끊긴 인스턴스(사슬의 마지막으로 연 인스턴스)다.
    AssetId broken{};
    ObjectHandle current = material;
    ObjectHandle root{};
    for (usize step = 0; step <= MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            Log::Warning(LogMaterialInstance, "Material instance {Asset} has no parent material",
                         broken);
            return HandleResult::Failure(ErrorCode::NotFound);
        }

        if (auto found = registry.Resolve<Material>(access, current)) {
            root = current;
            break;
        } else if (found.Error() != ErrorCode::TypeMismatch) {
            return HandleResult::Failure(found.Error());
        }

        if (step == MaxMaterialInstanceChain) {
            Log::Error(LogMaterialInstance,
                       "Material instance {Asset} parent chain exceeds {Limit} steps", origin,
                       static_cast<uint64>(MaxMaterialInstanceChain));
            return HandleResult::Failure(ErrorCode::CorruptData);
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        if (!instance) {
            return HandleResult::Failure(instance.Error());
        }

        auto value = instance.Value().Get();
        if (!value) {
            return HandleResult::Failure(value.Error());
        }

        if (step == 0) {
            origin = value.Value()->Id();
        }

        broken = value.Value()->Id();
        chain[depth++] = current;
        current = value.Value()->parent.Handle();
    }

    {
        auto lease = registry.Resolve<Material>(access, root);
        if (!lease) {
            return HandleResult::Failure(lease.Error());
        }

        auto value = lease.Value().Get();
        if (!value) {
            return HandleResult::Failure(value.Error());
        }

        if (auto copied = CopyRoot(*value.Value(), parameters, textures); !copied) {
            return HandleResult::Failure(copied.Error());
        }
    }

    // 루트에 가까운 인스턴스부터 적용한다(잎에 가까운 것이 마지막에 덮는다).
    for (usize at = depth; at-- > 0;) {
        auto lease = registry.Resolve<MaterialInstance>(access, chain[at]);
        if (!lease) {
            return HandleResult::Failure(lease.Error());
        }

        auto value = lease.Value().Get();
        if (!value) {
            return HandleResult::Failure(value.Error());
        }

        OverrideApplier(*value.Value(), parameters, textures).Apply();
    }

    return HandleResult::Success(root);
}

} // namespace rocks
