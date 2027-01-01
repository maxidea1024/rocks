#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Material/FontPage.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialDraftDefault.h>
#include <Material/MaterialFontParameters.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialSparseVolumeTextureParameter.h>
#include <Material/MaterialStaticVariantRule.h>
#include <Material/MaterialReferenceTables.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/MaterialParameterReference.h>
#include <MaterialSchema/ParameterKey.h>
#include <Object/ObjectRegistry.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

// 인스턴스 파라미터의 부모 사슬 해석이다(Docs/Design/MaterialSystem 12.9절 MS6a, 6.14절 3항).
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
    target.defaultOwner = source.defaultOwner;
    target.isFont = source.isFont;
    return Result<void>::Success();
}

// 표의 기본값을 저장하지 않은 값으로 바꾼다.
void ReplaceDefaults(Span<const MaterialDraftDefault> drafts,
                     Array<material::MaterialParameterInfo>& parameters) noexcept {
    if (drafts.IsEmpty()) {
        return;
    }

    for (material::MaterialParameterInfo& parameter : parameters) {
        const MaterialDraftDefault* draft = FindMaterialDraftDefault(drafts, parameter);
        if (draft == nullptr) {
            continue;
        }

        for (usize component = 0; component < material::MaterialParameterComponents; ++component) {
            parameter.defaults[component] = draft->values[component];
        }
    }
}

// 인스턴스 하나의 override를 표에 적용한다(먼 쪽부터 부르므로 가까운 인스턴스가 이긴다 — 한
// 인스턴스 안의 같은 키는 처음 것이 이기도록 뒤에서부터 적용한다).
class OverrideApplier {
public:
    OverrideApplier(ObjectRegistry& registry, const ObjectAccessContext& access,
                    const MaterialInstance& instance,
                    Array<material::MaterialParameterInfo>& parameters,
                    Array<ObjectHandle>& textures) noexcept
        : registry_(registry), access_(access), instance_(instance), parameters_(parameters),
          textures_(textures) {
    }

    // 오류: 가상 텍스처를 열지 못함(Resolve의 오류).
    Result<void> Apply() noexcept {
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

        Assets(instance_.textureOverrides, material::MaterialParameterType::Texture);
        Assets(instance_.sparseVolumeTextureOverrides,
               material::MaterialParameterType::SparseVolumeTexture);
        ApplyVirtualTextures();
        ApplyFonts();

        // 아직 적용하지 않는 종류(MS6 후속)는 맞는 파라미터가 있으면 Warning이다.
        Pending(instance_.textureCollectionOverrides,
                material::MaterialParameterType::TextureCollection);
        Pending(instance_.collectionOverrides,
                material::MaterialParameterType::ParameterCollection);
        return Result<void>::Success();
    }

private:
    // 값이 에셋인 override다. 값이 없는 것은 건너뛴다(UE IsValidParameterValue — 부모 값으로
    // 내려간다).
    template <typename List>
    void Assets(const List& overrides, material::MaterialParameterType type) noexcept {
        for (usize at = overrides.Size(); at-- > 0;) {
            const auto& item = overrides[at];
            if (!item.value.Handle().IsNull() && Matching(item.key, type) != nullptr) {
                textures_[index_] = item.value.Handle();
            }
        }
    }

    // 셰이더가 가상 텍스처를 읽는 방식이다. 번역할 때 기본 에셋의 것으로 굳는다.
    struct VirtualTextureRead {
        VirtualTextureContent content = VirtualTextureContent::BaseColor;
        bool isAdaptive = false;

        bool operator==(const VirtualTextureRead&) const noexcept = default;
    };

    Result<VirtualTextureRead> ReadOf(ObjectHandle texture) noexcept {
        using ReadResult = Result<VirtualTextureRead>;
        auto lease = registry_.Resolve<RuntimeVirtualTexture>(access_, texture);
        auto value =
            lease ? lease.Value().Get() : Result<RuntimeVirtualTexture*>::Failure(lease.Error());
        return value ? ReadResult::Success({value.Value()->content, value.Value()->isAdaptive})
                     : ReadResult::Failure(value.Error());
    }

    // 내용의 종류나 페이지 테이블의 방식이 지금 값과 다르거나 에셋을 읽을 수 없으면 그 override만
    // 버린다. 번역된 식이 기본 에셋의 것으로 읽는다(Docs/Design/VirtualTexture 7.5절 5).
    void ApplyVirtualTextures() noexcept {
        const auto& overrides = instance_.virtualTextureOverrides;
        for (usize at = overrides.Size(); at-- > 0;) {
            const auto& item = overrides[at];
            if (item.value.Handle().IsNull() ||
                Matching(item.key, material::MaterialParameterType::RuntimeVirtualTexture) ==
                    nullptr) {
                continue;
            }

            const ObjectHandle current = textures_[index_];
            auto wanted = ReadOf(item.value.Handle());
            auto original = ReadOf(current.IsNull() ? item.value.Handle() : current);
            if (!wanted || !original) {
                Log::Warning(LogMaterialInstance,
                             "Material instance {Asset} cannot read the virtual texture of "
                             "parameter {Parameter} (error {Error}); the parent value is used",
                             instance_.Id(), item.key.parameterId,
                             static_cast<uint32>(wanted ? original.Error() : wanted.Error()));
                continue;
            }

            if (wanted.Value() != original.Value()) {
                Log::Warning(
                    LogMaterialInstance,
                    "Material instance {Asset} overrides virtual texture parameter "
                    "{Parameter} with content {Override} (adaptive {OverrideAdaptive}) but "
                    "the material reads content {Content} (adaptive {Adaptive}); the "
                    "parent value is used",
                    instance_.Id(), item.key.parameterId,
                    static_cast<uint32>(wanted.Value().content), wanted.Value().isAdaptive,
                    static_cast<uint32>(original.Value().content), original.Value().isAdaptive);
                continue;
            }

            textures_[index_] = item.value.Handle();
        }
    }

    // 글꼴을 고른 페이지의 텍스처로 바꿔 넣는다. 페이지를 쓸 수 없으면 그 override만 버린다(6.15절
    // 3항). 재임포트로 페이지 수가 줄면 저장된 번호가 범위를 벗어날 수 있다.
    void ApplyFonts() noexcept {
        const auto& overrides = instance_.fontOverrides;
        for (usize at = overrides.Size(); at-- > 0;) {
            const auto& item = overrides[at];
            if (item.font.Handle().IsNull() ||
                Matching(item.key, material::MaterialParameterType::Font) == nullptr) {
                continue;
            }

            auto page = ResolveFontPage(registry_, access_, item.font.Handle(), item.page);
            if (!page) {
                Log::Warning(LogMaterialInstance,
                             "Material instance {Asset} cannot read the font of parameter "
                             "{Parameter} (error {Error}); the parent value is used",
                             instance_.Id(), item.key.parameterId, page.Error());
                continue;
            }

            if (page.Value().issue != FontPageIssue::None) {
                Log::Warning(LogMaterialInstance,
                             "Material instance {Asset} cannot use font page {Page} of {Count} for "
                             "parameter {Parameter}: {Reason}; the parent value is used",
                             instance_.Id(), item.page, page.Value().pageCount,
                             item.key.parameterId, FontPageIssueText(page.Value().issue));
                continue;
            }

            textures_[index_] = page.Value().texture;
        }
    }

    // 표 항목의 override 종류다. 글꼴 파라미터는 표에 Texture로 적혀 있다(6.15절 5항).
    static material::MaterialParameterType
    OverrideType(const material::MaterialParameterInfo& parameter) noexcept {
        return parameter.isFont ? material::MaterialParameterType::Font : parameter.type;
    }

    // key의 루트 파라미터가 type이면 그 항목이다. 표에 없으면 null(UE처럼 무시), 종류가 다르면
    // Warning 뒤 null이다. 글꼴 파라미터는 글꼴 override만 받는다.
    material::MaterialParameterInfo* Matching(const material::ParameterKey& key,
                                              material::MaterialParameterType type) noexcept {
        const uint32 index = FindParameter(parameters_, key);
        if (index == material::NoMaterialReference) {
            return nullptr;
        }

        material::MaterialParameterInfo& parameter = parameters_[index];
        if (OverrideType(parameter) != type) {
            Log::Warning(LogMaterialInstance,
                         "Material instance {Asset} overrides parameter {Parameter} with a "
                         "{Override} value but the parameter is {Type}; the override is ignored",
                         instance_.Id(), parameter.key.parameterId, static_cast<uint32>(type),
                         static_cast<uint32>(OverrideType(parameter)));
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

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    const MaterialInstance& instance_;
    Array<material::MaterialParameterInfo>& parameters_;
    Array<ObjectHandle>& textures_;
    uint32 index_ = 0;
};

// 종류의 참조 테이블이다(HasReferenceValue인 종류만 부른다).
const Array<ObjectHandle>& ReferenceTableOf(const MaterialReferenceTables& referenced,
                                            material::MaterialParameterType type) noexcept {
    if (type == material::MaterialParameterType::SparseVolumeTexture) {
        return referenced.sparseVolumeTextures;
    }

    return type == material::MaterialParameterType::RuntimeVirtualTexture
               ? referenced.virtualTextures
               : referenced.textures;
}

StringView ReferenceKindName(material::MaterialParameterType type) noexcept {
    if (type == material::MaterialParameterType::SparseVolumeTexture) {
        return "sparse volume texture";
    }

    return type == material::MaterialParameterType::RuntimeVirtualTexture
               ? StringView("virtual texture")
               : StringView("texture");
}

// 파라미터 기본 에셋의 handle이다. 번호 공간은 종류마다 따로다. NoMaterialReference거나 다른 종류면
// null이고, 번호가 테이블 밖이면 CorruptData(Error Log)다.
Result<ObjectHandle> DefaultParameterAsset(const MaterialReferenceTables& referenced,
                                           const material::MaterialParameterInfo& parameter,
                                           AssetId owner) noexcept {
    if (!material::HasReferenceValue(parameter.type) ||
        parameter.texture == material::NoMaterialReference) {
        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    const Array<ObjectHandle>& table = ReferenceTableOf(referenced, parameter.type);
    if (parameter.texture >= table.Size()) {
        Log::Error(LogMaterialInstance,
                   "Material or instance {Asset} parameter {Parameter} names referenced {Kind} "
                   "{Index} of {Count}",
                   owner, parameter.key.parameterId, ReferenceKindName(parameter.type),
                   parameter.texture, static_cast<uint64>(table.Size()));
        return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
    }

    return Result<ObjectHandle>::Success(table[parameter.texture]);
}

// object가 쿠킹 패키지에 있는가(패키지를 찾지 못하면 쿠킹 안 된 것으로 본다 — 경고 쪽).
bool InCookedPackage(ObjectRegistry& registry, const ObjectAccessContext& access,
                     ObjectHandle object) noexcept {
    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return false;
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    if (!package) {
        return false;
    }

    auto pointer = package.Value().Get();
    return pointer && pointer.Value()->Kind() == PackageKind::Cooked;
}

// 변형 표는 렌더의 쿠킹 검증을 거치지 않으므로 쓰기 전에 본다. 잘못됐으면 CorruptData(Error
// Log)다.
Result<void> CheckTable(Span<const material::MaterialParameterInfo> table, AssetId owner) noexcept {
    auto valid = material::ValidateMaterialParameterTable(table);
    if (!valid) {
        Log::Error(LogMaterialInstance,
                   "Material or instance {Asset} has a parameter table that is unsorted, has "
                   "duplicates or has entries of a wrong kind ({Error})",
                   owner, valid.Error());
    }

    return valid;
}

// 주인 표(table)를 사본으로 옮기고 텍스처 표를 주인 번호 공간(referenced — 루트 표 ++ 사슬 레이어
// 표, 12.10절 MS7a 5항)으로 채운다(DefaultParameterAsset). owner는 Log용이다.
Result<void> CopyTable(const MaterialReferenceTables& referenced,
                       Span<const material::MaterialParameterInfo> table, AssetId owner,
                       Array<material::MaterialParameterInfo>& parameters,
                       Array<ObjectHandle>& textures) noexcept {
    parameters.Clear();
    textures.Clear();
    if (auto reserved = parameters.TryReserve(table.Size()); !reserved) {
        return reserved;
    }

    if (auto valid = CheckTable(table, owner); !valid) {
        return valid;
    }

    for (const material::MaterialParameterInfo& source : table) {
        material::MaterialParameterInfo copy(parameters.GetAllocator());
        if (auto copied = CopyParameter(source, copy); !copied) {
            return copied;
        }

        if (auto pushed = parameters.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }

        auto texture = DefaultParameterAsset(referenced, source, owner);
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        if (auto pushed = textures.TryPushBack(texture.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 인스턴스 사슬이다(잎 → 루트 순).
struct InstanceChain {
    ObjectHandle instances[MaxMaterialInstanceChain];
    usize depth = 0;
    // artifact 주인의 사슬 번호다: staticPermutation.artifacts가 빈 것이 아닌 처음 인스턴스, 없으면
    // depth(루트)다.
    usize ownerAt = 0;
    ObjectHandle root{};
    AssetId rootId{};

    ObjectHandle Owner() const noexcept {
        return ownerAt == depth ? root : instances[ownerAt];
    }
};

// material에서 루트 Material까지 부모를 따라간다. 오류는 ResolveMaterialInstanceParameters와 같다.
Result<void> WalkChain(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle material, InstanceChain& chain) noexcept {
    if (material.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    chain.depth = 0;
    chain.ownerAt = MaxMaterialInstanceChain;
    AssetId origin{};
    // 부모가 끊긴 인스턴스(사슬의 마지막으로 연 인스턴스)다.
    AssetId broken{};
    ObjectHandle current = material;
    for (usize step = 0; step <= MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            Log::Warning(LogMaterialInstance, "Material instance {Asset} has no parent material",
                         broken);
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto found = registry.Resolve<Material>(access, current)) {
            auto value = found.Value().Get();
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            chain.root = current;
            chain.rootId = value.Value()->Id();
            break;
        } else if (found.Error() != ErrorCode::TypeMismatch) {
            return Result<void>::Failure(found.Error());
        }

        if (step == MaxMaterialInstanceChain) {
            Log::Error(LogMaterialInstance,
                       "Material instance {Asset} parent chain exceeds {Limit} steps", origin,
                       static_cast<uint64>(MaxMaterialInstanceChain));
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        if (!instance) {
            return Result<void>::Failure(instance.Error());
        }

        auto value = instance.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (step == 0) {
            origin = value.Value()->Id();
        }

        if (chain.ownerAt == MaxMaterialInstanceChain &&
            !value.Value()->staticPermutation.artifacts.IsEmpty()) {
            chain.ownerAt = chain.depth;
        }

        broken = value.Value()->Id();
        chain.instances[chain.depth++] = current;
        current = value.Value()->parent.Handle();
    }

    if (chain.ownerAt == MaxMaterialInstanceChain) {
        chain.ownerAt = chain.depth;
    }

    return Result<void>::Success();
}

// artifact 주인(루트 Material이나 static 변형)의 파라미터 표로 body(표, 주인 에셋)를 부른다.
template <typename Body>
Result<void> WithOwnerTable(ObjectRegistry& registry, const ObjectAccessContext& access,
                            const InstanceChain& chain, Body&& body) noexcept {
    if (chain.ownerAt == chain.depth) {
        auto lease = registry.Resolve<Material>(access, chain.root);
        auto value = lease ? lease.Value().Get() : Result<Material*>::Failure(lease.Error());
        return value ? body(value.Value()->parameters.View(), chain.rootId)
                     : Result<void>::Failure(value.Error());
    }

    auto lease = registry.Resolve<MaterialInstance>(access, chain.Owner());
    auto value = lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
    return value ? body(value.Value()->staticPermutation.parameters.View(), value.Value()->Id())
                 : Result<void>::Failure(value.Error());
}

// 사슬의 override를 표 사본에 덮는다. 루트에 가까운 인스턴스부터 적용한다(잎에 가까운 것이 마지막에
// 덮는다).
Result<void> ApplyChain(ObjectRegistry& registry, const ObjectAccessContext& access,
                        const InstanceChain& chain,
                        Array<material::MaterialParameterInfo>& parameters,
                        Array<ObjectHandle>& textures) noexcept {
    for (usize at = chain.depth; at-- > 0;) {
        auto lease = registry.Resolve<MaterialInstance>(access, chain.instances[at]);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto value = lease.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto applied =
                OverrideApplier(registry, access, *value.Value(), parameters, textures).Apply();
            !applied) {
            return applied;
        }
    }

    return Result<void>::Success();
}

// 쿠킹 안 된 패키지에서 주인보다 잎 쪽 인스턴스의 static override는 반영되지 않는다(조용히 넘기지
// 않는다 — 12.9절 MS6b 9항). 쿠킹 패키지는 쿠커가 같은 규칙(HasMaterialStaticVariantOverrides —
// 12.11절 MS7c)으로 판정했다.
Result<void> WarnUnusedStatics(ObjectRegistry& registry, const ObjectAccessContext& access,
                               const InstanceChain& chain, AssetId owner) noexcept {
    for (usize at = chain.ownerAt; at-- > 0;) {
        auto lease = registry.Resolve<MaterialInstance>(access, chain.instances[at]);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto value = lease.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (HasMaterialStaticVariantOverrides(*value.Value()) &&
            !InCookedPackage(registry, access, chain.instances[at])) {
            Log::Warning(LogMaterialInstance,
                         "Material instance {Asset} has static overrides that no cooked static "
                         "permutation carries; the shader set of {Owner} is used",
                         value.Value()->Id(), owner);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<MaterialInstanceResolution> ResolveMaterialInstanceParameters(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle material,
    Array<material::MaterialParameterInfo>& parameters, Array<ObjectHandle>& textures,
    Span<const MaterialDraftDefault> drafts) noexcept {
    using ResolutionResult = Result<MaterialInstanceResolution>;
    InstanceChain chain;
    if (auto walked = WalkChain(registry, access, material, chain); !walked) {
        return ResolutionResult::Failure(walked.Error());
    }

    MaterialInstanceResolution resolution;
    resolution.root = chain.root;
    resolution.artifactOwner = chain.Owner();
    // 주인 번호 공간이다(12.10절 MS7a 5항).
    MaterialReferenceTables owner(textures.GetAllocator());
    if (auto tables =
            ResolveMaterialReferenceTables(registry, access, resolution.artifactOwner, owner);
        !tables) {
        return ResolutionResult::Failure(tables.Error());
    }

    // 주인 에셋이다(Log용).
    AssetId ownerId{};
    const auto copyTable = [&](Span<const material::MaterialParameterInfo> table,
                               AssetId id) noexcept {
        ownerId = id;
        return CopyTable(owner, table, id, parameters, textures);
    };
    if (auto copied = WithOwnerTable(registry, access, chain, copyTable); !copied) {
        return ResolutionResult::Failure(copied.Error());
    }

    if (auto warned = WarnUnusedStatics(registry, access, chain, ownerId); !warned) {
        return ResolutionResult::Failure(warned.Error());
    }

    ReplaceDefaults(drafts, parameters);
    if (auto applied = ApplyChain(registry, access, chain, parameters, textures); !applied) {
        return ResolutionResult::Failure(applied.Error());
    }

    return ResolutionResult::Success(resolution);
}

Result<void> ApplyMaterialInstanceOverrides(
    ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle material,
    Span<const material::MaterialParameterInfo> table, const MaterialReferenceTables& referenced,
    Array<material::MaterialParameterInfo>& parameters, Array<ObjectHandle>& textures) noexcept {
    InstanceChain chain;
    if (auto walked = WalkChain(registry, access, material, chain); !walked) {
        return walked;
    }

    if (auto copied = CopyTable(referenced, table, chain.rootId, parameters, textures); !copied) {
        return copied;
    }

    return ApplyChain(registry, access, chain, parameters, textures);
}

Result<void> ListMaterialFontParameters(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        ObjectHandle material,
                                        Array<material::ParameterKey>& out) noexcept {
    out.Clear();
    InstanceChain chain;
    if (auto walked = WalkChain(registry, access, material, chain); !walked) {
        return walked;
    }

    const auto list = [&](Span<const material::MaterialParameterInfo> table,
                          AssetId owner) noexcept -> Result<void> {
        if (auto valid = CheckTable(table, owner); !valid) {
            return valid;
        }

        for (const material::MaterialParameterInfo& parameter : table) {
            if (!parameter.isFont) {
                continue;
            }

            material::ParameterKey key(out.GetAllocator());
            if (auto copied = material::CopyParameterKey(parameter.key, key); !copied) {
                return copied;
            }

            if (auto pushed = out.TryPushBack(Move(key)); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    };
    return WithOwnerTable(registry, access, chain, list);
}

Result<ObjectHandle> FindFirstSparseVolumeTextureParameter(ObjectRegistry& registry,
                                                           const ObjectAccessContext& access,
                                                           ObjectHandle material) noexcept {
    using HandleResult = Result<ObjectHandle>;
    InstanceChain chain;
    if (auto walked = WalkChain(registry, access, material, chain); !walked) {
        return HandleResult::Failure(walked.Error());
    }

    // 주인 파라미터 표다(ResolveMaterialInstanceParameters와 같은 주인).
    const Array<material::MaterialParameterInfo>* table = nullptr;
    AssetId ownerId{};
    auto rootLease = registry.Resolve<Material>(access, chain.root);
    auto rootValue =
        rootLease ? rootLease.Value().Get() : Result<Material*>::Failure(rootLease.Error());
    if (!rootValue) {
        return HandleResult::Failure(rootValue.Error());
    }

    // 주인 인스턴스 lease는 표를 보는 동안 쥔다(주인이 루트면 비어 있다).
    auto ownerLease = chain.ownerAt == chain.depth
                          ? Result<Borrow<MaterialInstance>>::Failure(ErrorCode::NotFound)
                          : registry.Resolve<MaterialInstance>(access, chain.Owner());
    if (chain.ownerAt == chain.depth) {
        table = &rootValue.Value()->parameters;
        ownerId = rootValue.Value()->Id();
    } else {
        auto ownerValue = ownerLease ? ownerLease.Value().Get()
                                     : Result<MaterialInstance*>::Failure(ownerLease.Error());
        if (!ownerValue) {
            return HandleResult::Failure(ownerValue.Error());
        }

        table = &ownerValue.Value()->staticPermutation.parameters;
        ownerId = ownerValue.Value()->Id();
    }

    if (auto valid = CheckTable(table->View(), ownerId); !valid) {
        return HandleResult::Failure(valid.Error());
    }

    // ParameterKey 순 처음 SVT 파라미터다(UE는 삽입 순 — 6.14절 3항 편차).
    const material::MaterialParameterInfo* first = nullptr;
    for (const material::MaterialParameterInfo& parameter : *table) {
        if (parameter.type == material::MaterialParameterType::SparseVolumeTexture) {
            first = &parameter;
            break;
        }
    }

    if (first == nullptr) {
        return HandleResult::Success(ObjectHandle{});
    }

    // 잎에 가장 가까운 null 아닌 override다(한 인스턴스 안에서는 처음 것).
    for (usize at = 0; at < chain.depth; ++at) {
        auto lease = registry.Resolve<MaterialInstance>(access, chain.instances[at]);
        auto value =
            lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
        if (!value) {
            return HandleResult::Failure(value.Error());
        }

        const auto& overrides = value.Value()->sparseVolumeTextureOverrides;
        for (usize item = 0; item < overrides.Size(); ++item) {
            if (!overrides[item].value.Handle().IsNull() &&
                material::CompareParameterKeys(overrides[item].key, first->key) == 0) {
                return HandleResult::Success(overrides[item].value.Handle());
            }
        }
    }

    if (first->texture == material::NoMaterialReference) {
        return HandleResult::Success(ObjectHandle{});
    }

    // 주인 SVT 번호 공간(루트 표 ++ 루트 쪽 → 주인 레이어 표)에서 번호를 찾는다(표 사본 없이).
    usize index = first->texture;
    const auto& rootTable = rootValue.Value()->referencedSparseVolumeTextures;
    if (index < rootTable.Size()) {
        return HandleResult::Success(rootTable[index]);
    }

    index -= rootTable.Size();
    usize count = rootTable.Size();
    for (usize at = chain.depth; at-- > chain.ownerAt;) {
        auto lease = registry.Resolve<MaterialInstance>(access, chain.instances[at]);
        auto value =
            lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
        if (!value) {
            return HandleResult::Failure(value.Error());
        }

        const auto& layer = value.Value()->layerSparseVolumeTextures;
        count += layer.Size();
        if (index < layer.Size()) {
            return HandleResult::Success(layer[index]);
        }

        index -= layer.Size();
    }

    Log::Error(LogMaterialInstance,
               "Material or instance {Asset} parameter {Parameter} names referenced {Kind} {Index} "
               "of {Count}",
               ownerId, first->key.parameterId, StringView("sparse volume texture"), first->texture,
               static_cast<uint64>(count));
    return HandleResult::Failure(ErrorCode::CorruptData);
}

} // namespace rocks
