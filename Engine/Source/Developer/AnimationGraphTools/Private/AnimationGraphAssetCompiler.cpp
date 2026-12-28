#include <AnimationGraphTools/AnimationGraphAssetCompiler.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>
#include <AnimationGraphTools/AnimationGraphSourceMap.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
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

// 다른 모듈의 에셋이다. 맞는 칸이 없으면 그 에셋을 쓰는 노드를 모르는 것이다.
Result<void> ReadNodeAssets(ObjectRegistry& registry, const ObjectAccessContext& access,
                            const AnimationGraph& graph, const AnimationNodeRegistry& nodes,
                            Array<AnimationGraphAssetInfo>& out) noexcept {
    for (const ObjectHandle handle : graph.nodeAssets.View()) {
        auto read = ReadAsset<Asset>(registry, access, handle, [&](const Asset& asset) noexcept {
            auto type = registry.AcquireType(access, handle);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            AnimationGraphAssetInfo info;
            info.reference = {AnimationReferenceKind::NodeAsset, asset.Id().value};
            info.nodeAsset = nodes.FindAssetField(type.Value().Id());
            return info.nodeAsset != nullptr ? AddAsset(out, info)
                                             : Result<void>::Failure(ErrorCode::NotFound);
        });
        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

// 적용한 서명이 있으면 문서에서 읽은 입력 pose와 파라미터를 그것으로 바꾼다.
Result<void> UseAppliedSignature(Span<const AnimationGraphAppliedSignature> applied, AssetId graph,
                                 AnimationGraphSignature& signature) noexcept {
    for (const AnimationGraphAppliedSignature& entry : applied) {
        if (!(entry.graph == graph)) {
            continue;
        }

        ROCKS_ASSERT(entry.signature != nullptr);
        signature.inputs.Clear();
        signature.parameters.Clear();
        if (auto copied = signature.inputs.TryAppend(entry.signature->inputs.View()); !copied) {
            return copied;
        }

        return signature.parameters.TryAppend(entry.signature->parameters.View());
    }

    return Result<void>::Success();
}

// 불린 그래프의 정보와 서명을 모은다. out이 signatures의 원소를 가리킨다.
Result<void> ReadCalledGraphs(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const AnimationGraph& graph,
                              const AnimationDocumentNodeRegistry& nodes,
                              Span<const AnimationGraphAppliedSignature> applied,
                              Array<AnimationGraphSignature>& signatures,
                              Array<AnimationGraphAssetInfo>& out) noexcept {
    Allocator& allocator = signatures.GetAllocator();
    // 원소의 주소가 바뀌지 않게 자리를 먼저 만든다.
    if (auto reserved = signatures.TryReserve(graph.graphs.Size()); !reserved) {
        return reserved;
    }

    for (const ObjectHandle handle : graph.graphs.View()) {
        AnimationGraphAssetInfo info;
        auto read = ReadAsset<AnimationGraph>(
            registry, access, handle, [&](const AnimationGraph& called) noexcept {
                info.reference = {AnimationReferenceKind::Graph, called.Id().value};
                info.sameSkeleton = called.skeleton.Handle() == graph.skeleton.Handle();
                return Result<void>::Success();
            });
        if (!read) {
            return read;
        }

        auto signature = signatures.TryEmplaceBack(allocator);
        if (!signature) {
            return Result<void>::Failure(signature.Error());
        }

        if (auto done = ReadAnimationGraphSignature(registry, access, handle, graph.Id(), nodes,
                                                    allocator, *signature.Value());
            !done) {
            return done;
        }

        if (auto used =
                UseAppliedSignature(applied, AssetId{info.reference.asset}, *signature.Value());
            !used) {
            return used;
        }

        // 자기를 바로 부르는 것이다.
        signature.Value()->recursive =
            signature.Value()->recursive || info.reference.asset == graph.Id().value;
        info.signature = signature.Value();
        if (auto added = AddAsset(out, info); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace animation_graph_asset_compiler

Result<void> CompileAnimationGraphAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        const AnimationGraph& graph,
                                        const AnimationDocumentNodeRegistry& nodes,
                                        Allocator& allocator,
                                        nodegraph::GraphDiagnosticList& diagnostics,
                                        Array<uint8>& out,
                                        const AnimationGraphAssetCompileOptions& options) noexcept {
    using namespace animation_graph_asset_compiler;
    out.Clear();
    if (options.sourceMap != nullptr) {
        options.sourceMap->Clear();
    }

    Array<AnimationGraphAssetInfo> assets(allocator);
    if (auto read = ReadAssets(registry, access, graph, assets); !read) {
        return read;
    }

    Array<AnimationGraphSignature> signatures(allocator);
    if (auto read = ReadCalledGraphs(registry, access, graph, nodes, options.appliedSignatures,
                                     signatures, assets);
        !read) {
        return read;
    }

    if (auto read = ReadNodeAssets(registry, access, graph, nodes.Catalog().Nodes(), assets);
        !read) {
        return read;
    }

    nodegraph::GraphDocument migrated(allocator);
    auto document = nodegraph::MigratedGraphDocument(graph.document, nodes.Registry(), migrated);
    if (!document) {
        return Result<void>::Failure(document.Error());
    }

    const AnimationGraphCompileInput input{*document.Value(), graph.parameters.View(),
                                           assets.View(),     nodes.Registry(),
                                           nodes.Catalog(),   graph.Id().value};
    return CompileAnimationGraph(input, allocator, diagnostics, out, options.sourceMap);
}

Result<void>
UpdateAnimationGraphProgram(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle graph, const AnimationDocumentNodeRegistry& nodes,
                            Allocator& allocator, nodegraph::GraphDiagnosticList& diagnostics,
                            const AnimationGraphAssetCompileOptions& options) noexcept {
    auto borrowed = registry.Resolve<AnimationGraph>(access, graph);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<AnimationGraph*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    AnimationGraph& target = *value.Value();
    return CompileAnimationGraphAsset(registry, access, target, nodes, allocator, diagnostics,
                                      target.program, options);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
