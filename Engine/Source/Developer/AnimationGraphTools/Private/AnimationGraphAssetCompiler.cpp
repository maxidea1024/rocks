#include <AnimationGraphTools/AnimationGraphAssetCompiler.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Move.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphMigration.h>
#include <Object/ObjectRegistry.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {
namespace animation_graph_asset_compiler {

template <typename T, typename Fn>
Result<void> ReadAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle handle, Fn&& fn) noexcept {
    if (handle.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto borrowed = registry.Resolve<T>(access, handle);
    auto value = borrowed ? borrowed.Value().Get() : Result<T*>::Failure(borrowed.Error());
    return value ? fn(static_cast<const T&>(*value.Value())) : Result<void>::Failure(value.Error());
}

Result<void> AddAsset(Array<AnimationGraphAssetInfo>& out,
                      const AnimationGraphAssetInfo& info) noexcept {
    for (const AnimationGraphAssetInfo& each : out) {
        if (each.reference == info.reference) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    return out.TryPushBack(info);
}

// 블렌드의 자세는 표본 클립의 자세다. 클립의 가산 종류가 모두 같은지는 블렌드의 쿠킹이 본다.
Result<void> ReadBlendSpace(ObjectRegistry& registry, const ObjectAccessContext& access,
                            const AnimationBlend& blend, AnimationPoseSpace& out) noexcept {
    for (const ObjectHandle clip : blend.clips.View()) {
        if (clip.IsNull()) {
            continue;
        }

        return ReadAsset<AnimationClip>(registry, access, clip,
                                        [&](const AnimationClip& value) noexcept {
                                            out = ToAnimationPoseSpace(value.additive.type);
                                            return Result<void>::Success();
                                        });
    }

    return Result<void>::Success();
}

// 배열의 순서대로 에셋의 정보를 모은다.
Result<void> ReadAssets(ObjectRegistry& registry, const ObjectAccessContext& access,
                        const AnimationGraph& graph, Array<AnimationGraphAssetInfo>& out) noexcept {
    for (const ObjectHandle handle : graph.clips.View()) {
        auto read = ReadAsset<AnimationClip>(
            registry, access, handle, [&](const AnimationClip& clip) noexcept {
                AnimationGraphAssetInfo info;
                info.reference = {AnimationReferenceKind::Clip, clip.Id().value};
                info.space = ToAnimationPoseSpace(clip.additive.type);
                info.sameSkeleton = clip.skeleton.Handle() == graph.skeleton.Handle();
                return AddAsset(out, info);
            });
        if (!read) {
            return read;
        }
    }

    for (const ObjectHandle handle : graph.blends.View()) {
        auto read = ReadAsset<AnimationBlend>(
            registry, access, handle, [&](const AnimationBlend& blend) noexcept {
                AnimationGraphAssetInfo info;
                info.reference = {AnimationReferenceKind::Blend, blend.Id().value};
                info.axisCount = static_cast<uint32>(blend.axes.Size());
                info.sameSkeleton = blend.skeleton.Handle() == graph.skeleton.Handle();
                auto space = ReadBlendSpace(registry, access, blend, info.space);
                return space ? AddAsset(out, info) : Result<void>::Failure(space.Error());
            });
        if (!read) {
            return read;
        }
    }

    for (const ObjectHandle handle : graph.curves.View()) {
        auto read = ReadAsset<FloatCurveAsset>(
            registry, access, handle, [&](const FloatCurveAsset& curve) noexcept {
                AnimationGraphAssetInfo info;
                info.reference = {AnimationReferenceKind::Curve, curve.Id().value};
                return AddAsset(out, info);
            });
        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

// 문서의 모양만 담은 배치를 만든다. 노드를 옮기는 함수가 문서와 짝이 맞는 배치를 받기 때문이다.
// 저장된 배치는 컴파일과 상관없으므로 읽지 않는다. 거기에 흠이 있어도 문서는 옮길 수 있다.
Result<void> MakePlainLayout(const nodegraph::GraphDocument& document,
                             nodegraph::GraphDocumentLayout& out) noexcept {
    Allocator& allocator = out.graphs.GetAllocator();
    for (const nodegraph::Graph& graph : document.graphs) {
        nodegraph::GraphLayout placed(allocator);
        placed.graph = graph.id;
        for (const nodegraph::GraphNode& node : graph.nodes) {
            nodegraph::NodeLayout entry(allocator);
            entry.node = node.id;
            if (auto pushed = placed.nodes.TryPushBack(Move(entry)); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = out.graphs.TryPushBack(Move(placed)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool NeedsMigration(const nodegraph::GraphDocument& document,
                    const AnimationGraphCatalog& catalog) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const AnimationNodeType* type = catalog.Find(node.type);
            if (type != nullptr && node.typeSchemaVersion < type->version) {
                return true;
            }
        }
    }

    return false;
}

} // namespace animation_graph_asset_compiler

Result<void> CompileAnimationGraphAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        const AnimationGraph& graph,
                                        const AnimationDocumentNodeRegistry& nodes,
                                        Allocator& allocator,
                                        nodegraph::GraphDiagnosticList& diagnostics,
                                        Array<uint8>& out) noexcept {
    using namespace animation_graph_asset_compiler;
    out.Clear();
    Array<AnimationGraphAssetInfo> assets(allocator);
    if (auto read = ReadAssets(registry, access, graph, assets); !read) {
        return read;
    }

    nodegraph::GraphDocument migrated(allocator);
    const nodegraph::GraphDocument* document = &graph.document;
    if (NeedsMigration(graph.document, nodes.Catalog())) {
        nodegraph::GraphDocumentLayout layout(allocator);
        if (auto cloned = nodegraph::CloneGraphDocument(graph.document, migrated); !cloned) {
            return cloned;
        }

        if (auto made = MakePlainLayout(migrated, layout); !made) {
            return made;
        }

        // 옮기지 못한 노드는 옛 버전 그대로 남고, 결과가 쓰면 컴파일이 진단한다. 문서의 불변식을
        // 어겼으면 원래 문서를 컴파일해 위반을 알린다.
        nodegraph::GraphMigrationReport report(allocator);
        auto moved = nodegraph::MigrateGraphDocument(migrated, layout, nodes.Registry(), report);
        if (!moved && moved.Error() != ErrorCode::InvalidArgument) {
            return moved;
        }

        document = moved ? &migrated : document;
    }

    const AnimationGraphCompileInput input{*document,       graph.parameters.View(),
                                           assets.View(),   nodes.Registry(),
                                           nodes.Catalog(), graph.Id().value};
    return CompileAnimationGraph(input, allocator, diagnostics, out);
}

Result<void> UpdateAnimationGraphProgram(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, ObjectHandle graph,
                                         const AnimationDocumentNodeRegistry& nodes,
                                         Allocator& allocator,
                                         nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    auto borrowed = registry.Resolve<AnimationGraph>(access, graph);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<AnimationGraph*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    AnimationGraph& target = *value.Value();
    return CompileAnimationGraphAsset(registry, access, target, nodes, allocator, diagnostics,
                                      target.program);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
