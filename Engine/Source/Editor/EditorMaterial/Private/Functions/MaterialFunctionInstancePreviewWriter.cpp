#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialFunctionInstancePreviewWriter.h"

#include "MaterialTemporaryAsset.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialFunctionChain.h>
#include <MaterialCook/MaterialFunctionInstancePreview.h>
#include <MaterialCook/MaterialFunctionPreview.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// 바탕 사본의 id를 만드는 도메인이다. 바꾸면 쿠킹 결과가 새로 쌓인다.
constexpr StringView FunctionInstanceBaseIdDomain = "MaterialEditor.FunctionInstanceBase";

struct FunctionInstanceFill {
    CookDependencyOpener& opener;
    const material::MaterialNodeSnapshot& nodes;
    const MaterialFunctionChain& chain;
    // 사본 인스턴스의 부모와 그 id다(바탕을 쓸 때는 비었다).
    ObjectHandle parent{};
    AssetId base{};
};

Result<void> FillFunctionInstanceBase(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle made, void* user) noexcept {
    const FunctionInstanceFill& fill = *static_cast<const FunctionInstanceFill*>(user);
    const MaterialCookGatherContext gather{
        .registry = &registry, .access = access, .opener = &fill.opener, .nodes = &fill.nodes};
    return BuildFunctionPreviewMaterial(gather, fill.chain.function, made);
}

Result<void> FillFunctionInstanceCopy(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle made, void* user) noexcept {
    const FunctionInstanceFill& fill = *static_cast<const FunctionInstanceFill*>(user);
    const MaterialCookGatherContext gather{
        .registry = &registry, .access = access, .opener = &fill.opener, .nodes = &fill.nodes};
    return BuildFunctionInstancePreview(
        gather, {.instances = fill.chain.Instances(), .parent = fill.parent, .root = fill.base},
        made);
}

// 붙잡은 인스턴스의 사슬을 읽는다. 끝에 함수가 없으면 보일 것이 없다.
Result<void> ReadHeldChain(EditorPackageSet& packages, AssetId instance,
                           CookDependencyOpener& opener,
                           const material::MaterialNodeSnapshot& nodes,
                           MaterialFunctionChain& out) noexcept {
    const EditorPackageInfo* package = packages.Find(instance);
    if (package == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto object = packages.Registry().FindChild(packages.Access(), package->package, StringView());
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    const MaterialCookGatherContext gather{.registry = &packages.Registry(),
                                           .access = packages.Access(),
                                           .opener = &opener,
                                           .nodes = &nodes};
    if (auto read = ReadMaterialFunctionChain(gather, object.Value(), out); !read) {
        return read;
    }

    return out.function.IsNull() ? Result<void>::Failure(ErrorCode::DependencyFailed)
                                 : Result<void>::Success();
}

Result<void> WriteFunctionInstanceBase(EditorPackageSet& packages, AssetId instance, AssetId base,
                                       StringView path, AppliedAssetReader* applied) noexcept {
    const auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, applied, instance);
    MaterialFunctionChain chain;
    if (auto read = ReadHeldChain(packages, instance, opener, *nodes.Value(), chain); !read) {
        return read;
    }

    FunctionInstanceFill fill{.opener = opener, .nodes = *nodes.Value(), .chain = chain};
    return packages.WriteDerivedCopy(instance, base, GeneratedType<Material>::Id(),
                                     &FillFunctionInstanceBase, &fill, path);
}

Result<void> WriteFunctionInstanceCopy(EditorPackageSet& packages, AssetId instance,
                                       AssetId preview, StringView path,
                                       AppliedAssetReader* applied) noexcept {
    const auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, applied, instance);
    MaterialFunctionChain chain;
    if (auto read = ReadHeldChain(packages, instance, opener, *nodes.Value(), chain); !read) {
        return read;
    }

    // 부모 참조는 패키지의 id로 적힌다. 바탕의 내용은 이미 따로 썼으므로 여기서는 비어 있어도 된다.
    const AssetId base = MaterialFunctionInstanceBaseId(instance);
    MaterialTemporaryAsset parent(packages);
    if (auto made = parent.Make(base, GeneratedType<Material>::Id()); !made) {
        return made;
    }

    FunctionInstanceFill fill{.opener = opener,
                              .nodes = *nodes.Value(),
                              .chain = chain,
                              .parent = parent.Object(),
                              .base = base};
    return packages.WriteDerivedCopy(instance, preview, GeneratedType<MaterialInstance>::Id(),
                                     &FillFunctionInstanceCopy, &fill, path);
}

} // namespace

AssetId MaterialFunctionInstanceBaseId(AssetId instance) noexcept {
    return AssetId{DeriveGuid(FunctionInstanceBaseIdDomain, instance.value, Guid{})};
}

AssetPreviewWriter MakeMaterialFunctionInstancePreviewWriter(AppliedAssetReader* applied) noexcept {
    return AssetPreviewWriter::CreateLambda([applied](EditorPackageSet& packages, AssetId instance,
                                                      AssetId preview, StringView path) noexcept {
        return WriteFunctionInstanceCopy(packages, instance, preview, path, applied);
    });
}

AssetPreviewBase MakeMaterialFunctionInstancePreviewBase(AssetId instance,
                                                         AppliedAssetReader* applied) noexcept {
    return {.asset = MaterialFunctionInstanceBaseId(instance),
            .writer =
                AssetPreviewWriter::CreateLambda([applied](EditorPackageSet& packages, AssetId held,
                                                           AssetId base, StringView path) noexcept {
                    return WriteFunctionInstanceBase(packages, held, base, path, applied);
                })};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
