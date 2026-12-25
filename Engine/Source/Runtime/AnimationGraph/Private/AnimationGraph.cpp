#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationDiagnostic.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlendValidation.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationRuntime/SharedAnimationClipReader.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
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

} // namespace animation_graph_data

AnimationGraph::AnimationGraph(Allocator& allocator) noexcept
    :
#if ROCKS_WITH_EDITOR_DATA
      parameters(allocator), document(allocator), layout(allocator),
#endif
      program(allocator), clips(allocator), blends(allocator), curves(allocator) {
}

Result<void> ReadAnimationGraphData(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    const AnimationGraph& graph, AnimationGraphData& out,
                                    const AnimationNodeRegistry& nodes) noexcept {
    using namespace animation_graph_data;
    if (graph.program.IsEmpty() || registry.Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (graph.skeleton.Handle().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Allocator& allocator = out.curves.GetAllocator();
    AnimationGraphData data(allocator);
    auto program = LoadAnimationProgram(graph.program.View(), nodes, *registry.Names(), allocator);
    if (!program) {
        return Result<void>::Failure(program.Error());
    }

    data.program = Move(program.Value());
    if (auto checked = CheckAllReferences(registry, access, graph, data.program->References());
        !checked) {
        return checked;
    }

    if (auto read = ReadClips(registry, access, graph, data); !read) {
        return read;
    }

    if (auto read = ReadBlends(registry, access, graph, data); !read) {
        return read;
    }

    if (auto checked = CheckAssetSpaces(data); !checked) {
        return checked;
    }

    if (auto read = ReadCurves(registry, access, graph.curves.View(), data.curves); !read) {
        return read;
    }

    out = Move(data);
    return Result<void>::Success();
}

} // namespace rocks
