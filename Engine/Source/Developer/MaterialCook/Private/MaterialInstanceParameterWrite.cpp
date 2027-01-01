#include <MaterialCook/MaterialInstanceParameterWrite.h>

#include "MaterialInstanceParameterKey.h"
#include "MaterialOverrideLists.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Font/Font.generated.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCompiler/MaterialStaticParameterValue.h>
#include <MaterialSchema/MaterialParameterReference.h>
#include <Object/ObjectRegistry.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/Texture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>

namespace rocks {

namespace {

// parameter의 키가 설 자리다(키 순서).
template <typename List>
usize OverrideInsertPosition(const List& overrides,
                             const MaterialInstanceParameter& parameter) noexcept {
    usize index = 0;
    while (index < overrides.Size() &&
           material::CompareParameterKeys(overrides[index].key, parameter.key) < 0) {
        ++index;
    }

    return index;
}

// index의 override를 지운다.
template <typename T>
Result<void> RemoveOverrideAt(ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                              Array<T>& overrides, usize index) noexcept {
    return overrides.TryRemoveAt(index);
}

template <typename T>
Result<void> RemoveOverrideAt(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle owner, StructRefArray<T>& overrides,
                              usize index) noexcept {
    return registry.RemoveElementAt(access, owner, overrides, index);
}

// field에 value를 쓰고 바뀌었는지를 돌려준다.
template <typename T>
bool AssignIfDifferent(T& field, T value) noexcept {
    if (field == value) {
        return false;
    }

    field = value;
    return true;
}

// override 배열 하나를 고친다. 값 배열(Array)과 참조를 담은 배열(StructRefArray)은 원소를 넣고
// 지우는 함수가 다르다.
class ParameterOverrideWriter {
public:
    ParameterOverrideWriter(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle owner, const MaterialInstanceParameter& parameter,
                            detail::OverrideMatch match) noexcept
        : registry_(registry), access_(access), owner_(owner), parameter_(parameter),
          match_(match) {
    }

    // keep째 뒤에서 parameter의 override를 지운다(keep개는 남긴다).
    template <typename List>
    Result<bool> Erase(List& overrides, usize keep) const noexcept {
        bool changed = false;
        usize seen = 0;
        for (usize index = 0; index < overrides.Size();) {
            if (!match_(overrides[index].key, parameter_) || seen++ < keep) {
                ++index;
                continue;
            }

            if (auto removed = RemoveOverrideAt(registry_, access_, owner_, overrides, index);
                !removed) {
                return Result<bool>::Failure(removed.Error());
            }

            changed = true;
        }

        return Result<bool>::Success(changed);
    }

    // parameter의 override 원소를 하나만 두고 assign(번호)로 값을 쓴다. assign은 바뀌었는지를
    // 돌려준다.
    template <typename List, typename Assign>
    Result<bool> Store(List& overrides, Assign&& assign) const noexcept {
        auto erased = Erase(overrides, 1);
        if (!erased) {
            return erased;
        }

        usize index = 0;
        while (index < overrides.Size() && !match_(overrides[index].key, parameter_)) {
            ++index;
        }

        const bool isNew = index == overrides.Size();
        if (isNew) {
            index = OverrideInsertPosition(overrides, parameter_);
            if (auto inserted = InsertAt(overrides, index); !inserted) {
                return Result<bool>::Failure(inserted.Error());
            }

            if (auto copied = material::CopyParameterKey(parameter_.key, overrides[index].key);
                !copied) {
                return Result<bool>::Failure(copied.Error());
            }
        }

        Result<bool> assigned = assign(index);
        return assigned ? Result<bool>::Success(assigned.Value() || isNew || erased.Value())
                        : Move(assigned);
    }

    // 에셋 객체를 가리키는 override다(텍스처 세 종류).
    template <typename List>
    Result<bool> StoreObject(List& overrides, ObjectHandle asset) const noexcept {
        return Store(overrides, [&](usize index) noexcept -> Result<bool> {
            if (overrides[index].value.Handle() == asset) {
                return Result<bool>::Success(false);
            }

            auto set = registry_.SetElementReference(access_, owner_, overrides, index,
                                                     overrides[index].value, asset);
            return set ? Result<bool>::Success(true) : Result<bool>::Failure(set.Error());
        });
    }

    // 글꼴 override다. 글꼴과 페이지 번호를 함께 쓴다.
    Result<bool> StoreFont(StructRefArray<FontParameterOverride>& overrides, ObjectHandle font,
                           int32 page) const noexcept {
        return Store(overrides, [&](usize index) noexcept -> Result<bool> {
            const bool isNewFont = !(overrides[index].font.Handle() == font);
            if (isNewFont) {
                if (auto set = registry_.SetElementReference(access_, owner_, overrides, index,
                                                             overrides[index].font, font);
                    !set) {
                    return Result<bool>::Failure(set.Error());
                }
            }

            const bool isNewPage = AssignIfDifferent(overrides[index].page, page);
            return Result<bool>::Success(isNewFont || isNewPage);
        });
    }

private:
    template <typename T>
    static Result<void> InsertAt(Array<T>& overrides, usize index) noexcept {
        return overrides.TryInsert(T(overrides.GetAllocator()), index);
    }

    template <typename T>
    Result<void> InsertAt(StructRefArray<T>& overrides, usize index) const noexcept {
        return registry_.InsertElementAt(access_, owner_, overrides, index);
    }

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    ObjectHandle owner_;
    const MaterialInstanceParameter& parameter_;
    detail::OverrideMatch match_;
};

constexpr material::MaterialParameterType OverrideTypes[] = {
    material::MaterialParameterType::Scalar,
    material::MaterialParameterType::Vector,
    material::MaterialParameterType::DoubleVector,
    material::MaterialParameterType::Texture,
    material::MaterialParameterType::TextureCollection,
    material::MaterialParameterType::Font,
    material::MaterialParameterType::RuntimeVirtualTexture,
    material::MaterialParameterType::SparseVolumeTexture,
    material::MaterialParameterType::StaticSwitch,
    material::MaterialParameterType::ParameterCollection,
    material::MaterialParameterType::StaticComponentMask,
    material::MaterialParameterType::StaticEnum,
    material::MaterialParameterType::DynamicBool,
};

// handle의 인스턴스(MaterialInstance나 MaterialFunctionInstance)를 빌려 body를 부른다. Writes면
// 쓰기로 빌린다.
template <typename Instance, bool Writes, typename Body>
auto WithInstance(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle handle,
                  Body& body) noexcept -> decltype(body(DeclVal<Instance&>())) {
    using Out = decltype(body(DeclVal<Instance&>()));
    auto lease = [&]() noexcept {
        if constexpr (Writes) {
            return registry.ResolveForWrite<Instance>(access, handle);
        } else {
            return registry.Resolve<Instance>(access, handle);
        }
    }();
    if (!lease) {
        return Out::Failure(lease.Error());
    }

    auto target = lease.Value().Get();
    return target ? body(*target.Value()) : Out::Failure(target.Error());
}

template <bool Writes, typename Body>
auto WithAnyInstance(ObjectRegistry& registry, const ObjectAccessContext& access,
                     ObjectHandle handle, Body&& body) noexcept
    -> decltype(body(DeclVal<MaterialInstance&>())) {
#if ROCKS_WITH_EDITOR_DATA
    auto type = registry.AcquireType(access, handle);
    if (type && type.Value().IsA(TypeIdOf<MaterialFunctionInstance>())) {
        return WithInstance<MaterialFunctionInstance, Writes>(registry, access, handle, body);
    }
#endif

    return WithInstance<MaterialInstance, Writes>(registry, access, handle, body);
}

// key가 known의 type 파라미터 하나를 가리키는가다.
bool IsKnownOverride(const material::ParameterKey& key, material::MaterialParameterType type,
                     Span<const MaterialInstanceParameter> known,
                     detail::OverrideMatch match) noexcept {
    for (const MaterialInstanceParameter& parameter : known) {
        if (parameter.type == type && match(key, parameter)) {
            return true;
        }
    }

    return false;
}

// 원소의 값을 종류마다 쓴다.
bool AssignOverride(material::ScalarParameterOverride& item,
                    const MaterialParameterValue& value) noexcept {
    return AssignIfDifferent(item.value, static_cast<float>(value.numbers[0]));
}

bool AssignOverride(material::VectorParameterOverride& item,
                    const MaterialParameterValue& value) noexcept {
    bool changed = AssignIfDifferent(item.value.r, static_cast<float>(value.numbers[0]));
    changed |= AssignIfDifferent(item.value.g, static_cast<float>(value.numbers[1]));
    changed |= AssignIfDifferent(item.value.b, static_cast<float>(value.numbers[2]));
    changed |= AssignIfDifferent(item.value.a, static_cast<float>(value.numbers[3]));
    return changed;
}

bool AssignOverride(material::DoubleVectorParameterOverride& item,
                    const MaterialParameterValue& value) noexcept {
    bool changed = AssignIfDifferent(item.x, value.numbers[0]);
    changed |= AssignIfDifferent(item.y, value.numbers[1]);
    changed |= AssignIfDifferent(item.z, value.numbers[2]);
    changed |= AssignIfDifferent(item.w, value.numbers[3]);
    return changed;
}

bool AssignOverride(material::StaticSwitchOverride& item,
                    const MaterialParameterValue& value) noexcept {
    return AssignIfDifferent(item.value, value.numbers[0] != 0.0);
}

bool AssignOverride(material::DynamicBoolParameterOverride& item,
                    const MaterialParameterValue& value) noexcept {
    return AssignIfDifferent(item.value, value.numbers[0] != 0.0);
}

bool AssignOverride(material::StaticEnumOverride& item,
                    const MaterialParameterValue& value) noexcept {
    return AssignIfDifferent(item.value, static_cast<int32>(value.numbers[0]));
}

bool AssignOverride(material::StaticComponentMaskOverride& item,
                    const MaterialParameterValue& value) noexcept {
    bool changed = AssignIfDifferent(item.r, value.numbers[0] != 0.0);
    changed |= AssignIfDifferent(item.g, value.numbers[1] != 0.0);
    changed |= AssignIfDifferent(item.b, value.numbers[2] != 0.0);
    changed |= AssignIfDifferent(item.a, value.numbers[3] != 0.0);
    return changed;
}

bool AssignOverride(material::AssetParameterOverride& item,
                    const MaterialParameterValue& value) noexcept {
    return AssignIfDifferent(item.value.assetId, AssetId{value.asset});
}

// asset이 type 파라미터에 쓸 수 있는 클래스인가다(아니면 Resolve의 오류).
ErrorCode CheckAssetType(ObjectRegistry& registry, const ObjectAccessContext& access,
                         material::MaterialParameterType type, ObjectHandle asset) noexcept {
    if (type == material::MaterialParameterType::SparseVolumeTexture) {
        return registry.Resolve<SparseVolumeTexture>(access, asset).Error();
    }

    if (type == material::MaterialParameterType::Font) {
        return registry.Resolve<Font>(access, asset).Error();
    }

    return type == material::MaterialParameterType::RuntimeVirtualTexture
               ? registry.Resolve<RuntimeVirtualTexture>(access, asset).Error()
               : registry.Resolve<Texture>(access, asset).Error();
}

// isRemoved(key, type, match)가 참인 override를 모두 지운다.
template <typename Predicate>
Result<bool> RemoveOverridesWhere(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle instance, const Predicate& isRemoved) noexcept {
    return WithAnyInstance<true>(registry, access, instance, [&](auto& target) noexcept {
        constexpr detail::OverrideMatch Match = detail::OverrideMatchOf<decltype(target)>();
        bool changed = false;
        for (const material::MaterialParameterType type : OverrideTypes) {
            auto removed = detail::VisitMaterialOverrides(
                target, type, [&](auto& overrides) noexcept -> Result<bool> {
                    for (usize index = overrides.Size(); index-- > 0;) {
                        if (!isRemoved(overrides[index].key, type, Match)) {
                            continue;
                        }

                        if (auto done =
                                RemoveOverrideAt(registry, access, instance, overrides, index);
                            !done) {
                            return Result<bool>::Failure(done.Error());
                        }

                        changed = true;
                    }

                    return Result<bool>::Success(changed);
                });
            if (!removed && removed.Error() != ErrorCode::Unsupported) {
                return removed;
            }
        }

        return Result<bool>::Success(changed);
    });
}

} // namespace

StringView MaterialParameterOverrideField(material::MaterialParameterType type) noexcept {
    switch (type) {
    case material::MaterialParameterType::Scalar:
        return "scalarOverrides";
    case material::MaterialParameterType::Vector:
        return "vectorOverrides";
    case material::MaterialParameterType::DoubleVector:
        return "doubleVectorOverrides";
    case material::MaterialParameterType::Texture:
        return "textureOverrides";
    case material::MaterialParameterType::TextureCollection:
        return "textureCollectionOverrides";
    case material::MaterialParameterType::Font:
        return "fontOverrides";
    case material::MaterialParameterType::RuntimeVirtualTexture:
        return "virtualTextureOverrides";
    case material::MaterialParameterType::SparseVolumeTexture:
        return "sparseVolumeTextureOverrides";
    case material::MaterialParameterType::ParameterCollection:
        return "collectionOverrides";
    case material::MaterialParameterType::StaticSwitch:
        return "staticSwitchOverrides";
    case material::MaterialParameterType::StaticComponentMask:
        return "staticComponentMaskOverrides";
    case material::MaterialParameterType::StaticEnum:
        return "staticEnumOverrides";
    case material::MaterialParameterType::DynamicBool:
        return "dynamicBoolOverrides";
    }

    return {};
}

Result<bool> SetMaterialParameterOverride(ObjectRegistry& registry,
                                          const ObjectAccessContext& access, ObjectHandle instance,
                                          const MaterialInstanceParameter& parameter,
                                          const MaterialParameterValue& value,
                                          ObjectHandle asset) noexcept {
    const bool isObject = material::HasReferenceValue(parameter.type);
    return WithAnyInstance<true>(registry, access, instance, [&](auto& target) noexcept {
        if (isObject && asset.IsNull() != (value.asset == Guid{})) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        const ParameterOverrideWriter writer(registry, access, instance, parameter,
                                             detail::OverrideMatchOf<decltype(target)>());
        if (isObject) {
            // 원소를 넣기 전에 형을 본다. 넣은 뒤 실패하면 빈 override가 남는다.
            if (!asset.IsNull()) {
                if (const ErrorCode error = CheckAssetType(registry, access, parameter.type, asset);
                    error != ErrorCode::None) {
                    return Result<bool>::Failure(error);
                }
            }

            if (parameter.type == material::MaterialParameterType::Texture) {
                return writer.StoreObject(target.textureOverrides, asset);
            }

            if (parameter.type == material::MaterialParameterType::Font) {
                return writer.StoreFont(target.fontOverrides, asset, value.fontPage);
            }

            return parameter.type == material::MaterialParameterType::SparseVolumeTexture
                       ? writer.StoreObject(target.sparseVolumeTextureOverrides, asset)
                       : writer.StoreObject(target.virtualTextureOverrides, asset);
        }

        return detail::VisitMaterialOverrides(
            target, parameter.type, [&](auto& overrides) noexcept -> Result<bool> {
                return writer.Store(overrides, [&](usize index) noexcept -> Result<bool> {
                    if constexpr (requires { AssignOverride(overrides[index], value); }) {
                        return Result<bool>::Success(AssignOverride(overrides[index], value));
                    } else {
                        // 객체를 가리키는 종류는 위에서 썼다.
                        return Result<bool>::Failure(ErrorCode::InvalidArgument);
                    }
                });
            });
    });
}

Result<bool> ClearMaterialParameterOverride(ObjectRegistry& registry,
                                            const ObjectAccessContext& access,
                                            ObjectHandle instance,
                                            const MaterialInstanceParameter& parameter) noexcept {
    return WithAnyInstance<true>(registry, access, instance, [&](auto& target) noexcept {
        const ParameterOverrideWriter writer(registry, access, instance, parameter,
                                             detail::OverrideMatchOf<decltype(target)>());
        return detail::VisitMaterialOverrides(
            target, parameter.type,
            [&](auto& overrides) noexcept { return writer.Erase(overrides, 0); });
    });
}

Span<const material::MaterialParameterType> MaterialParameterOverrideTypes() noexcept {
    return OverrideTypes;
}

Result<usize> CountUnknownParameterOverrides(ObjectRegistry& registry,
                                             const ObjectAccessContext& access,
                                             ObjectHandle instance,
                                             Span<const MaterialInstanceParameter> known) noexcept {
    return WithAnyInstance<false>(registry, access, instance, [&](const auto& source) noexcept {
        constexpr detail::OverrideMatch Match = detail::OverrideMatchOf<decltype(source)>();
        usize count = 0;
        for (const material::MaterialParameterType type : OverrideTypes) {
            // 배열이 없는 종류는 셀 것이 없다.
            (void)detail::VisitMaterialOverrides(source, type, [&](const auto& overrides) noexcept {
                for (usize index = 0; index < overrides.Size(); ++index) {
                    count += IsKnownOverride(overrides[index].key, type, known, Match) ? 0 : 1;
                }

                return Result<bool>::Success(false);
            });
        }

        return Result<usize>::Success(count);
    });
}

Result<bool> RemoveUnknownParameterOverrides(ObjectRegistry& registry,
                                             const ObjectAccessContext& access,
                                             ObjectHandle instance,
                                             Span<const MaterialInstanceParameter> known) noexcept {
    return RemoveOverridesWhere(registry, access, instance,
                                [known](const material::ParameterKey& key,
                                        material::MaterialParameterType type,
                                        detail::OverrideMatch match) noexcept {
                                    return !IsKnownOverride(key, type, known, match);
                                });
}

Result<bool> RemoveLayerParameterOverrides(ObjectRegistry& registry,
                                           const ObjectAccessContext& access, ObjectHandle instance,
                                           Span<const MaterialLayerScope> scopes) noexcept {
    return RemoveOverridesWhere(
        registry, access, instance,
        [scopes](const material::ParameterKey& key, material::MaterialParameterType,
                 detail::OverrideMatch) noexcept {
            for (const MaterialLayerScope& scope : scopes) {
                if (key.scope.kind == scope.kind && key.scope.layer == scope.layerId) {
                    return true;
                }
            }

            return false;
        });
}

Result<bool> RemoveAllLayerParameterOverrides(ObjectRegistry& registry,
                                              const ObjectAccessContext& access,
                                              ObjectHandle instance) noexcept {
    return RemoveOverridesWhere(registry, access, instance,
                                [](const material::ParameterKey& key,
                                   material::MaterialParameterType,
                                   detail::OverrideMatch) noexcept {
                                    return material::IsLayerStaticScope(key.scope.kind);
                                });
}

} // namespace rocks
