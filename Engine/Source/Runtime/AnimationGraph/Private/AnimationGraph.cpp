#include <Animation/AnimationClip.generated.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <AssetRuntime/Package.generated.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <Curves/CurveKeyHandleTable.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>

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

bool HasSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0);
}

bool HasSameCurve(const TangentCurve& left, const TangentCurve& right) noexcept {
    if (left.KeyCount() != right.KeyCount() || left.preExtrapolation != right.preExtrapolation ||
        left.postExtrapolation != right.postExtrapolation ||
        left.defaultValue.HasValue() != right.defaultValue.HasValue() ||
        (left.defaultValue &&
         !curves_detail::SameFloatBits(*left.defaultValue, *right.defaultValue))) {
        return false;
    }

    for (usize index = 0; index < left.KeyCount(); ++index) {
        if (!curves_detail::SameKeyBits(left.Keys()[index], right.Keys()[index])) {
            return false;
        }
    }

    return true;
}

bool HasSameCurves(Span<const TangentCurve> left, Span<const TangentCurve> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!HasSameCurve(left[index], right[index])) {
            return false;
        }
    }

    return true;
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

} // namespace animation_graph_data

AnimationGraph::AnimationGraph(Allocator& allocator) noexcept
    :
#if ROCKS_WITH_EDITOR_DATA
      parameters(allocator), document(allocator), layout(allocator),
#endif
      program(allocator), clips(allocator), blends(allocator), curves(allocator),
      allocator_(&allocator), dataProgram_(allocator) {
}

Result<SharedPtr<const AnimationGraphData>>
ReadAnimationGraphData(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const AnimationGraph& graph, const AnimationNodeRegistry& nodes) noexcept {
    using namespace animation_graph_data;
    using Data = SharedPtr<const AnimationGraphData>;
    const Data cached = Move(graph.data_);
    graph.data_ = Data();
    if (graph.program.IsEmpty() || registry.Names() == nullptr) {
        return Result<Data>::Failure(ErrorCode::NotReady);
    }

    Allocator& allocator = *graph.allocator_;
    auto made = SharedPtr<AnimationGraphData>::TryMake(allocator, allocator);
    if (!made) {
        return Result<Data>::Failure(made.Error());
    }

    AnimationGraphData& data = *made.Value();
    const bool sameProgram = cached && graph.dataNodes_ == &nodes &&
                             graph.dataRevision_ == nodes.Revision() &&
                             HasSameBytes(graph.program.View(), graph.dataProgram_.View());
    if (sameProgram) {
        data.program = cached->program;
    } else {
        auto program =
            LoadAnimationProgram(graph.program.View(), nodes, *registry.Names(), allocator);
        if (!program) {
            return Result<Data>::Failure(program.Error());
        }

        data.program = Move(program.Value());
    }

    if (auto checked = CheckAllReferences(registry, access, graph, data.program->References());
        !checked) {
        return Result<Data>::Failure(checked.Error());
    }

    if (auto read = ReadCurves(registry, access, graph.curves.View(), data.curves); !read) {
        return Result<Data>::Failure(read.Error());
    }

    if (sameProgram && HasSameCurves(cached->curves.View(), data.curves.View())) {
        graph.data_ = cached;
        return Result<Data>::Success(cached);
    }

    if (!sameProgram) {
        Array<uint8> bytes(allocator);
        if (auto copied = bytes.TryAppend(graph.program.View()); !copied) {
            return Result<Data>::Failure(copied.Error());
        }

        graph.dataProgram_ = Move(bytes);
        graph.dataNodes_ = &nodes;
        graph.dataRevision_ = nodes.Revision();
    }

    graph.data_ = Data(Move(made.Value()));
    return Result<Data>::Success(graph.data_);
}

} // namespace rocks
