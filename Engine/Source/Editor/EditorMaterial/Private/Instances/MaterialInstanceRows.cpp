#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceRows.h"

#include "MaterialInstanceAssets.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <CurveAtlas/ColorCurveAtlas.generated.h>
#include <CurveAtlas/ColorCurveAtlas.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialPostProcessResolution.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialInstanceGraphFacts.h>
#include <MaterialCook/MaterialInstanceParameterList.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialParameterReference.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.generated.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

using material::MaterialParameterType;

constexpr StringView CurveAtlasRowNode = "Material.CurveAtlasRowParameter";
constexpr StringView ChannelMaskNode = "Material.ChannelMaskParameter";
constexpr StringView AtlasField = "atlas";
constexpr StringView AtlasIdField = "assetId";
constexpr StringView TraitOverridesField = "traitOverrides";
constexpr StringView SceneTextureOverridesField = "userSceneTextureOverrides";

// 켜고 끌 수 있는 사용 대상이다. 머티리얼이 다른 이름을 선언했으면 그 이름의 줄이 더 생긴다.
// 사람이 켜고 끄는 사용 대상이다. Polyte는 쿠커가 정하므로 없다(PolyteVertexInputName).
constexpr Span<const StringView> KnownVertexInputs[] = {
    material::MeshVertexInputNames, Span<const StringView>(&material::TerrainVertexInputName, 1),
    material::PlumeVertexInputNames,
    Span<const StringView>(&material::RenderTargetQuadVertexInputName, 1)};

bool HasNodeType(NamePool& names, const MaterialInstanceParameter& parameter,
                 StringView type) noexcept {
    const auto name = names.Acquire(parameter.nodeType);
    return name && name.Value().View() == type;
}

// 종류의 칸이다. 에셋 클래스가 아직 없는 종류는 칸이 없다(텍스처 컬렉션, 파라미터 컬렉션).
MaterialInstanceCell CellOf(MaterialParameterType type) noexcept {
    switch (type) {
    case MaterialParameterType::Scalar:
        return MaterialInstanceCell::Scalar;
    case MaterialParameterType::Vector:
        return MaterialInstanceCell::Color;
    case MaterialParameterType::DoubleVector:
        return MaterialInstanceCell::Vector;
    case MaterialParameterType::Texture:
        return MaterialInstanceCell::Texture;
    case MaterialParameterType::SparseVolumeTexture:
        return MaterialInstanceCell::SparseVolumeTexture;
    case MaterialParameterType::RuntimeVirtualTexture:
        return MaterialInstanceCell::VirtualTexture;
    case MaterialParameterType::StaticSwitch:
    case MaterialParameterType::DynamicBool:
        return MaterialInstanceCell::Toggle;
    case MaterialParameterType::StaticComponentMask:
        return MaterialInstanceCell::Mask;
    case MaterialParameterType::StaticEnum:
        return MaterialInstanceCell::Number;
    case MaterialParameterType::Font:
        return MaterialInstanceCell::Font;
    case MaterialParameterType::TextureCollection:
    case MaterialParameterType::ParameterCollection:
        return MaterialInstanceCell::None;
    }

    return MaterialInstanceCell::None;
}

// row가 가리키는 커브 atlas의 커브를 채운다. atlas가 없거나 열 수 없으면 비워 둔다.
Result<void> ReadAtlasCurves(EditorPackageSet& packages, Array<AssetId>& assets,
                             MaterialInstanceRow& row) noexcept {
    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(
        scratch, row.parameter.properties.View(),
        GeneratedType<material::CurveAtlasRowParameterProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto reference = reader.Value().OpenStruct(
        AtlasField, GeneratedType<material::MaterialAssetReference>::Schema());
    if (!reference) {
        return Result<void>::Failure(reference.Error());
    }

    auto id = reference.Value().ReadGuid(AtlasIdField, Guid{});
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    if (id.Value() == Guid{}) {
        return Result<void>::Success();
    }

    if (auto tracked = assets.TryPushBack(AssetId{id.Value()}); !tracked) {
        return tracked;
    }

    const auto atlas = OpenMaterialAsset(packages, AssetId{id.Value()});
    if (!atlas) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = packages.Registry();
    auto lease = registry.Resolve<ColorCurveAtlas>(packages.Access(), atlas.Value());
    if (!lease) {
        return Result<void>::Success();
    }

    auto source = lease.Value().Get();
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    for (usize index = 0; index < source.Value()->curves.Size(); ++index) {
        // 읽지 못한 커브의 자리도 있어야 행 번호가 맞다.
        const auto curve = MaterialAssetIdOf(packages, source.Value()->curves[index]);
        if (auto added = row.curves.TryPushBack(curve ? curve.Value() : AssetId{}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendParameterRows(EditorPackageSet& packages,
                                 Array<MaterialInstanceParameter>& parameters,
                                 MaterialInstanceRows& out) noexcept {
    NamePool& names = *packages.Registry().Names();
    for (MaterialInstanceParameter& parameter : parameters) {
        MaterialInstanceRow row(out.rows.GetAllocator());
        row.cell =
            parameter.usesPrimitiveData ? MaterialInstanceCell::None : CellOf(parameter.type);
        row.parameter = Move(parameter);
        if (row.cell == MaterialInstanceCell::Color &&
            HasNodeType(names, row.parameter, ChannelMaskNode)) {
            row.cell = MaterialInstanceCell::Channel;
        }

        if (row.cell == MaterialInstanceCell::Scalar &&
            HasNodeType(names, row.parameter, CurveAtlasRowNode)) {
            row.cell = MaterialInstanceCell::Curve;
            if (auto read = ReadAtlasCurves(packages, out.assets, row); !read) {
                return read;
            }
        }

        if (auto added = out.rows.TryPushBack(Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendKeyRow(MaterialInstanceRowKind kind, MaterialInstanceCell cell, Name key,
                          Array<MaterialInstanceRow>& out) noexcept {
    for (const MaterialInstanceRow& row : out) {
        if (row.kind == kind && row.key == key) {
            return Result<void>::Success();
        }
    }

    MaterialInstanceRow row(out.GetAllocator());
    row.kind = kind;
    row.cell = cell;
    row.key = key;
    return out.TryPushBack(Move(row));
}

Result<void> AppendVertexInputRows(Span<const Name> names,
                                   Array<MaterialInstanceRow>& out) noexcept {
    for (const Name name : names) {
        if (auto added = AppendKeyRow(MaterialInstanceRowKind::VertexInput,
                                      MaterialInstanceCell::Toggle, name, out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// asset(Material이나 MaterialInstance)의 유효한 사용 대상이다.
Result<void> ReadVertexInputs(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle asset, CookDependencyOpener& opener,
                              Array<Name>& out) noexcept {
    out.Clear();
    SystemAllocator scratch;
    MaterialStaticVariantInputs inputs(scratch);
    inputs.root = asset;
    if (!registry.Resolve<Material>(access, asset)) {
        if (auto resolved =
                ResolveMaterialStaticVariantInputs(registry, access, asset, inputs, &opener);
            !resolved) {
            return resolved;
        }
    }

    auto lease = registry.Resolve<Material>(access, inputs.root);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto root = lease.Value().Get();
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    const auto append = [&](Span<const Name> names) noexcept -> Result<void> {
        for (const Name name : names) {
            if (inputs.removedVertexInputs.Contains(name) || out.Contains(name)) {
                continue;
            }

            if (auto added = out.TryPushBack(name); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };
    if (auto declared = append(root.Value()->usage.vertexInputs.View()); !declared) {
        return declared;
    }

    return append(inputs.addedVertexInputs.View());
}

// 줄을 읽는 동안의 부모와, 사슬을 적용한 판으로 읽는 길이다.
struct ParentReading {
    // 적용한 판의 부모다.
    ObjectHandle parent{};
    MaterialRootSubstitute root{};
    CookDependencyOpener& opener;
};

Result<ParentReading> ReadParent(EditorPackageSet& packages, AppliedAssetReader* applied,
                                 const MaterialInstance& instance,
                                 CookDependencyOpener& opener) noexcept {
    const ObjectHandle parent = instance.parent.Handle();
    auto root = FindAppliedMaterialRoot(packages, applied, parent);
    if (!root) {
        return Result<ParentReading>::Failure(root.Error());
    }

    // 바로 위의 부모가 인스턴스여도 적용한 판이다.
    auto read = parent.IsNull() ? Result<ObjectHandle>::Success(parent) : opener.Substitute(parent);
    return read ? Result<ParentReading>::Success(
                      {.parent = read.Value(), .root = root.Value(), .opener = opener})
                : Result<ParentReading>::Failure(read.Error());
}

// 인스턴스의 값을 빌린 객체에서 읽는다. function이 있으면 덮은 파라미터를 거기서 읽는다.
Result<void> ReadRowValue(EditorPackageSet& packages, const MaterialInstance& instance,
                          const MaterialFunctionInstance* function, const ParentReading& parent,
                          const Array<Name>& parentInputs, MaterialInstanceRow& row) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    row.own = MaterialInstanceRowValue{};
    row.inherited = MaterialParameterValue{};
    switch (row.kind) {
    case MaterialInstanceRowKind::Parameter: {
        if (auto read = ReadMaterialParameterValue(registry, access, parent.parent, row.parameter,
                                                   row.inherited, &parent.opener);
            !read) {
            return read;
        }

        auto found = function != nullptr
                         ? FindMaterialParameterOverride(registry, access, *function, row.parameter,
                                                         row.own.value)
                         : FindMaterialParameterOverride(registry, access, instance, row.parameter,
                                                         row.own.value);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        row.own.isOverridden = found.Value();
        break;
    }
    case MaterialInstanceRowKind::VertexInput: {
        row.inherited.numbers[0] = parentInputs.Contains(row.key) ? 1.0 : 0.0;
        // 둘 다에 있으면 켠 것이 이긴다(ResolveMaterialStaticVariantInputs와 같다).
        const bool isRemoved = instance.traitOverrides.removedVertexInputs.Contains(row.key);
        const bool isAdded = instance.traitOverrides.addedVertexInputs.Contains(row.key);
        row.own.isOverridden = isRemoved || isAdded;
        row.own.value.numbers[0] = isAdded ? 1.0 : 0.0;
        break;
    }
    case MaterialInstanceRowKind::SceneTexture:
        for (const UserSceneTextureOverride& entry : instance.userSceneTextureOverrides) {
            if (entry.key == row.key && !entry.value.IsNone()) {
                row.own.sceneTexture = entry.value;
                row.own.isOverridden = true;
                break;
            }
        }

        break;
    }

    if (!row.own.isOverridden) {
        row.own.value = row.inherited;
    }

    return Result<void>::Success();
}

// 부모의 사용 대상과 후처리 이름의 줄이다.
Result<void> AppendParentRows(EditorPackageSet& packages, const MaterialInstance& instance,
                              const ParentReading& parent, Span<const Name> sceneTextures,
                              MaterialInstanceRows& out) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    SystemAllocator scratch;
    Array<Name> inputs(scratch);
    for (const Span<const StringView>& known : KnownVertexInputs) {
        for (const StringView text : known) {
            auto name = registry.Names()->TryIntern(text);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (auto added = inputs.TryPushBack(name.Value()); !added) {
                return added;
            }
        }
    }

    Array<Name> declared(scratch);
    if (auto read = ReadVertexInputs(registry, access, parent.parent, parent.opener, declared);
        !read) {
        return read;
    }

    const Span<const Name> lists[] = {inputs.View(), declared.View(),
                                      instance.traitOverrides.addedVertexInputs.View(),
                                      instance.traitOverrides.removedVertexInputs.View()};
    for (const Span<const Name>& names : lists) {
        if (auto added = AppendVertexInputRows(names, out.rows); !added) {
            return added;
        }
    }

    material::MaterialPostProcessTraits traits;
    Array<UserSceneTextureOverride> overrides(scratch);
    auto post =
        ResolveMaterialPostProcess(registry, access, parent.parent, traits, overrides, parent.root);
    if (!post) {
        return Result<void>::Failure(post.Error());
    }

    // tone mapping을 갈음하는 머티리얼은 이름을 바꿀 수 없다(UE와 같다).
    if (!post.Value() || traits.location == material::BlendableLocation::ReplacingTonemapper) {
        return Result<void>::Success();
    }

    for (const Name name : sceneTextures) {
        if (auto added = AppendKeyRow(MaterialInstanceRowKind::SceneTexture,
                                      MaterialInstanceCell::SceneTexture, name, out.rows);
            !added) {
            return added;
        }
    }

    return AppendKeyRow(MaterialInstanceRowKind::SceneTexture, MaterialInstanceCell::SceneTexture,
                        Name{}, out.rows);
}

Result<void> ListRows(EditorPackageSet& packages, const MaterialCookCatalog& catalog,
                      ObjectHandle instance, AppliedAssetReader* applied, ObjectHandle function,
                      MaterialInstanceRows& out) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto lease = registry.Resolve<MaterialInstance>(access, instance);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto source = lease.Value().Get();
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    if (source.Value()->parent.Handle().IsNull()) {
        return Result<void>::Success();
    }

    SystemAllocator scratch;
    Array<MaterialInstanceParameter> parameters(out.rows.GetAllocator());
    MaterialInstanceGraphFacts facts(scratch);
    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, applied, AssetId{});
    const MaterialCookGatherContext gather{
        .registry = &registry, .access = access, .opener = &opener, .nodes = &catalog.Nodes()};
    auto listed =
        ListMaterialInstanceParameters(gather, catalog, nullptr, instance, parameters, &facts);
    if (auto kept = out.assets.TryAppend(facts.assets.View()); !kept) {
        return kept;
    }

    if (!listed) {
        return listed;
    }

    auto unknown = CountUnknownParameterOverrides(
        registry, access, function.IsNull() ? instance : function, parameters.View());
    if (!unknown) {
        return Result<void>::Failure(unknown.Error());
    }

    out.unknownOverrides = unknown.Value();
    out.usesSubsurfaceProfile = facts.usesSubsurfaceProfile;
    out.usesSpecularProfile = facts.usesSpecularProfile;
    out.usesToonProfile = facts.usesToonProfile;
    if (auto added = AppendParameterRows(packages, parameters, out); !added) {
        return added;
    }

    if (!function.IsNull()) {
        for (MaterialInstanceRow& row : out.rows) {
            if (row.parameter.type == MaterialParameterType::DynamicBool) {
                row.cell = MaterialInstanceCell::None;
            }
        }

        return ReadMaterialInstanceRowValues(packages, instance, out.rows.View(), applied,
                                             function);
    }

    auto parent = ReadParent(packages, applied, *source.Value(), opener);
    if (!parent) {
        return Result<void>::Failure(parent.Error());
    }

    if (auto added = AppendParentRows(packages, *source.Value(), parent.Value(),
                                      facts.sceneTextures.View(), out);
        !added) {
        return added;
    }

    return ReadMaterialInstanceRowValues(packages, instance, out.rows.View(), applied);
}

// names에 name이 있거나 없게 한다. 바뀌었으면 참이다.
Result<bool> SetListed(Array<Name>& names, Name name, bool isListed) noexcept {
    bool changed = false;
    for (usize index = names.Size(); index-- > 0;) {
        if (names[index] == name && !isListed) {
            (void)names.TryRemoveAt(index);
            changed = true;
        }
    }

    if (!isListed || names.Contains(name)) {
        return Result<bool>::Success(changed);
    }

    auto added = names.TryPushBack(name);
    return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
}

Result<bool> WriteVertexInput(material::MaterialTraitOverrides& traits, Name name,
                              const MaterialInstanceRowValue& value) noexcept {
    const bool isOn = value.value.numbers[0] != 0.0;
    auto added = SetListed(traits.addedVertexInputs, name, value.isOverridden && isOn);
    if (!added) {
        return added;
    }

    auto removed = SetListed(traits.removedVertexInputs, name, value.isOverridden && !isOn);
    return removed ? Result<bool>::Success(added.Value() || removed.Value()) : Move(removed);
}

Result<bool> WriteSceneTexture(Array<UserSceneTextureOverride>& overrides, Name key,
                               Name value) noexcept {
    bool changed = false;
    bool isStored = value.IsNone();
    for (usize index = 0; index < overrides.Size();) {
        if (!(overrides[index].key == key)) {
            ++index;
            continue;
        }

        if (isStored) {
            (void)overrides.TryRemoveAt(index);
            changed = true;
            continue;
        }

        isStored = true;
        changed = changed || !(overrides[index].value == value);
        overrides[index++].value = value;
    }

    if (isStored) {
        return Result<bool>::Success(changed);
    }

    auto added = overrides.TryPushBack(UserSceneTextureOverride{.key = key, .value = value});
    return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
}

} // namespace

Result<void> ListMaterialInstanceRows(EditorPackageSet& packages,
                                      const MaterialCookCatalog& catalog, ObjectHandle instance,
                                      MaterialInstanceRows& out, AppliedAssetReader* applied,
                                      ObjectHandle function) noexcept {
    out.rows.Clear();
    out.assets.Clear();
    out.unknownOverrides = 0;
    out.usesSubsurfaceProfile = false;
    out.usesSpecularProfile = false;
    out.usesToonProfile = false;
    auto listed = ListRows(packages, catalog, instance, applied, function, out);
    if (!listed) {
        out.rows.Clear();
        out.unknownOverrides = 0;
        out.usesSubsurfaceProfile = false;
        out.usesSpecularProfile = false;
        out.usesToonProfile = false;
    }

    return listed;
}

Result<void> ReadMaterialInstanceRowValues(EditorPackageSet& packages, ObjectHandle instance,
                                           Span<MaterialInstanceRow> rows,
                                           AppliedAssetReader* applied,
                                           ObjectHandle function) noexcept {
    if (rows.IsEmpty()) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto lease = registry.Resolve<MaterialInstance>(access, instance);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto source = lease.Value().Get();
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    Borrow<MaterialFunctionInstance> functionLease;
    const MaterialFunctionInstance* own = nullptr;
    if (!function.IsNull()) {
        auto borrowed = registry.Resolve<MaterialFunctionInstance>(access, function);
        auto read = borrowed ? borrowed.Value().Get()
                             : Result<MaterialFunctionInstance*>::Failure(borrowed.Error());
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        own = read.Value();
        functionLease = Move(borrowed.Value());
    }

    SystemAllocator scratch;
    Array<Name> inputs(scratch);
    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, applied, AssetId{});
    auto parent = ReadParent(packages, applied, *source.Value(), opener);
    if (!parent) {
        return Result<void>::Failure(parent.Error());
    }

    if (auto read = ReadVertexInputs(registry, access, parent.Value().parent, opener, inputs);
        !read) {
        return read;
    }

    for (MaterialInstanceRow& row : rows) {
        if (auto read = ReadRowValue(packages, *source.Value(), own, parent.Value(), inputs, row);
            !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

StringView MaterialInstanceRowField(const MaterialInstanceRow& row) noexcept {
    switch (row.kind) {
    case MaterialInstanceRowKind::Parameter:
        return MaterialParameterOverrideField(row.parameter.type);
    case MaterialInstanceRowKind::VertexInput:
        return TraitOverridesField;
    case MaterialInstanceRowKind::SceneTexture:
        return SceneTextureOverridesField;
    }

    return {};
}

Result<ObjectHandle> OpenMaterialParameterAsset(EditorPackageSet& packages,
                                                MaterialParameterType type,
                                                const MaterialParameterValue& value) noexcept {
    return material::HasReferenceValue(type) ? OpenMaterialAsset(packages, AssetId{value.asset})
                                             : Result<ObjectHandle>::Success(ObjectHandle{});
}

Result<ObjectHandle> OpenMaterialInstanceRowAsset(EditorPackageSet& packages,
                                                  const MaterialInstanceRow& row,
                                                  const MaterialInstanceRowValue& value) noexcept {
    return row.kind == MaterialInstanceRowKind::Parameter && value.isOverridden
               ? OpenMaterialParameterAsset(packages, row.parameter.type, value.value)
               : Result<ObjectHandle>::Success(ObjectHandle{});
}

Result<bool> WriteMaterialInstanceRow(EditorPackageSet& packages, ObjectHandle instance,
                                      const MaterialInstanceRow& row,
                                      const MaterialInstanceRowValue& value,
                                      ObjectHandle asset) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    if (row.kind == MaterialInstanceRowKind::Parameter) {
        return value.isOverridden
                   ? SetMaterialParameterOverride(registry, access, instance, row.parameter,
                                                  value.value, asset)
                   : ClearMaterialParameterOverride(registry, access, instance, row.parameter);
    }

    auto lease = registry.ResolveForWrite<MaterialInstance>(access, instance);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    auto target = lease.Value().Get();
    if (!target) {
        return Result<bool>::Failure(target.Error());
    }

    return row.kind == MaterialInstanceRowKind::VertexInput
               ? WriteVertexInput(target.Value()->traitOverrides, row.key, value)
               : WriteSceneTexture(target.Value()->userSceneTextureOverrides, row.key,
                                   value.isOverridden ? value.sceneTexture : Name{});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
