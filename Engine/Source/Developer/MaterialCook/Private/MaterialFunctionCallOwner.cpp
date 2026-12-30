#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialFunctionCallOwner.h"

#include <AssetCooker/CookProcessor.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialFunctionChain.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>

namespace rocks::detail {

namespace {

// document의 call 노드가 부르는 에셋이다. 읽을 수 없으면 null id다.
Result<AssetId> CalledAsset(const nodegraph::GraphDocument& document, const NamePool& names,
                            Guid call) noexcept {
    const auto type = names.TryFind(material::MaterialFunctionCallNodeTypeName);
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (!(node.id == call) || !type || !(node.type == type.Value())) {
                continue;
            }

            SystemAllocator scratch;
            auto reader = nodegraph::NodePropertyReader::Open(
                scratch, node.properties.bytes.View(),
                GeneratedType<material::FunctionCallProperties>::Schema());
            Result<Guid> asset = Result<Guid>::Failure(ErrorCode::NotFound);
            if (reader) {
                auto reference = reader.Value().OpenStruct(
                    "materialFunction", GeneratedType<material::MaterialAssetReference>::Schema());
                asset = reference ? reference.Value().ReadGuid("assetId", Guid{})
                                  : Result<Guid>::Failure(reference.Error());
            } else {
                asset = Result<Guid>::Failure(reader.Error());
            }

            if (!asset && asset.Error() == ErrorCode::OutOfMemory) {
                return Result<AssetId>::Failure(asset.Error());
            }

            return Result<AssetId>::Success(asset ? AssetId{asset.Value()} : AssetId{});
        }
    }

    return Result<AssetId>::Success(AssetId{});
}

template <typename Owner>
Result<AssetId> CalledAssetOf(const MaterialCookGatherContext& context, ObjectHandle object,
                              Guid call) noexcept {
    auto lease = context.registry->Resolve<Owner>(context.access, object);
    auto owner = lease ? lease.Value().Get() : Result<Owner*>::Failure(lease.Error());
    return owner ? CalledAsset(owner.Value()->graph, *context.registry->Names(), call)
                 : Result<AssetId>::Failure(owner.Error());
}

// 인스턴스의 부모를 따라간 끝의 Material이다. 끊겼거나 돌면 null이다.
Result<ObjectHandle> RootMaterial(const MaterialCookGatherContext& context,
                                  ObjectHandle material) noexcept {
    ObjectHandle current = material;
    for (usize step = 0; step < MaterialFunctionChain::MaxInstances && !current.IsNull(); ++step) {
        auto type = context.registry->AcquireType(context.access, current);
        if (!type) {
            return Result<ObjectHandle>::Failure(type.Error());
        }

        if (!type.Value().IsA(TypeIdOf<MaterialInstance>())) {
            return Result<ObjectHandle>::Success(current);
        }

        auto lease = context.registry->Resolve<MaterialInstance>(context.access, current);
        auto instance =
            lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
        if (!instance) {
            return Result<ObjectHandle>::Failure(instance.Error());
        }

        current = instance.Value()->parent.Handle();
    }

    return Result<ObjectHandle>::Success(ObjectHandle{});
}

// asset을 부르면 펼쳐지는 MaterialFunction이다. 열 수 없으면 null이다.
Result<ObjectHandle> OpenFunction(const MaterialCookGatherContext& context,
                                  AssetId asset) noexcept {
    using Out = Result<ObjectHandle>;
    if (context.opener == nullptr) {
        return Out::Success(ObjectHandle{});
    }

    auto package = context.opener->Open(asset, nullptr);
    if (!package) {
        return package.Error() == ErrorCode::OutOfMemory ? Out::Failure(package.Error())
                                                         : Out::Success(ObjectHandle{});
    }

    auto object = context.registry->FindChild(context.access, package.Value(), StringView());
    if (!object) {
        return object.Error() == ErrorCode::NotFound ? Out::Success(ObjectHandle{})
                                                     : Out::Failure(object.Error());
    }

    MaterialFunctionChain chain;
    if (auto read = ReadMaterialFunctionChain(context, object.Value(), chain); !read) {
        return read.Error() == ErrorCode::CorruptData ? Out::Success(ObjectHandle{})
                                                      : Out::Failure(read.Error());
    }

    if (chain.function.IsNull()) {
        return Out::Success(ObjectHandle{});
    }

    auto type = context.registry->AcquireType(context.access, chain.function);
    if (!type) {
        return Out::Failure(type.Error());
    }

    return Out::Success(type.Value().IsA(TypeIdOf<MaterialFunction>()) ? chain.function
                                                                       : ObjectHandle{});
}

} // namespace

Result<AssetId> FindMaterialFunctionCallOwner(const MaterialCookGatherContext& context,
                                              ObjectHandle material,
                                              Span<const Guid> callPath) noexcept {
    if (callPath.IsEmpty()) {
        return Result<AssetId>::Success(AssetId{});
    }

    auto root = RootMaterial(context, material);
    if (!root || root.Value().IsNull()) {
        return root ? Result<AssetId>::Success(AssetId{}) : Result<AssetId>::Failure(root.Error());
    }

    auto called = CalledAssetOf<Material>(context, root.Value(), callPath[0]);
    for (usize index = 1; index < callPath.Size(); ++index) {
        if (!called || called.Value().IsNull()) {
            return called;
        }

        auto function = OpenFunction(context, called.Value());
        if (!function || function.Value().IsNull()) {
            return function ? Result<AssetId>::Success(AssetId{})
                            : Result<AssetId>::Failure(function.Error());
        }

        called = CalledAssetOf<MaterialFunction>(context, function.Value(), callPath[index]);
    }

    return called;
}

} // namespace rocks::detail

#endif // ROCKS_WITH_EDITOR_DATA
