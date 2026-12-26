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

// 루트 주 그래프 레이어 노드의 defaultLayers다(노드가 없으면 false).
Result<bool> ReadRootLayers(ObjectRegistry& registry, const Material& root,
                            Array<material::MaterialLayerOverride>& out) noexcept {
    NamePool& names = *registry.Names();
    auto attributeLayers = names.TryIntern("Material.AttributeLayers");
    auto layerStack = names.TryIntern("Material.LayerStack");
    if (!attributeLayers || !layerStack) {
        return Result<bool>::Failure(!attributeLayers ? attributeLayers.Error()
                                                      : layerStack.Error());
    }

    for (const nodegraph::Graph& graph : root.graph.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const bool stack = node.type == layerStack.Value();
            if (!stack && !(node.type == attributeLayers.Value())) {
                continue;
            }

            SystemAllocator scratch;
            const TypeSchema& schema =
                stack ? GeneratedType<material::LayerStackProperties>::Schema()
                      : GeneratedType<material::AttributeLayersProperties>::Schema();
            auto reader =
                nodegraph::NodePropertyReader::Open(scratch, node.properties.bytes.View(), schema);
            auto defaults =
                reader ? reader.Value().OpenStruct(
                             "defaultLayers", GeneratedType<material::LayerStackDefaults>::Schema())
                       : Result<nodegraph::NodePropertyReader>::Failure(reader.Error());
            auto list = defaults ? defaults.Value().OpenStructArray(
                                       "layers", GeneratedType<material::LayerStackLayer>::Schema())
                                 : Result<nodegraph::NodePropertyList>::Failure(defaults.Error());
            Result<void> read =
                list ? Result<void>::Success() : Result<void>::Failure(list.Error());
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
                if (!layerId || !layer || !blend || !visible) {
                    const ErrorCode error = !layerId ? layerId.Error()
                                            : !layer ? layer.Error()
                                            : !blend ? blend.Error()
                                                     : visible.Error();
                    read = Result<void>::Failure(
                        error == ErrorCode::OutOfMemory ? error : ErrorCode::InvalidArgument);
                    break;
                }

                read = out.TryPushBack(material::MaterialLayerOverride{
                    layerId.Value(), layer.Value(), blend.Value(), visible.Value()});
            }

            if (!read) {
                if (read.Error() == ErrorCode::OutOfMemory) {
                    return Result<bool>::Failure(read.Error());
                }

                Log::Error(LogMaterialCook,
                           "Material {Asset}: the layer node {Node} properties cannot be read",
                           root.Id(), node.id);
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }

            // 0번 레이어의 혼합은 번역이 보지 않으므로 비운다(인스턴스 결과와 같은 정규형 — 같은
            // 스택을 다르다고 판정하지 않게).
            if (!out.IsEmpty()) {
                out[0].blend = Guid{};
            }

            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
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

usize FindLayer(const Array<material::MaterialLayerOverride>& layers, Guid layerId) noexcept {
    for (usize index = 0; index < layers.Size(); ++index) {
        if (layers[index].layerId == layerId) {
            return index;
        }
    }

    return NoParentLayer;
}

bool Contains(const Array<usize>& indices, usize value) noexcept {
    for (const usize index : indices) {
        if (index == value) {
            return true;
        }
    }

    return false;
}

// UE FMaterialLayersFunctions::ResolveParent다(MaterialExpressions.cpp:15455–15640).
Result<void> ResolveParent(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const MaterialInstance& self,
                           const Array<material::MaterialLayerOverride>& parent,
                           Array<material::MaterialLayerOverride>& current) noexcept {
    Allocator& allocator = current.GetAllocator();
    Array<material::MaterialLayerOverride> resolved(allocator);
    Array<usize> parentIndices(allocator);
    // 부모 레이어 값을 그대로 쓴 항목인가(연결·끼움 — 기반 자리 검사는 이것만 본다, UE도 끊긴
    // 레이어는 자기 혼합을 쓴다).
    Array<bool> fromParent(allocator);
    const MaterialLayerStack& stack = self.layerStack;
    const auto corrupt = [&](Guid layerId, StringView reason) noexcept {
        Log::Error(LogMaterialCook, "Material instance {Asset} layer {Layer}: {Reason}", self.Id(),
                   layerId, reason);
        return Result<void>::Failure(ErrorCode::CorruptData);
    };

    for (usize index = 0; index < stack.layers.Size(); ++index) {
        const MaterialLayerEntry& entry = stack.layers[index];
        auto layerAsset = FunctionAsset(registry, access, entry.layer.Handle());
        auto blendAsset = FunctionAsset(registry, access, entry.blend.Handle());
        if (!layerAsset || !blendAsset) {
            const ErrorCode error = !layerAsset ? layerAsset.Error() : blendAsset.Error();
            Log::Error(LogMaterialCook,
                       "Material instance {Asset} layer {Layer}: the layer or blend function "
                       "cannot be resolved ({Error})",
                       self.Id(), entry.layerId, error);
            return Result<void>::Failure(error);
        }

        const material::MaterialLayerOverride own{entry.layerId, layerAsset.Value(),
                                                  blendAsset.Value(), entry.visible};
        usize parentIndex = NoParentLayer;
        bool linkedValue = false;
        switch (entry.linkState) {
        case MaterialLayerLinkState::Uninitialized:
            // UE는 PostLoad에서 한 번 풀어 되쓴다 — 매번 풀면 결과가 어긋나므로 교환 임포트가
            // 푼다(12.10절 MS7a 1항).
            return corrupt(entry.layerId, "the link state is uninitialized; resolve it on import");
        case MaterialLayerLinkState::LinkedToParent: {
            parentIndex = FindLayer(parent, entry.layerId);
            if (parentIndex == NoParentLayer) {
                // 부모에서 지운 레이어는 자식에서도 지운다.
                continue;
            }

            material::MaterialLayerOverride linked = parent[parentIndex];
            linked.visible = entry.visible;
            if (Contains(parentIndices, parentIndex)) {
                return corrupt(entry.layerId, "two layers link to the same parent layer");
            }

            if (auto pushed = resolved.TryPushBack(linked); !pushed) {
                return pushed;
            }

            linkedValue = true;
            break;
        }
        case MaterialLayerLinkState::UnlinkedFromParent:
            parentIndex = FindLayer(parent, entry.layerId);
            if (parentIndex != NoParentLayer && Contains(parentIndices, parentIndex)) {
                return corrupt(entry.layerId, "two layers link to the same parent layer");
            }

            if (auto pushed = resolved.TryPushBack(own); !pushed) {
                return pushed;
            }

            break;
        case MaterialLayerLinkState::NotFromParent:
            if (auto pushed = resolved.TryPushBack(own); !pushed) {
                return pushed;
            }

            break;
        }

        if (auto pushed = parentIndices.TryPushBack(parentIndex); !pushed) {
            return pushed;
        }

        if (auto pushed = fromParent.TryPushBack(linkedValue); !pushed) {
            return pushed;
        }
    }

    // 부모에 더해진 레이어를 끼운다(0번은 끼우지 않는다 — UE 루프가 1부터).
    for (usize parentIndex = 1; parentIndex < parent.Size(); ++parentIndex) {
        if (Contains(parentIndices, parentIndex)) {
            continue;
        }

        bool deleted = false;
        for (const Guid id : stack.deletedParentLayerIds) {
            deleted = deleted || id == parent[parentIndex].layerId;
        }

        if (deleted) {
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
        if (resolved.IsEmpty()) {
            return corrupt(parent[parentIndex].layerId,
                           "a parent layer is added above an empty layer stack");
        }

        const usize at = insertAfter + 1 < resolved.Size() ? insertAfter + 1 : resolved.Size();
        if (auto inserted = parentIndices.TryInsert(parentIndex, at); !inserted) {
            return inserted;
        }

        if (auto inserted = fromParent.TryInsert(true, at); !inserted) {
            return inserted;
        }

        if (auto inserted = resolved.TryInsert(parent[parentIndex], at); !inserted) {
            return inserted;
        }
    }

    // 정규화: 부모 기반 레이어는 0번 자리에만 오고, 0번 레이어의 혼합은 비운다.
    for (usize at = 1; at < parentIndices.Size(); ++at) {
        if (parentIndices[at] == 0 && fromParent[at]) {
            return corrupt(resolved[at].layerId, "the parent base layer is not at the bottom");
        }
    }

    if (!resolved.IsEmpty()) {
        resolved[0].blend = Guid{};
    }

    current = Move(resolved);
    return Result<void>::Success();
}
#endif

} // namespace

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
    if (material.IsNull()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

#if !ROCKS_WITH_EDITOR_DATA
    (void)registry;
    (void)access;
    (void)opener;
    return Result<bool>::Success(false);
#else
    // 잎 → 루트 인스턴스다.
    ObjectHandle chain[MaxMaterialInstanceChain];
    usize depth = 0;
    ObjectHandle current = material;
    ObjectHandle root{};
    for (usize step = 0; step <= MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return Result<bool>::Failure(ErrorCode::NotFound);
        }

        if (auto found = registry.Resolve<Material>(access, current)) {
            root = current;
            break;
        } else if (found.Error() != ErrorCode::TypeMismatch) {
            return Result<bool>::Failure(found.Error());
        }

        if (step == MaxMaterialInstanceChain) {
            Log::Error(LogMaterialCook, "Material instance parent chain exceeds {Limit} steps",
                       static_cast<uint64>(MaxMaterialInstanceChain));
            return Result<bool>::Failure(ErrorCode::CorruptData);
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        if (!instance) {
            return Result<bool>::Failure(instance.Error());
        }

        auto value = instance.Value().Get();
        if (!value) {
            return Result<bool>::Failure(value.Error());
        }

        chain[depth++] = current;
        auto parent = FollowMaterialAsset(opener, value.Value()->parent.Handle());
        if (!parent) {
            return Result<bool>::Failure(parent.Error());
        }

        current = parent.Value();
    }

    {
        auto lease = registry.Resolve<Material>(access, root);
        auto value = lease ? lease.Value().Get() : Result<Material*>::Failure(lease.Error());
        if (!value) {
            return Result<bool>::Failure(value.Error());
        }

        auto layered = ReadRootLayers(registry, *value.Value(), out);
        if (!layered || !layered.Value()) {
            // 레이어 노드가 없으면 인스턴스 override는 무시한다(UE bHasMaterialLayers 거짓).
            for (usize at = 0; layered && at < depth; ++at) {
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
    for (usize at = depth; at-- > 0;) {
        auto lease = registry.Resolve<MaterialInstance>(access, chain[at]);
        auto value =
            lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
        if (!value) {
            return Result<bool>::Failure(value.Error());
        }

        if (!value.Value()->overridesLayerStack) {
            continue;
        }

        Array<material::MaterialLayerOverride> parent(out.GetAllocator());
        if (auto copied = parent.TryAppend(out.View()); !copied) {
            return Result<bool>::Failure(copied.Error());
        }

        if (auto resolved = ResolveParent(registry, access, *value.Value(), parent, out);
            !resolved) {
            return Result<bool>::Failure(resolved.Error());
        }
    }

    return Result<bool>::Success(true);
#endif
}

} // namespace rocks
