#include <MaterialCook/MaterialFunctionInstancePreview.h>

#include "MaterialFunctionCallOwner.h"
#include "MaterialOverrideLists.h"

#include <Base/Compiler.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialInstanceParameter.h>
#include <MaterialCook/MaterialInstanceParameterList.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>
#include <MaterialSchema/MaterialParameterReference.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
namespace material_function_instance_preview_file {

namespace {

// override 원소가 에셋 객체를 가리키면(텍스처 세 종류와 글꼴) 그 객체다.
template <typename Item>
ObjectHandle OverrideObject(const Item& item) noexcept {
    if constexpr (requires { item.value.Handle(); }) {
        return item.value.Handle();
    } else if constexpr (requires { item.font.Handle(); }) {
        return item.font.Handle();
    } else {
        return {};
    }
}

// 호출 경로와 그 호출이 부르는 함수 에셋이다.
struct CallOwner {
    explicit CallOwner(Allocator& allocator) noexcept : path(allocator) {
    }

    Array<Guid> path;
    // 호출을 따라갈 수 없으면 null이다.
    AssetId owner{};
};

class PreviewFill {
public:
    PreviewFill(const MaterialCookGatherContext& context, const FunctionInstancePreviewDesc& desc,
                ObjectHandle material) noexcept
        : context_(context), registry_(*context.registry), access_(context.access), desc_(desc),
          material_(material), callOwners_(context.registry->ObjectAllocator()) {
    }

    Result<void> Run() noexcept {
        // 먼저 부모를 써서 타입을 본다. 지우기는 함수 인스턴스도 받는다.
        if (auto set = SetParent(); !set) {
            return set;
        }

        if (auto cleared = RemoveUnknownParameterOverrides(registry_, access_, material_, {});
            !cleared) {
            return Result<void>::Failure(cleared.Error());
        }

        // 함수 패키지를 열 수 있으므로 인스턴스를 빌리기 전에 읽는다.
        if (auto read = ReadCallOwners(); !read) {
            return read;
        }

        for (const ObjectHandle instance : desc_.instances) {
            if (auto merged = Merge(instance); !merged) {
                return merged;
            }
        }

        return Result<void>::Success();
    }

private:
    Result<void> SetParent() noexcept {
        auto lease = registry_.ResolveForWrite<MaterialInstance>(access_, material_);
        auto made = lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
        return made ? registry_.SetReference(access_, material_, made.Value()->parent, desc_.parent)
                    : Result<void>::Failure(made.Error());
    }

    // 저장한 키의 소유 에셋은 호출이 다른 함수를 부르게 되면 낡는다. override가 쓰는 호출마다 지금
    // 부르는 함수를 읽는다.
    Result<void> ReadCallOwners() noexcept {
        for (const ObjectHandle instance : desc_.instances) {
            if (auto collected = CollectCalls(instance); !collected) {
                return collected;
            }
        }

        for (CallOwner& call : callOwners_) {
            auto owner =
                detail::FindMaterialFunctionCallOwner(context_, desc_.parent, call.path.View());
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            call.owner = owner.Value();
        }

        return Result<void>::Success();
    }

    Result<void> CollectCalls(ObjectHandle instance) noexcept {
        auto lease = registry_.Resolve<MaterialFunctionInstance>(access_, instance);
        auto source =
            lease ? lease.Value().Get() : Result<MaterialFunctionInstance*>::Failure(lease.Error());
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        for (const material::MaterialParameterType type : MaterialParameterOverrideTypes()) {
            auto collected = detail::VisitMaterialOverrides(
                *source.Value(), type, [&](const auto& overrides) noexcept -> Result<bool> {
                    for (usize index = 0; index < overrides.Size(); ++index) {
                        if (auto added = AddCall(overrides[index].key); !added) {
                            return Result<bool>::Failure(added.Error());
                        }
                    }

                    return Result<bool>::Success(true);
                });
            if (!collected && collected.Error() != ErrorCode::Unsupported) {
                return Result<void>::Failure(collected.Error());
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddCall(const material::ParameterKey& key) noexcept {
        const Span<const Guid> path = key.scope.callPath.View();
        if (key.scope.kind != material::ParameterScopeKind::FunctionCall || path.IsEmpty() ||
            FindCall(path) != nullptr) {
            return Result<void>::Success();
        }

        CallOwner call(callOwners_.GetAllocator());
        if (auto copied = call.path.TryAppend(path); !copied) {
            return copied;
        }

        return callOwners_.TryPushBack(Move(call));
    }

    const CallOwner* FindCall(Span<const Guid> path) const noexcept {
        for (const CallOwner& call : callOwners_) {
            bool isSame = call.path.Size() == path.Size();
            for (usize index = 0; isSame && index < path.Size(); ++index) {
                isSame = call.path[index] == path[index];
            }

            if (isSame) {
                return &call;
            }
        }

        return nullptr;
    }

    // instance의 override 가운데 아직 없는 것을 더한다.
    Result<void> Merge(ObjectHandle instance) noexcept {
        auto lease = registry_.Resolve<MaterialFunctionInstance>(access_, instance);
        auto source =
            lease ? lease.Value().Get() : Result<MaterialFunctionInstance*>::Failure(lease.Error());
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        const MaterialFunctionInstance& from = *source.Value();
        for (const material::MaterialParameterType type : MaterialParameterOverrideTypes()) {
            auto merged = detail::VisitMaterialOverrides(
                from, type, [&](const auto& overrides) noexcept -> Result<bool> {
                    for (usize index = 0; index < overrides.Size(); ++index) {
                        auto added =
                            Add(from, type, overrides[index].key, OverrideObject(overrides[index]));
                        if (!added) {
                            return Result<bool>::Failure(added.Error());
                        }
                    }

                    return Result<bool>::Success(true);
                });
            // 함수 인스턴스에 없는 종류는 옮길 것이 없다.
            if (!merged && merged.Error() != ErrorCode::Unsupported) {
                return Result<void>::Failure(merged.Error());
            }
        }

        return Result<void>::Success();
    }

    Result<void> Add(const MaterialFunctionInstance& from, material::MaterialParameterType type,
                     const material::ParameterKey& key, ObjectHandle object) noexcept {
        MaterialInstanceParameter parameter(registry_.ObjectAllocator());
        parameter.type = type;
        if (auto copied = material::CopyParameterKey(key, parameter.key); !copied) {
            return copied;
        }

        MaterialParameterValue value;
        auto read = FindMaterialParameterOverride(registry_, access_, from, parameter, value);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const bool isObject = material::HasReferenceValue(type);
        if (isObject && object.IsNull() && !(value.asset == Guid{})) {
            // 같은 파라미터를 텍스처로 덮은 원소가 또 있다. 그 원소가 이긴다.
            return Result<void>::Success();
        }

        // Global은 함수에 바로 든 파라미터다. 임시 머티리얼에서는 그 머티리얼의 것이다.
        // FunctionCall은 그 호출이 지금 부르는 함수의 것이다.
        if (parameter.key.scope.kind == material::ParameterScopeKind::Global) {
            parameter.key.ownerAssetId = desc_.root;
        } else if (const CallOwner* call = FindCall(parameter.key.scope.callPath.View());
                   parameter.key.scope.kind == material::ParameterScopeKind::FunctionCall &&
                   call != nullptr && !call->owner.IsNull()) {
            parameter.key.ownerAssetId = call->owner;
        }

        auto needed = Needs(parameter, isObject && !object.IsNull());
        if (!needed || !needed.Value()) {
            return needed ? Result<void>::Success() : Result<void>::Failure(needed.Error());
        }

        auto set =
            SetMaterialParameterOverride(registry_, access_, material_, parameter, value, object);
        return set ? Result<void>::Success() : Result<void>::Failure(set.Error());
    }

    // 가까운 인스턴스가 아직 정하지 않은 파라미터인가다. hasObject는 이번 값이 텍스처를 주는가다.
    Result<bool> Needs(const MaterialInstanceParameter& parameter, bool hasObject) noexcept {
        auto lease = registry_.Resolve<MaterialInstance>(access_, material_);
        auto made = lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
        if (!made) {
            return Result<bool>::Failure(made.Error());
        }

        MaterialParameterValue own;
        auto found =
            FindMaterialParameterOverride(registry_, access_, *made.Value(), parameter, own);
        return found ? Result<bool>::Success(!found.Value() || (hasObject && own.asset == Guid{}))
                     : Result<bool>::Failure(found.Error());
    }

    const MaterialCookGatherContext& context_;
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    const FunctionInstancePreviewDesc& desc_;
    ObjectHandle material_;
    Array<CallOwner> callOwners_;
};

} // namespace

} // namespace material_function_instance_preview_file
#endif

Result<void> BuildFunctionInstancePreview(const MaterialCookGatherContext& context,
                                          const FunctionInstancePreviewDesc& desc,
                                          ObjectHandle material) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (context.registry == nullptr || desc.parent.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return material_function_instance_preview_file::PreviewFill(context, desc, material).Run();
#else
    (void)context;
    (void)desc;
    (void)material;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks
