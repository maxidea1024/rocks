#include <Base/Compiler.h>

#include <PlumeCook/PlumeStaticSwitchMaterial.h>

#include "PlumeCookLog.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/DerivedAssetBuildContext.h>
#include <AssetDatabase/DerivedAssetDescription.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/DerivedAsset.h>
#include <Core/Diagnostics/Log.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialDerivedInstance.h>
#include <MaterialCook/MaterialInstanceParameter.h>
#include <MaterialCook/MaterialInstanceParameterList.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>
#include <MaterialCook/MaterialParameterValue.h>
#include <MaterialSchema/VertexInputUsage.h>

// static bool 머티리얼 파생 에셋 생성기다(Docs/Design/Plume/10-Renderers/
// 10.19-Pu6dMaterialContract.ko.md 10.19.5절).
namespace rocks {

namespace {

// 레시피 값을 읽고 정점 입력이 생성기가 아는 것인지 본다(Sprite·Ribbon·Mesh — Mesh는 쓰는 슬롯
// 머티리얼마다 레시피, 10.21-Pu7eRenderConnection.ko.md 10.21.6절 PU7e5b).
Result<void> ReadStaticSwitchRecipe(StringView text, StringView& vertexInput,
                                    Array<PlumeStaticSwitchValue>& values) noexcept {
    if (auto decoded = DecodePlumeStaticSwitchRecipe(text, vertexInput, values); !decoded) {
        return decoded;
    }

    if (vertexInput != material::PlumeSpriteVertexInputName &&
        vertexInput != material::PlumeRibbonVertexInputName &&
        vertexInput != material::PlumeMeshVertexInputName) {
        values.Clear();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA

// 원본의 static switch 매개변수 가운데 이름이 같은 것마다 값을 덮는다. 없는 이름은 Warning이다.
Result<void> OverrideStaticSwitches(const DerivedAssetBuildContext& context,
                                    Span<const PlumeStaticSwitchValue> values) noexcept {
    ObjectRegistry& registry = context.packages.Registry();
    const ObjectAccessContext access = context.packages.Access();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MaterialCookCatalog catalog(context.allocator, *names);
    if (auto ready = catalog.Initialize(); !ready) {
        return ready;
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(context.packages, opens);
    const MaterialCookGatherContext gather{
        .registry = &registry, .access = access, .opener = &opener, .nodes = &catalog.Nodes()};
    Array<MaterialInstanceParameter> parameters(context.allocator);
    if (auto listed =
            ListMaterialInstanceParameters(gather, catalog, nullptr, context.asset, parameters);
        !listed) {
        return listed;
    }

    for (const PlumeStaticSwitchValue& value : values) {
        bool found = false;
        for (const MaterialInstanceParameter& parameter : parameters) {
            if (parameter.type != material::MaterialParameterType::StaticSwitch ||
                CompareIgnoringAsciiCase(parameter.name.View(), value.name.View()) != 0) {
                continue;
            }

            found = true;
            MaterialParameterValue set;
            set.numbers[0] = value.value ? 1.0 : 0.0;
            if (auto changed = SetMaterialParameterOverride(registry, access, context.asset,
                                                            parameter, set, ObjectHandle{});
                !changed) {
                return Result<void>::Failure(changed.Error());
            }
        }

        if (!found) {
            auto id = DerivedAssetId(context.recipe);
            Log::Warning(LogPlumeCook,
                         "Plume static switch material {Asset} (parent {Source}): the material has "
                         "no static switch parameter named {Name}; the binding is ignored",
                         id ? id.Value() : AssetId{}, context.recipe.source, value.name.View());
        }
    }

    return Result<void>::Success();
}

#endif

} // namespace

Result<void> PlumeStaticSwitchMaterial::Describe(const DerivedAssetRecipeView& recipe,
                                                 DerivedAssetDescription& out) const noexcept {
    Array<PlumeStaticSwitchValue> values(out.tags.GetAllocator());
    StringView vertexInput;
    if (auto read = ReadStaticSwitchRecipe(recipe.value, vertexInput, values); !read) {
        return read;
    }

    return DescribeMaterialDerivedInstance(recipe.source, out);
}

Result<void>
PlumeStaticSwitchMaterial::Build(const DerivedAssetBuildContext& context) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    Array<PlumeStaticSwitchValue> values(context.allocator);
    StringView vertexInput;
    if (auto read = ReadStaticSwitchRecipe(context.recipe.value, vertexInput, values); !read) {
        return read;
    }

    if (auto linked = LinkMaterialDerivedInstance(context); !linked) {
        return linked;
    }

    if (auto overridden = OverrideStaticSwitches(context, values.View()); !overridden) {
        return overridden;
    }

    auto filled = FillMaterialDerivedInstance(
        context, [&](NamePool& names, MaterialInstance& instance) noexcept {
            return UseOnlyVertexInput(names, vertexInput, instance.traitOverrides);
        });
    if (!filled) {
        return filled;
    }

    return SyncMaterialDerivedInstance(context);
#else
    (void)context;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks
