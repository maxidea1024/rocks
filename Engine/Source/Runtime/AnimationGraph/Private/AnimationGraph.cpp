#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationDiagnostic.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlendValidation.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationRuntime/SharedAnimationClipReader.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/Compiler.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <Object/ObjectRegistry.h>

namespace rocks {
namespace animation_graph_data {

inline constexpr LogCategory LogAnimationGraphData{"AnimationGraph"};

// handle의 객체를 풀어 fn을 부른다.
template <typename T, typename Fn>
Result<void> ReadObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle handle, Fn&& fn) noexcept {
    auto borrowed = registry.Resolve<T>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? fn(static_cast<const T&>(*value.Value())) : Result<void>::Failure(value.Error());
}

Result<void> ReadCurves(ObjectRegistry& registry, const ObjectAccessContext& access,
                        Span<const ObjectHandle> handles, Array<TangentCurve>& out) noexcept {
    for (const ObjectHandle handle : handles) {
        if (handle.IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        TangentCurve copy(out.GetAllocator());
        auto read = ReadObject<FloatCurveAsset>(
            registry, access, handle,
            [&](const FloatCurveAsset& asset) noexcept { return copy.TryCopyFrom(asset.curve); });
        if (!read) {
            return read;
        }

        if (auto added = out.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 종류가 같은 참조를 배열의 원소와 하나씩 맞춰 본다.
Result<void> CheckReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                             Span<const AnimationReference> references, AnimationReferenceKind kind,
                             Span<const ObjectHandle> handles) noexcept {
    usize next = 0;
    for (const AnimationReference& reference : references) {
        if (reference.kind != kind) {
            continue;
        }

        if (next >= handles.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (handles[next].IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        AssetId id;
        auto read =
            ReadObject<Asset>(registry, access, handles[next], [&](const Asset& asset) noexcept {
                id = asset.Id();
                return Result<void>::Success();
            });
        if (!read) {
            return read;
        }

        if (!(id.value == reference.asset)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        ++next;
    }

    return next == handles.Size() ? Result<void>::Success()
                                  : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> CheckAllReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                const AnimationGraph& graph,
                                Span<const AnimationReference> references) noexcept {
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
        auto checked = CheckReferences(registry, access, references, entry.kind, entry.handles);
        if (checked) {
            continue;
        }

        Log::Warning(LogAnimationGraphData,
                     "Animation graph asset references do not match its program ({Error}); compile "
                     "the graph again",
                     ErrorCodeName(checked.Error()));
        return checked;
    }

    return Result<void>::Success();
}

Result<void> FailMismatch(const AnimationReference& reference, StringView what) noexcept {
    Log::Error(LogAnimationGraphData,
               "Asset {Asset} used by an animation graph has a different {What}; compile the graph "
               "again",
               reference.asset, what);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// kind의 index번째 참조다. CheckReferences가 수를 맞춰 보았다.
const AnimationReference& FindReference(const AnimationGraphProgram& program,
                                        AnimationReferenceKind kind, uint32 index) noexcept {
    const Span<const AnimationReference> references = program.References();
    for (const AnimationReference& reference : references) {
        if (reference.kind == kind) {
            if (index == 0) {
                return reference;
            }

            --index;
        }
    }

    ROCKS_ASSERT(false);
    return references[0];
}

Result<void> ReadClips(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const AnimationGraph& graph, AnimationGraphData& out) noexcept {
    SharedAnimationClipFailure failure;
    auto read = ReadObject<Skeleton>(
        registry, access, graph.skeleton.Handle(), [&](const Skeleton& skeleton) noexcept {
            out.skeleton = skeleton.Id();
            return ReadSharedAnimationClips(registry, access, skeleton, graph.clips.View(),
                                            out.clips, failure);
        });
    if (!read) {
        if (failure.clip.issue != ClipIssue::None) {
            Log::Error(
                LogAnimationGraphData,
                "Clip {Asset} used by an animation graph cannot be played ({Issue})",
                FindReference(*out.program, AnimationReferenceKind::Clip, failure.index).asset,
                ClipIssueName(failure.clip.issue));
        }

        return read;
    }

    for (uint32 index = 0; index < graph.clips.Size(); ++index) {
        if (!(out.clips[index].data->skeleton == out.skeleton)) {
            return FailMismatch(FindReference(*out.program, AnimationReferenceKind::Clip, index),
                                "skeleton");
        }
    }

    return Result<void>::Success();
}

Result<void> ReadBlends(ObjectRegistry& registry, const ObjectAccessContext& access,
                        const AnimationGraph& graph, AnimationGraphData& out) noexcept {
    Allocator& allocator = out.blends.GetAllocator();
    for (uint32 index = 0; index < graph.blends.Size(); ++index) {
        const AnimationReference& reference =
            FindReference(*out.program, AnimationReferenceKind::Blend, index);
        auto made = SharedPtr<AnimationBlendData>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        AnimationBlendDiagnostic failure;
        auto read = ReadObject<AnimationBlend>(
            registry, access, graph.blends.View()[index],
            [&](const AnimationBlend& blend) noexcept {
                return ReadAnimationBlendData(registry, access, blend, *made.Value(), &failure);
            });
        if (!read) {
            Log::Error(LogAnimationGraphData,
                       "Animation blend {Asset} used by an animation graph cannot be played "
                       "({Issue}, {Error})",
                       reference.asset, AnimationBlendIssueName(failure.issue),
                       ErrorCodeName(read.Error()));
            return read;
        }

        if (!(made.Value()->skeleton == out.skeleton)) {
            return FailMismatch(reference, "skeleton");
        }

        if (auto added =
                out.blends.TryPushBack(SharedPtr<const AnimationBlendData>(Move(made.Value())));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 다른 모듈의 에셋마다 그 타입의 노드가 준 함수로 실행 자료를 만든다.
Result<void> ReadNodeAssets(ObjectRegistry& registry, const ObjectAccessContext& access,
                            const AnimationNodeRegistry& nodes, const AnimationGraph& graph,
                            AnimationGraphData& out) noexcept {
    Allocator& allocator = out.nodeAssets.GetAllocator();
    for (uint32 index = 0; index < graph.nodeAssets.Size(); ++index) {
        const ObjectHandle handle = graph.nodeAssets.View()[index];
        const AnimationReference& reference =
            FindReference(*out.program, AnimationReferenceKind::NodeAsset, index);
        auto type = registry.AcquireType(access, handle);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        const AnimationNodeAssetField* const field = nodes.FindAssetField(type.Value().Id());
        if (field == nullptr) {
            Log::Error(LogAnimationGraphData,
                       "No registered animation node uses the type of asset {Asset}; load the "
                       "module that adds the node",
                       reference.asset);
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto made = field->read(registry, access, handle, allocator);
        if (!made) {
            Log::Error(LogAnimationGraphData,
                       "Asset {Asset} used by an animation graph cannot be read ({Error})",
                       reference.asset, ErrorCodeName(made.Error()));
            return Result<void>::Failure(made.Error());
        }

        ROCKS_ASSERT(made.Value().Get() != nullptr);
        if (auto added = out.nodeAssets.TryPushBack(Move(made.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 참조 표의 reference번째 에셋의 가산 종류다. 클립이나 블렌드여야 한다.
AdditiveType FindAdditiveType(const AnimationGraphData& data, uint32 reference) noexcept {
    const Span<const AnimationReference> references = data.program->References();
    const AnimationReferenceKind kind = references[reference].kind;
    uint32 index = 0;
    for (uint32 other = 0; other < reference; ++other) {
        index += references[other].kind == kind ? 1 : 0;
    }

    return kind == AnimationReferenceKind::Clip ? data.clips[index].data->additiveType
                                                : data.blends[index]->additiveType;
}

// 한 번 읽는 동안 만든 불린 그래프의 자료다.
struct LoadedGraph {
    AssetId asset;
    SharedPtr<const AnimationGraphData> data;
    // 이 그래프에서 부르는 깊이다. 부르지 않으면 0이다.
    uint32 callDepth = 0;
};

Result<void> FailCalls(AssetId asset, StringView why) noexcept {
    Log::Error(LogAnimationGraphData, "Animation graph {Asset} {Why}; compile the graphs again",
               asset, why);
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 그래프와 그것이 부르는 그래프를 차례로 읽는다.
class GraphReader {
public:
    GraphReader(ObjectRegistry& registry, const ObjectAccessContext& access,
                const AnimationNodeRegistry& nodes, Allocator& allocator) noexcept
        : registry_(registry), access_(access), nodes_(nodes), allocator_(allocator),
          loaded_(allocator), open_(allocator) {
    }

    // callDepth는 graph에서 부르는 깊이다.
    Result<void> Read(const AnimationGraph& graph, AnimationGraphData& out,
                      uint32& callDepth) noexcept;

private:
    Result<void> ReadCalls(const AnimationGraph& graph, AnimationGraphData& out,
                           uint32& callDepth) noexcept;
    Result<LoadedGraph> ReadCall(ObjectHandle handle, AssetId asset) noexcept;

    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    const AnimationNodeRegistry& nodes_;
    Allocator& allocator_;
    Array<LoadedGraph> loaded_;
    // 지금 읽고 있는 그래프다. 앞의 것이 뒤의 것을 부른다.
    Array<AssetId> open_;
};

// 컴파일한 뒤 에셋의 가산 설정이 바뀌었는지 본다. 프로그램에 적힌 pose의 종류는 에셋에서 온
// 것이다.
Result<void> CheckAssetSpaces(const AnimationGraphData& data) noexcept {
    for (const AnimationPoseNode& pose : data.program->Poses()) {
        for (const uint32 asset : pose.assets) {
            if (ToAnimationPoseSpace(FindAdditiveType(data, asset)) != pose.space) {
                return FailMismatch(data.program->References()[asset], "additive type");
            }
        }
    }

    return Result<void>::Success();
}

Result<void> GraphReader::Read(const AnimationGraph& graph, AnimationGraphData& out,
                               uint32& callDepth) noexcept {
    if (graph.program.IsEmpty() || registry_.Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (graph.skeleton.Handle().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto program =
        LoadAnimationProgram(graph.program.View(), nodes_, *registry_.Names(), allocator_);
    if (!program) {
        return Result<void>::Failure(program.Error());
    }

    out.asset = graph.Id();
    out.program = Move(program.Value());
#if ROCKS_WITH_EDITOR_DATA
    out.programHash = ContentHasher::Hash(graph.program.View());
#endif
    if (auto checked = CheckAllReferences(registry_, access_, graph, out.program->References());
        !checked) {
        return checked;
    }

    if (auto read = ReadClips(registry_, access_, graph, out); !read) {
        return read;
    }

    if (auto read = ReadBlends(registry_, access_, graph, out); !read) {
        return read;
    }

    if (auto checked = CheckAssetSpaces(out); !checked) {
        return checked;
    }

    if (auto read = ReadCurves(registry_, access_, graph.curves.View(), out.curves); !read) {
        return read;
    }

    if (auto read = ReadNodeAssets(registry_, access_, nodes_, graph, out); !read) {
        return read;
    }

    return ReadCalls(graph, out, callDepth);
}

Result<void> GraphReader::ReadCalls(const AnimationGraph& graph, AnimationGraphData& out,
                                    uint32& callDepth) noexcept {
    callDepth = 0;
    if (auto added = open_.TryPushBack(graph.Id()); !added) {
        return added;
    }

    for (uint32 index = 0; index < graph.graphs.Size(); ++index) {
        const AnimationReference& reference =
            FindReference(*out.program, AnimationReferenceKind::Graph, index);
        auto call = ReadCall(graph.graphs.View()[index], AssetId{reference.asset});
        if (!call) {
            return Result<void>::Failure(call.Error());
        }

        if (!(call.Value().data->skeleton == out.skeleton)) {
            return FailMismatch(reference, "skeleton");
        }

        callDepth = math::Max(callDepth, call.Value().callDepth + 1);
        if (auto added = out.graphs.TryPushBack(Move(call.Value().data)); !added) {
            return added;
        }
    }

    (void)open_.TryPopBack();
    return Result<void>::Success();
}

Result<LoadedGraph> GraphReader::ReadCall(ObjectHandle handle, AssetId asset) noexcept {
    using Loaded = Result<LoadedGraph>;
    constexpr StringView TooDeep = "calls other graphs too deeply";
    // 지금 부르는 그래프의 깊이다. 주 그래프만 열려 있으면 1이다.
    const uint32 depth = static_cast<uint32>(open_.Size());
    for (const LoadedGraph& loaded : loaded_) {
        if (loaded.asset == asset) {
            return depth + loaded.callDepth <= AnimationMaxCallDepth
                       ? Loaded::Success(loaded)
                       : Loaded::Failure(FailCalls(asset, TooDeep).Error());
        }
    }

    if (open_.Contains(asset)) {
        return Loaded::Failure(FailCalls(asset, "calls itself").Error());
    }

    if (depth > AnimationMaxCallDepth) {
        return Loaded::Failure(FailCalls(asset, TooDeep).Error());
    }

    auto made = SharedPtr<AnimationGraphData>::TryMake(allocator_, allocator_);
    if (!made) {
        return Loaded::Failure(made.Error());
    }

    LoadedGraph result;
    result.asset = asset;
    auto read = ReadObject<AnimationGraph>(registry_, access_, handle,
                                           [&](const AnimationGraph& graph) noexcept {
                                               return Read(graph, *made.Value(), result.callDepth);
                                           });
    if (!read) {
        Log::Error(LogAnimationGraphData,
                   "Animation graph {Asset} called by another graph cannot be read ({Error})",
                   asset, ErrorCodeName(read.Error()));
        return Loaded::Failure(read.Error());
    }

    result.data = SharedPtr<const AnimationGraphData>(Move(made.Value()));
    auto added = loaded_.TryPushBack(result);
    return added ? Loaded::Success(Move(result)) : Loaded::Failure(added.Error());
}

} // namespace animation_graph_data

AnimationGraph::AnimationGraph(Allocator& allocator) noexcept
    :
#if ROCKS_WITH_EDITOR_DATA
      parameters(allocator), document(allocator), layout(allocator), previewMesh(allocator),
      previewOuterGraph(allocator),
#endif
      program(allocator), clips(allocator), blends(allocator), curves(allocator), graphs(allocator),
      nodeAssets(allocator) {
}

Result<void> ReadAnimationGraphData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    const AnimationGraph& graph, AnimationGraphData& out,
                                    const AnimationNodeRegistry& nodes) noexcept {
    Allocator& allocator = out.curves.GetAllocator();
    AnimationGraphData data(allocator);
    animation_graph_data::GraphReader reader(registry, access, nodes, allocator);
    uint32 callDepth = 0;
    if (auto read = reader.Read(graph, data, callDepth); !read) {
        return read;
    }

    out = Move(data);
    return Result<void>::Success();
}

} // namespace rocks
