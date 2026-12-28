#include "MaterialCookLog.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialLayerNodePlace.h>
#include <MaterialCook/MaterialLayerResolve.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>

// 인스턴스 유효 레이어 스택이다(Docs/Design/MaterialSystem 12.10절 MS7a 1항).
namespace rocks {

namespace {

// 부모 레이어가 없다는 표지다.
constexpr usize NoParentLayer = IndexNone;

#if ROCKS_WITH_EDITOR_DATA
// MaterialAssetReference 칸의 AssetId 값이다.
Result<Guid> ReadReference(nodegraph::NodePropertyReader& reader, StringView field) noexcept {
    auto reference =
        reader.OpenStruct(field, GeneratedType<material::MaterialAssetReference>::Schema());
    if (!reference) {
        return Result<Guid>::Failure(reference.Error());
    }

    return reference.Value().ReadGuid("assetId", Guid{});
}

// 레이어 노드 하나의 defaultLayers를 out에 채운다. 0번 레이어의 혼합은 번역이 보지 않으므로
// 비운다(인스턴스 결과와 같은 정규형 — 같은 스택을 다르다고 판정하지 않게). 오류: 할당 실패, 그
// 밖에 읽지 못하면 InvalidArgument.
Result<void> ReadLayerDefaults(const nodegraph::GraphNode& node, bool isStack,
                               Array<MaterialLayerView>& out) noexcept {
    SystemAllocator scratch;
    const TypeSchema& schema = isStack
                                   ? GeneratedType<material::LayerStackProperties>::Schema()
                                   : GeneratedType<material::AttributeLayersProperties>::Schema();
    auto reader =
        nodegraph::NodePropertyReader::Open(scratch, node.properties.bytes.View(), schema);
    auto defaults =
        reader ? reader.Value().OpenStruct("defaultLayers",
                                           GeneratedType<material::LayerStackDefaults>::Schema())
               : Result<nodegraph::NodePropertyReader>::Failure(reader.Error());
    auto list = defaults ? defaults.Value().OpenStructArray(
                               "layers", GeneratedType<material::LayerStackLayer>::Schema())
                         : Result<nodegraph::NodePropertyList>::Failure(defaults.Error());
    Result<void> read = list ? Result<void>::Success() : Result<void>::Failure(list.Error());
    for (usize at = 0; read && at < list.Value().Count(); ++at) {
        auto element = list.Value().Element(at);
        if (!element) {
            read = Result<void>::Failure(element.Error());
            break;
        }

        auto layerId = element.Value().ReadGuid("layerId", Guid{});
        auto layer = ReadReference(element.Value(), "layer");
        auto blend = ReadReference(element.Value(), "blend");
        auto visible = element.Value().ReadBool("visible", true);
        auto name = element.Value().ReadText("displayName");
        auto restrictsLayer = element.Value().ReadBool("restrictToLayerRelatives", false);
        auto restrictsBlend = element.Value().ReadBool("restrictToBlendRelatives", false);
        if (!layerId || !layer || !blend || !visible || !name || !restrictsLayer ||
            !restrictsBlend) {
            const ErrorCode error = !layerId          ? layerId.Error()
                                    : !layer          ? layer.Error()
                                    : !blend          ? blend.Error()
                                    : !visible        ? visible.Error()
                                    : !name           ? name.Error()
                                    : !restrictsLayer ? restrictsLayer.Error()
                                                      : restrictsBlend.Error();
            read = Result<void>::Failure(
                error == ErrorCode::OutOfMemory ? error : ErrorCode::InvalidArgument);
            break;
        }

        MaterialLayerView view(out.GetAllocator());
        view.value = {layerId.Value(), layer.Value(), blend.Value(), visible.Value()};
        view.restrictsLayer = restrictsLayer.Value();
        view.restrictsBlend = restrictsBlend.Value();
        read = view.displayName.TryAssign(name.Value());
        if (read) {
            read = out.TryPushBack(Move(view));
        }
    }

    if (read && !out.IsEmpty()) {
        out[0].value.blend = Guid{};
    }

    return read || read.Error() == ErrorCode::OutOfMemory
               ? Move(read)
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 루트 주 그래프 레이어 노드의 defaultLayers다(노드가 없으면 false).
Result<bool> ReadRootLayers(ObjectRegistry& registry, const Material& root,
                            Array<MaterialLayerView>& out) noexcept {
    const MaterialLayerNodePlace found = FindMaterialLayerNode(root.graph, *registry.Names());
    if (found.node == nullptr) {
        return Result<bool>::Success(false);
    }

    if (auto read = ReadLayerDefaults(*found.node, found.isStack, out); !read) {
        if (read.Error() != ErrorCode::OutOfMemory) {
            Log::Error(LogMaterialCook,
                       "Material {Asset}: the layer node {Node} properties cannot be read",
                       root.Id(), found.node->id);
        }

        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(true);
}

// MaterialAssetReference 배열 칸의 AssetId 값들이다. null은 뺀다.
Result<void> ReadReferences(nodegraph::NodePropertyReader& reader, StringView field,
                            Array<Guid>& out) noexcept {
    auto list =
        reader.OpenStructArray(field, GeneratedType<material::MaterialAssetReference>::Schema());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (usize at = 0; at < list.Value().Count(); ++at) {
        auto element = list.Value().Element(at);
        auto id = element ? element.Value().ReadGuid("assetId", Guid{})
                          : Result<Guid>::Failure(element.Error());
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (!(id.Value() == Guid{})) {
            if (auto added = out.TryPushBack(id.Value()); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// 머티리얼에서 루트까지의 사슬이다.
struct RootChain {
    // 잎 → 루트 인스턴스다.
    ObjectHandle instances[MaxMaterialInstanceChain];
    usize depth = 0;
    ObjectHandle root{};
};

Result<RootChain> FollowRootChain(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle material, CookDependencyOpener* opener) noexcept {
    using ChainResult = Result<RootChain>;
    RootChain chain;
    ObjectHandle current = material;
    for (usize step = 0; step <= MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return ChainResult::Failure(ErrorCode::NotFound);
        }

        if (auto found = registry.Resolve<Material>(access, current)) {
            chain.root = current;
            break;
        } else if (found.Error() != ErrorCode::TypeMismatch) {
            return ChainResult::Failure(found.Error());
        }

        if (step == MaxMaterialInstanceChain) {
            Log::Error(LogMaterialCook, "Material instance parent chain exceeds {Limit} steps",
                       static_cast<uint64>(MaxMaterialInstanceChain));
            return ChainResult::Failure(ErrorCode::CorruptData);
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        if (!instance) {
            return ChainResult::Failure(instance.Error());
        }

        auto value = instance.Value().Get();
        if (!value) {
            return ChainResult::Failure(value.Error());
        }

        chain.instances[chain.depth++] = current;
        auto parent = FollowMaterialAsset(opener, value.Value()->parent.Handle());
        if (!parent) {
            return ChainResult::Failure(parent.Error());
        }

        current = parent.Value();
    }

    return ChainResult::Success(chain);
}

// 함수 참조의 AssetId 값이다(null 참조만 빈 자리 — 조회 실패는 오류다, 레이어를 조용히 빼지
// 않는다).
Result<Guid> FunctionAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle function) noexcept {
    if (function.IsNull()) {
        return Result<Guid>::Success(Guid{});
    }

    auto outermost = registry.GetOutermost(access, function);
    if (!outermost) {
        return Result<Guid>::Failure(outermost.Error());
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    auto pointer = package ? package.Value().Get() : Result<Package*>::Failure(package.Error());
    if (!pointer) {
        return Result<Guid>::Failure(pointer.Error());
    }

    return Result<Guid>::Success(pointer.Value()->Id().value);
}

bool Contains(const Array<usize>& indices, usize value) noexcept {
    for (const usize index : indices) {
        if (index == value) {
            return true;
        }
    }

    return false;
}

// 인스턴스가 저장한 스택이다. 부모와 합치지 않은 그대로다.
Result<void> ReadStoredLayers(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const MaterialInstance& instance,
                              MaterialLayerStackView& out) noexcept {
    const auto& stored = instance.layers;
    for (usize index = 0; index < stored.Size(); ++index) {
        const MaterialLayerEntry& entry = stored[index];
        auto layer = FunctionAsset(registry, access, entry.layer.Handle());
        auto blend = FunctionAsset(registry, access, entry.blend.Handle());
        if (!layer || !blend) {
            const ErrorCode error = !layer ? layer.Error() : blend.Error();
            Log::Error(LogMaterialCook,
                       "Material instance {Asset} layer {Layer}: the layer or blend function "
                       "cannot be resolved ({Error})",
                       instance.Id(), entry.layerId, error);
            return Result<void>::Failure(error);
        }

        MaterialLayerView view(out.layers.GetAllocator());
        view.value = {entry.layerId, layer.Value(), blend.Value(), entry.visible};
        view.restrictsLayer = entry.restrictToLayerRelatives;
        view.restrictsBlend = entry.restrictToBlendRelatives;
        view.linkState = entry.linkState;
        Result<void> added = view.displayName.TryAssign(entry.displayName.View());
        if (added) {
            added = out.layers.TryPushBack(Move(view));
        }

        if (!added) {
            return added;
        }
    }

    return out.deletedParentLayerIds.TryAppend(instance.deletedParentLayerIds.View());
}
#endif

} // namespace

Result<void> AppendMaterialLayer(const MaterialLayerView& from,
                                 Array<MaterialLayerView>& to) noexcept {
    MaterialLayerView copy(to.GetAllocator());
    copy.value = from.value;
    copy.restrictsLayer = from.restrictsLayer;
    copy.restrictsBlend = from.restrictsBlend;
    copy.linkState = from.linkState;
    if (auto named = copy.displayName.TryAssign(from.displayName.View()); !named) {
        return named;
    }

    return to.TryPushBack(Move(copy));
}

Result<void> CopyMaterialLayerStack(const MaterialLayerStackView& from,
                                    MaterialLayerStackView& to) noexcept {
    to.layers.Clear();
    to.deletedParentLayerIds.Clear();
    for (const MaterialLayerView& layer : from.layers) {
        if (auto added = AppendMaterialLayer(layer, to.layers); !added) {
            return added;
        }
    }

    return to.deletedParentLayerIds.TryAppend(from.deletedParentLayerIds.View());
}

usize FindMaterialLayer(const MaterialLayerStackView& stack, Guid layerId) noexcept {
    for (usize index = 0; index < stack.layers.Size(); ++index) {
        if (stack.layers[index].value.layerId == layerId) {
            return index;
        }
    }

    return IndexNone;
}

// UE FMaterialLayersFunctions::ResolveParent다(MaterialExpressions.cpp:15455–15640).
Result<void> ResolveMaterialLayers(const MaterialLayerStackView& parent,
                                   MaterialLayerStackView& stack, AssetId instance) noexcept {
    Allocator& allocator = stack.layers.GetAllocator();
    MaterialLayerStackView resolved(allocator);
    Array<usize> parentIndices(allocator);
    const auto corrupt = [instance](Guid layerId, StringView reason) noexcept {
        Log::Error(LogMaterialCook, "Material instance {Asset} layer {Layer}: {Reason}", instance,
                   layerId, reason);
        return Result<void>::Failure(ErrorCode::CorruptData);
    };

    for (const MaterialLayerView& own : stack.layers) {
        usize parentIndex = NoParentLayer;
        const bool isLinked = own.linkState == MaterialLayerLinkState::LinkedToParent;
        if (own.linkState == MaterialLayerLinkState::Uninitialized) {
            // UE는 PostLoad에서 한 번 풀어 되쓴다. 매번 풀면 결과가 어긋나므로 교환 임포트가
            // 푼다(12.10절 MS7a 1항).
            return corrupt(own.value.layerId,
                           "the link state is uninitialized; resolve it on import");
        }

        if (own.linkState != MaterialLayerLinkState::NotFromParent) {
            parentIndex = FindMaterialLayer(parent, own.value.layerId);
            if (parentIndex == NoParentLayer && isLinked) {
                // 부모에서 지운 레이어는 자식에서도 지운다.
                continue;
            }

            if (parentIndex != NoParentLayer && Contains(parentIndices, parentIndex)) {
                return corrupt(own.value.layerId, "two layers link to the same parent layer");
            }
        }

        if (auto added =
                AppendMaterialLayer(isLinked ? parent.layers[parentIndex] : own, resolved.layers);
            !added) {
            return added;
        }

        MaterialLayerView& layer = resolved.layers.Last();
        if (isLinked) {
            layer.value.visible = own.value.visible;
            layer.restrictsLayer = own.restrictsLayer;
            layer.restrictsBlend = own.restrictsBlend;
            layer.linkState = MaterialLayerLinkState::LinkedToParent;
        } else if (parentIndex == NoParentLayer) {
            // 부모에 없으면 자기 레이어다.
            layer.linkState = MaterialLayerLinkState::NotFromParent;
        }

        if (auto added = parentIndices.TryPushBack(parentIndex); !added) {
            return added;
        }
    }

    // 부모에 더해진 레이어를 끼운다(0번은 끼우지 않는다 — UE 루프가 1부터).
    for (usize parentIndex = 1; parentIndex < parent.layers.Size(); ++parentIndex) {
        if (Contains(parentIndices, parentIndex)) {
            continue;
        }

        const Guid layerId = parent.layers[parentIndex].value.layerId;
        if (stack.deletedParentLayerIds.Contains(layerId)) {
            if (auto kept = resolved.deletedParentLayerIds.TryPushBack(layerId); !kept) {
                return kept;
            }

            continue;
        }

        // 결과에 남은 가장 가까운 아래 부모 레이어 바로 뒤다(0번까지 내려가면 1번 자리).
        usize insertAfter = NoParentLayer;
        for (usize check = parentIndex; insertAfter == NoParentLayer;) {
            --check;
            if (check == 0) {
                insertAfter = 0;
                break;
            }

            for (usize at = 0; at < parentIndices.Size(); ++at) {
                if (parentIndices[at] == check) {
                    insertAfter = at;
                    break;
                }
            }
        }

        // 결과가 비었으면 끼울 자리가 없다(UE는 InsertLayerCopy(…, 1) 범위 assert — 기반 레이어를
        // 조용히 바꾸지 않는다).
        if (resolved.layers.IsEmpty()) {
            return corrupt(layerId, "a parent layer is added above an empty layer stack");
        }

        const usize at =
            insertAfter + 1 < resolved.layers.Size() ? insertAfter + 1 : resolved.layers.Size();
        if (auto inserted = parentIndices.TryInsert(parentIndex, at); !inserted) {
            return inserted;
        }

        Array<MaterialLayerView> added(allocator);
        if (auto copied = AppendMaterialLayer(parent.layers[parentIndex], added); !copied) {
            return copied;
        }

        added[0].linkState = MaterialLayerLinkState::LinkedToParent;
        if (auto inserted = resolved.layers.TryInsert(Move(added[0]), at); !inserted) {
            return inserted;
        }
    }

    // 정규화: 부모 기반 레이어는 0번 자리에만 오고, 0번 레이어의 혼합은 비운다. 끊긴 레이어는 자기
    // 혼합을 쓰므로 막지 않는다(UE).
    for (usize at = 1; at < parentIndices.Size(); ++at) {
        const MaterialLayerView& layer = resolved.layers[at];
        if (parentIndices[at] == 0 && layer.linkState == MaterialLayerLinkState::LinkedToParent) {
            return corrupt(layer.value.layerId, "the parent base layer is not at the bottom");
        }
    }

    if (!resolved.layers.IsEmpty()) {
        resolved.layers[0].value.blend = Guid{};
    }

    stack = Move(resolved);
    return Result<void>::Success();
}

Result<bool> ReadMaterialLayerNode(const NamePool& names, const nodegraph::GraphNode& node,
                                   Array<material::MaterialLayerOverride>& out) noexcept {
#if !ROCKS_WITH_EDITOR_DATA
    (void)names;
    (void)node;
    (void)out;
    return Result<bool>::Success(false);
#else
    // pool에 없는 이름의 노드는 없다.
    const auto attributeLayers = names.TryFind("Material.AttributeLayers");
    const auto layerStack = names.TryFind("Material.LayerStack");
    const bool stack = layerStack && node.type == layerStack.Value();
    if (!stack && !(attributeLayers && node.type == attributeLayers.Value())) {
        return Result<bool>::Success(false);
    }

    Array<MaterialLayerView> layers(out.GetAllocator());
    if (auto read = ReadLayerDefaults(node, stack, layers); !read) {
        return Result<bool>::Failure(read.Error());
    }

    for (const MaterialLayerView& layer : layers) {
        if (auto added = out.TryPushBack(layer.value); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(true);
#endif
}

bool SameMaterialLayerStacks(Span<const material::MaterialLayerOverride> left,
                             Span<const material::MaterialLayerOverride> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const material::MaterialLayerOverride& a = left[index];
        const material::MaterialLayerOverride& b = right[index];
        if (!(a.layerId == b.layerId) || !(a.layer == b.layer) || !(a.blend == b.blend) ||
            a.visible != b.visible) {
            return false;
        }
    }

    return true;
}

Result<bool> ResolveMaterialLayerStack(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle material,
                                       Array<material::MaterialLayerOverride>& out,
                                       CookDependencyOpener* opener) noexcept {
    out.Clear();
    MaterialLayerStackView stack(out.GetAllocator());
    auto read = ReadMaterialLayerStack(registry, access, material, stack, nullptr, opener);
    if (!read) {
        return read;
    }

    for (const MaterialLayerView& layer : stack.layers) {
        if (auto added = out.TryPushBack(layer.value); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return read;
}

Result<bool> ReadMaterialLayerStack(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle material, MaterialLayerStackView& out,
                                    MaterialLayerStackView* parentStack,
                                    CookDependencyOpener* opener) noexcept {
    out.layers.Clear();
    out.deletedParentLayerIds.Clear();
    if (parentStack != nullptr) {
        parentStack->layers.Clear();
        parentStack->deletedParentLayerIds.Clear();
    }

    if (material.IsNull()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

#if !ROCKS_WITH_EDITOR_DATA
    (void)registry;
    (void)access;
    (void)parentStack;
    (void)opener;
    return Result<bool>::Success(false);
#else
    const auto followed = FollowRootChain(registry, access, material, opener);
    if (!followed) {
        return Result<bool>::Failure(followed.Error());
    }

    const Span<const ObjectHandle> chain(followed.Value().instances, followed.Value().depth);
    {
        auto lease = registry.Resolve<Material>(access, followed.Value().root);
        auto value = lease ? lease.Value().Get() : Result<Material*>::Failure(lease.Error());
        if (!value) {
            return Result<bool>::Failure(value.Error());
        }

        auto layered = ReadRootLayers(registry, *value.Value(), out.layers);
        if (!layered || !layered.Value()) {
            // 레이어 노드가 없으면 인스턴스 override는 무시한다(UE bHasMaterialLayers 거짓).
            for (usize at = 0; layered && at < chain.Size(); ++at) {
                auto lease = registry.Resolve<MaterialInstance>(access, chain[at]);
                auto instance =
                    lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
                if (!instance) {
                    return Result<bool>::Failure(instance.Error());
                }

                if (instance.Value()->overridesLayerStack) {
                    Log::Warning(LogMaterialCook,
                                 "Material instance {Asset} overrides the layer stack but its root "
                                 "material has no layer node; the override is ignored",
                                 instance.Value()->Id());
                }
            }

            return layered;
        }
    }

    // 루트 → 잎으로 레이어 override를 적용한다.
    for (usize at = chain.Size(); at-- > 0;) {
        auto lease = registry.Resolve<MaterialInstance>(access, chain[at]);
        auto value =
            lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
        if (!value) {
            return Result<bool>::Failure(value.Error());
        }

        const MaterialInstance& instance = *value.Value();
        const bool isLeaf = at == 0;
        if (isLeaf && parentStack != nullptr) {
            if (auto copied = CopyMaterialLayerStack(out, *parentStack); !copied) {
                return Result<bool>::Failure(copied.Error());
            }
        }

        if (!instance.overridesLayerStack) {
            // 모두 부모의 것이다.
            for (MaterialLayerView& layer : out.layers) {
                layer.linkState = MaterialLayerLinkState::LinkedToParent;
            }

            out.deletedParentLayerIds.Clear();
            continue;
        }

        MaterialLayerStackView own(out.layers.GetAllocator());
        Result<void> resolved = ReadStoredLayers(registry, access, instance, own);
        if (resolved) {
            resolved = ResolveMaterialLayers(out, own, instance.Id());
        }

        if (!resolved) {
            return Result<bool>::Failure(resolved.Error());
        }

        out = Move(own);
    }

    return Result<bool>::Success(true);
#endif
}

Result<void> ReadMaterialLayerChoices(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle material, MaterialLayerChoices& out,
                                      CookDependencyOpener* opener) noexcept {
    out.isLimited = false;
    out.layers.Clear();
    out.blends.Clear();
    if (material.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

#if !ROCKS_WITH_EDITOR_DATA
    (void)registry;
    (void)access;
    (void)opener;
    return Result<void>::Success();
#else
    const auto followed = FollowRootChain(registry, access, material, opener);
    if (!followed) {
        return Result<void>::Failure(followed.Error());
    }

    auto lease = registry.Resolve<Material>(access, followed.Value().root);
    auto root = lease ? lease.Value().Get() : Result<Material*>::Failure(lease.Error());
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    const MaterialLayerNodePlace found =
        FindMaterialLayerNode(root.Value()->graph, *registry.Names());
    if (!found.isStack) {
        return Result<void>::Success();
    }

    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(
        scratch, found.node->properties.bytes.View(),
        GeneratedType<material::LayerStackProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    out.isLimited = true;
    const auto layers = ReadReferences(reader.Value(), "availableLayers", out.layers);
    return layers ? ReadReferences(reader.Value(), "availableBlends", out.blends)
                  : Result<void>::Failure(layers.Error());
#endif
}

} // namespace rocks
