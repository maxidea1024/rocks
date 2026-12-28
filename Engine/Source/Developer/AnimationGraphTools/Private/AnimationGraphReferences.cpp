#include <AnimationGraphTools/AnimationGraphReferences.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationReferenceSink.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

namespace rocks {
namespace animation_graph_references {

bool ReferenceLess(const AnimationReference& left, const AnimationReference& right) noexcept {
    return left.kind != right.kind ? left.kind < right.kind : GuidLess(left.asset, right.asset);
}

void SortUnique(Array<AnimationReference>& references) noexcept {
    algo::Sort(references.View(), &ReferenceLess);
    usize kept = 0;
    for (usize index = 0; index < references.Size(); ++index) {
        if (kept == 0 || !(references[kept - 1] == references[index])) {
            references[kept++] = references[index];
        }
    }

    while (references.Size() > kept) {
        (void)references.TryPopBack();
    }
}

// 할당 실패만 오류로 돌려준다. 나머지는 이 노드의 에셋을 알 수 없다는 뜻이다.
Result<bool> CollectNode(const nodegraph::GraphNode& node, const AnimationNodeType& type,
                         Allocator& allocator, AnimationReferenceSink& sink) noexcept {
    if (node.typeSchemaVersion != type.version) {
        return Result<bool>::Success(false);
    }

    if (!HasAnimationReferences(type)) {
        return Result<bool>::Success(true);
    }

    auto properties = OpenAnimationNodeProperties(type, node.properties.bytes.View(), allocator);
    const Result<void> collected =
        properties ? CollectAnimationNodeReferences(type, properties.Value(), sink)
                   : Result<void>::Failure(properties.Error());
    return collected || collected.Error() != ErrorCode::OutOfMemory
               ? Result<bool>::Success(static_cast<bool>(collected))
               : Result<bool>::Failure(collected.Error());
}

#if ROCKS_WITH_EDITOR_DATA

// NodeAsset에는 정해진 타입이 없다.
TypeId ReferenceType(AnimationReferenceKind kind) noexcept {
    ROCKS_ASSERT(kind != AnimationReferenceKind::NodeAsset);
    switch (kind) {
    case AnimationReferenceKind::Clip:
        return TypeIdOf<AnimationClip>();
    case AnimationReferenceKind::Blend:
        return TypeIdOf<AnimationBlend>();
    case AnimationReferenceKind::Graph:
        return TypeIdOf<AnimationGraph>();
    case AnimationReferenceKind::Curve:
    case AnimationReferenceKind::NodeAsset:
        break;
    }

    return TypeIdOf<FloatCurveAsset>();
}

// type인 에셋을 kind의 배열에 넣을 수 있는지다. 다른 모듈의 에셋은 어느 노드의 칸에도 맞지 않을
// 때만 뺀다. 그 노드의 칸에 맞는지는 컴파일이 본다. 오류: 할당 실패.
Result<bool> IsReferenceType(TypeRegistry& types, const AnimationNodeRegistry& nodes,
                             AnimationReferenceKind kind, TypeId type) noexcept {
    if (kind == AnimationReferenceKind::NodeAsset) {
        return Result<bool>::Success(nodes.FindAssetField(type) != nullptr);
    }

    auto derived = types.IsA(type, ReferenceType(kind));
    return derived || derived.Error() == ErrorCode::OutOfMemory ? Move(derived)
                                                                : Result<bool>::Success(false);
}

struct HeldAsset {
    AnimationReference reference;
    ObjectHandle asset;
};

// graph의 배열에 있는 에셋이다. 비어 있거나 풀 수 없는 원소는 건너뛴다.
Result<void> CollectHeld(ObjectRegistry& registry, const ObjectAccessContext& access,
                         const AnimationGraph& graph, Array<HeldAsset>& out) noexcept {
    struct Entry {
        AnimationReferenceKind kind;
        Span<const ObjectHandle> handles;
    };

    const Entry entries[] = {
        {AnimationReferenceKind::Clip, graph.clips.View()},
        {AnimationReferenceKind::Blend, graph.blends.View()},
        {AnimationReferenceKind::Curve, graph.curves.View()},
        {AnimationReferenceKind::Graph, graph.graphs.View()},
        {AnimationReferenceKind::NodeAsset, graph.nodeAssets.View()},
    };
    for (const Entry& entry : entries) {
        for (const ObjectHandle handle : entry.handles) {
            auto borrowed = registry.Resolve<Asset>(access, handle);
            auto value =
                borrowed ? borrowed.Value().Get() : Result<Asset*>::Failure(borrowed.Error());
            if (!value) {
                continue;
            }

            const AnimationReference reference{entry.kind, value.Value()->Id().value};
            if (auto pushed = out.TryPushBack(HeldAsset{reference, handle}); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

const HeldAsset* FindHeld(const Array<HeldAsset>& held,
                          const AnimationReference& reference) noexcept {
    for (const HeldAsset& each : held) {
        if (each.reference == reference) {
            return &each;
        }
    }

    return nullptr;
}

// 에셋의 패키지를 열어 대표 에셋을 찾는다. 없거나 형식이 다르면 빈 handle이다.
Result<ObjectHandle> OpenAsset(const AnimationGraphReferenceContext& context,
                               const AnimationReference& reference) noexcept {
    using Opened = Result<ObjectHandle>;
    AssetDiagnostic diagnostic;
    auto package = context.opener->Open(AssetId{reference.asset}, &diagnostic);
    if (!package) {
        if (package.Error() == ErrorCode::NotFound) {
            return Opened::Success(ObjectHandle());
        }

        if (context.failure != nullptr) {
            *context.failure = diagnostic;
            context.failure->error = package.Error();
            context.failure->asset = AssetId{reference.asset};
        }

        return Opened::Failure(package.Error());
    }

    auto asset = context.registry->FindChild(context.access, package.Value(), "");
    if (!asset) {
        return asset.Error() == ErrorCode::NotFound ? Opened::Success(ObjectHandle())
                                                    : Opened::Failure(asset.Error());
    }

    auto type = context.registry->AcquireType(context.access, asset.Value());
    if (!type) {
        return Opened::Failure(type.Error());
    }

    auto accepted = IsReferenceType(context.registry->Types(), context.catalog->Nodes(),
                                    reference.kind, type.Value().Id());
    if (!accepted) {
        return Opened::Failure(accepted.Error());
    }

    return Opened::Success(accepted.Value() ? asset.Value() : ObjectHandle());
}

template <typename T>
Result<void> AssignArray(const AnimationGraphReferenceContext& context, ObjectHandle owner,
                         ObjectRefArray<T>& field, AnimationReferenceKind kind,
                         const Array<HeldAsset>& wanted, bool& changed) noexcept {
    Array<ObjectHandle> handles(context.registry->ObjectAllocator());
    for (const HeldAsset& each : wanted) {
        if (each.reference.kind != kind) {
            continue;
        }

        if (auto pushed = handles.TryPushBack(each.asset); !pushed) {
            return pushed;
        }
    }

    bool same = handles.Size() == field.Size();
    for (usize index = 0; same && index < handles.Size(); ++index) {
        same = field[index] == handles[index];
    }

    if (same) {
        return Result<void>::Success();
    }

    auto assigned =
        context.registry->AssignReferences(context.access, owner, field, handles.View());
    changed = changed || static_cast<bool>(assigned);
    return assigned;
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace animation_graph_references

Result<bool> CollectAnimationNodeReferences(const nodegraph::GraphNode& node,
                                            const AnimationGraphCatalog& catalog,
                                            Allocator& allocator,
                                            Array<AnimationReference>& out) noexcept {
    using namespace animation_graph_references;
    out.Clear();
    const AnimationNodeType* type = catalog.Find(node.type);
    if (type == nullptr) {
        return Result<bool>::Success(false);
    }

    AnimationReferenceSink sink(out);
    auto collected = CollectNode(node, *type, allocator, sink);
    if (!collected || !collected.Value()) {
        // 읽다가 멈춘 노드의 앞쪽 에셋만 돌려주지 않는다.
        out.Clear();
        return collected;
    }

    SortUnique(out);
    return collected;
}

Result<void> CollectAnimationGraphReferences(const nodegraph::GraphDocument& document,
                                             const AnimationGraphCatalog& catalog,
                                             const nodegraph::NodeTypeRegistry& registry,
                                             Allocator& allocator, Array<AnimationReference>& out,
                                             bool& complete) noexcept {
    using namespace animation_graph_references;
    out.Clear();
    complete = true;
    AnimationReferenceSink sink(out);
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (registry.IsCommonType(node.type)) {
                continue;
            }

            const AnimationNodeType* type = catalog.Find(node.type);
            auto collected = type != nullptr ? CollectNode(node, *type, allocator, sink)
                                             : Result<bool>::Success(false);
            if (!collected) {
                return Result<void>::Failure(collected.Error());
            }

            complete = complete && collected.Value();
        }
    }

    SortUnique(out);
    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA

Result<void> SyncAnimationGraphReferences(const AnimationGraphReferenceContext& context,
                                          ObjectHandle graph, bool& changed) noexcept {
    using namespace animation_graph_references;
    changed = false;
    if (context.registry == nullptr || context.opener == nullptr || context.catalog == nullptr ||
        context.nodes == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = *context.registry;
    Allocator& allocator = registry.ObjectAllocator();
    Array<AnimationReference> references(allocator);
    Array<HeldAsset> held(allocator);
    {
        // 패키지를 여는 동안 객체를 빌리지 않는다.
        auto borrowed = registry.Resolve<AnimationGraph>(context.access, graph);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<AnimationGraph*>::Failure(borrowed.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        bool complete = true;
        if (auto collected =
                CollectAnimationGraphReferences(value.Value()->document, *context.catalog,
                                                *context.nodes, allocator, references, complete);
            !collected) {
            return collected;
        }

        if (auto collected = CollectHeld(registry, context.access, *value.Value(), held);
            !collected) {
            return collected;
        }

        if (!complete) {
            for (const HeldAsset& each : held) {
                if (auto pushed = references.TryPushBack(each.reference); !pushed) {
                    return pushed;
                }
            }

            SortUnique(references);
        }
    }

    Array<HeldAsset> wanted(allocator);
    for (const AnimationReference& reference : references) {
        HeldAsset entry{reference, ObjectHandle()};
        if (const HeldAsset* existing = FindHeld(held, reference)) {
            entry.asset = existing->asset;
        } else {
            auto opened = OpenAsset(context, reference);
            if (!opened) {
                return Result<void>::Failure(opened.Error());
            }

            entry.asset = opened.Value();
        }

        if (entry.asset.IsNull()) {
            continue;
        }

        if (auto pushed = wanted.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    auto borrowed = registry.Resolve<AnimationGraph>(context.access, graph);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<AnimationGraph*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    AnimationGraph& target = *value.Value();
    auto assigned =
        AssignArray(context, graph, target.clips, AnimationReferenceKind::Clip, wanted, changed);
    if (assigned) {
        assigned = AssignArray(context, graph, target.blends, AnimationReferenceKind::Blend, wanted,
                               changed);
    }

    if (assigned) {
        assigned = AssignArray(context, graph, target.curves, AnimationReferenceKind::Curve, wanted,
                               changed);
    }

    if (assigned) {
        assigned = AssignArray(context, graph, target.graphs, AnimationReferenceKind::Graph, wanted,
                               changed);
    }

    if (assigned) {
        assigned = AssignArray(context, graph, target.nodeAssets, AnimationReferenceKind::NodeAsset,
                               wanted, changed);
    }

    if (changed) {
        target.program.Clear();
    }

    return assigned;
}

Result<bool> AnimationGraphReferencesInSync(ObjectRegistry& registry,
                                            const ObjectAccessContext& access,
                                            const AnimationGraph& graph,
                                            const AnimationGraphCatalog& catalog,
                                            const nodegraph::NodeTypeRegistry& nodes,
                                            const AssetIndex* index, AssetId& missing) noexcept {
    using namespace animation_graph_references;
    Allocator& allocator = registry.ObjectAllocator();
    Array<AnimationReference> references(allocator);
    Array<HeldAsset> held(allocator);
    bool complete = true;
    if (auto collected = CollectAnimationGraphReferences(graph.document, catalog, nodes, allocator,
                                                         references, complete);
        !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    if (auto collected = CollectHeld(registry, access, graph, held); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    for (const AnimationReference& reference : references) {
        if (FindHeld(held, reference) != nullptr) {
            continue;
        }

        if (index != nullptr) {
            auto entry = index->FindById(AssetId{reference.asset});
            auto accepted = entry ? IsReferenceType(registry.Types(), catalog.Nodes(),
                                                    reference.kind, entry.Value()->type)
                                  : Result<bool>::Success(false);
            if (!accepted) {
                return accepted;
            }

            if (!accepted.Value()) {
                continue;
            }
        }

        missing = AssetId{reference.asset};
        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
