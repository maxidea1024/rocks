#include "AnimationCallMatch.h"

#include <AnimationGraph/AnimationBindContext.h>
#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationRuntime/Composition/AnimationSlotGroups.h>
#include <AnimationRuntime/SharedAnimationClipBinding.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {

const AnimationBoneMask* AnimationBindContext::FindMask(Name name) const noexcept {
    for (const AnimationBoneMask& mask : mesh_.masks) {
        if (mask.name == name) {
            return &mask;
        }
    }

    return nullptr;
}

const Name* AnimationBindContext::FindSlotGroup(Name slot) const noexcept {
    return FindAnimationSlotGroupName(mesh_.slotGroups, slot);
}

Result<void> AnimationBindContext::AddSlot(Name slot) noexcept {
    for (const Name added : slots_) {
        if (added == slot) {
            return Result<void>::Success();
        }
    }

    return slots_.TryPushBack(slot);
}

Result<void> AnimationBindContext::WarnMissingBone(Name name) noexcept {
    return Warn(AnimationGraphWarningKind::MissingBone, name);
}

Result<void> AnimationBindContext::WarnMissingMask(Name name) noexcept {
    return Warn(AnimationGraphWarningKind::MissingMask, name);
}

Result<void> AnimationBindContext::WarnMissingSlot(Name name) noexcept {
    return Warn(AnimationGraphWarningKind::MissingSlot, name);
}

Result<void> AnimationBindContext::WarnMissingBlendProfile(Name name) noexcept {
    return Warn(AnimationGraphWarningKind::MissingBlendProfile, name);
}

Result<void> AnimationBindContext::WarnProblem(const char* problem, Name name,
                                               uint32 item) noexcept {
    ROCKS_ASSERT(problem != nullptr);
    AnimationGraphWarning warning;
    warning.kind = AnimationGraphWarningKind::NodeProblem;
    warning.index = node_;
    warning.name = name;
    warning.problem = problem;
    warning.item = item;
    return warnings_.TryPushBack(warning);
}

Result<void> AnimationBindContext::Warn(AnimationGraphWarningKind kind, Name name) noexcept {
    AnimationGraphWarning warning;
    warning.kind = kind;
    warning.index = node_;
    warning.name = name;
    return warnings_.TryPushBack(warning);
}

// 그래프와 그것이 부르는 그래프를 차례로 연결한다. 한 번 쓰고 버린다.
class AnimationGraphBinder {
public:
    using Binding = SharedPtr<const AnimationGraphBinding>;

    AnimationGraphBinder(const AnimationGraphMesh& mesh, Allocator& allocator) noexcept
        : mesh_(mesh), allocator_(allocator), bound_(allocator) {
    }

    Result<Binding> Bind(const SharedPtr<const AnimationGraphData>& data) noexcept;

private:
    struct BoundGraph {
        const AnimationGraphData* data = nullptr;
        Binding binding;
    };

    Result<void> BindGraphs(AnimationGraphBinding& binding) noexcept;

    const AnimationGraphMesh& mesh_;
    Allocator& allocator_;
    Array<BoundGraph> bound_;
};

namespace animation_graph_binding {

inline constexpr LogCategory LogAnimationGraphBinding{"AnimationGraph"};

} // namespace animation_graph_binding

AnimationGraphBinding::~AnimationGraphBinding() noexcept {
    while (boundNodes_ > 0) {
        --boundNodes_;
        const AnimationPoseNode& pose = data_->program->Poses()[boundNodes_];
        const AnimationPoseFunctions& functions = data_->program->PoseFunctions(pose);
        if (functions.unbind != nullptr) {
            functions.unbind(shared_.At(pose.sharedOffset));
        }
    }
}

AnimationPoseNodeData AnimationGraphBinding::NodeData(uint32 node) const noexcept {
    const AnimationPoseNode& pose = data_->program->Poses()[node];
    AnimationPoseNodeData data;
    data.settings = pose.settings;
    if (data_->program->PoseFunctions(pose).sharedSize != 0) {
        data.shared = shared_.At(pose.sharedOffset);
    }

    return data;
}

Result<void>
AnimationGraphBinding::CollectGraphs(Array<const AnimationGraphBinding*>& out) const noexcept {
    if (out.Contains(this)) {
        return Result<void>::Success();
    }

    if (auto added = out.TryPushBack(this); !added) {
        return added;
    }

    for (const SharedPtr<const AnimationGraphBinding>& graph : graphs_) {
        if (auto collected = graph->CollectGraphs(out); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphBinding::Bind(const AnimationGraphMesh& mesh) noexcept {
    if (auto bound = BindClips(mesh); !bound) {
        return bound;
    }

    return BindNodes(mesh);
}

Result<void> AnimationGraphBinding::BindClips(const AnimationGraphMesh& mesh) noexcept {
    Allocator& allocator = warnings_.GetAllocator();
    Array<SharedAnimationClipWarning> clipWarnings(allocator);
    const auto addWarnings = [&](AnimationGraphWarningKind kind, uint32 index) noexcept {
        for (const SharedAnimationClipWarning& clip : clipWarnings) {
            AnimationGraphWarning warning;
            warning.kind = kind;
            warning.index = index;
            warning.clip = clip;
            if (auto added = warnings_.TryPushBack(warning); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };

    if (auto bound =
            BindSharedAnimationClips(*mesh.bones, data_->clips.View(), clips_, clipWarnings);
        !bound) {
        return bound;
    }

    if (auto added = addWarnings(AnimationGraphWarningKind::Clip, 0); !added) {
        return added;
    }

    for (uint32 index = 0; index < data_->blends.Size(); ++index) {
        Array<ClipBinding> bindings(allocator);
        if (auto bound = BindSharedAnimationClips(*mesh.bones, data_->blends[index]->clips.View(),
                                                  bindings, clipWarnings);
            !bound) {
            return bound;
        }

        if (auto added = blends_.TryPushBack(Move(bindings)); !added) {
            return added;
        }

        if (auto added = addWarnings(AnimationGraphWarningKind::BlendClip, index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphBinding::BindNodes(const AnimationGraphMesh& mesh) noexcept {
    const AnimationGraphProgram& program = *data_->program;
    if (auto allocated = shared_.Allocate(program.SharedLayout()); !allocated) {
        return allocated;
    }

    for (const AnimationPoseNode& pose : program.Poses()) {
        const AnimationPoseFunctions& functions = program.PoseFunctions(pose);
        if (functions.bind != nullptr) {
            AnimationBindContext context(mesh, boundNodes_, warnings_, slots_,
                                         data_->nodeAssets.View());
            if (auto bound = functions.bind(context, pose.settings, warnings_.GetAllocator(),
                                            shared_.At(pose.sharedOffset));
                !bound) {
                return bound;
            }
        }

        ++boundNodes_;
    }

    for (const AnimationCallNode& call : program.Calls()) {
        const Name profile = call.settings->blendProfile;
        if (profile.IsNone() || bones_->FindBlendProfile(profile) != nullptr) {
            continue;
        }

        AnimationBindContext context(mesh, call.pose, warnings_, slots_);
        if (auto warned = context.WarnMissingBlendProfile(profile); !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<AnimationGraphBinder::Binding>
AnimationGraphBinder::Bind(const SharedPtr<const AnimationGraphData>& data) noexcept {
    ROCKS_ASSERT(data && data->program);
    for (const BoundGraph& bound : bound_) {
        if (bound.data == data.Get()) {
            return Result<Binding>::Success(bound.binding);
        }
    }

    if (!(data->skeleton == mesh_.skeleton)) {
        return Result<Binding>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<AnimationGraphBinding>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<Binding>::Failure(made.Error());
    }

    AnimationGraphBinding& binding = *made.Value();
    binding.data_ = data;
    binding.bones_ = mesh_.bones;
    binding.skeletonBones_ = mesh_.skeletonBones;
    if (auto bound = BindGraphs(binding); !bound) {
        return Result<Binding>::Failure(bound.Error());
    }

    if (auto bound = binding.Bind(mesh_); !bound) {
        return Result<Binding>::Failure(bound.Error());
    }

    BoundGraph entry;
    entry.data = data.Get();
    entry.binding = Binding(Move(made.Value()));
    auto added = bound_.TryPushBack(entry);
    return added ? Result<Binding>::Success(Move(entry.binding))
                 : Result<Binding>::Failure(added.Error());
}

Result<void> AnimationGraphBinder::BindGraphs(AnimationGraphBinding& binding) noexcept {
    const AnimationGraphData& data = *binding.data_;
    for (const SharedPtr<const AnimationGraphData>& graph : data.graphs) {
        auto bound = Bind(graph);
        if (!bound) {
            return Result<void>::Failure(bound.Error());
        }

        binding.callDepth_ = math::Max(binding.callDepth_, bound.Value()->callDepth_ + 1);
        if (auto added = binding.graphs_.TryPushBack(Move(bound.Value())); !added) {
            return added;
        }
    }

    if (binding.callDepth_ > AnimationMaxCallDepth) {
        Log::Error(animation_graph_binding::LogAnimationGraphBinding,
                   "Animation graph {Asset} calls other graphs more than {Limit} levels deep",
                   data.asset, AnimationMaxCallDepth);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const AnimationCallNode& call : data.program->Calls()) {
        ROCKS_ASSERT(call.settings->graph < data.graphs.Size());
        const AnimationGraphBinding& called = *binding.graphs_[call.settings->graph];
        if (!MatchAnimationCall(*called.data_->program, *call.settings).IsAccepted()) {
            Log::Error(animation_graph_binding::LogAnimationGraphBinding,
                       "Animation graph {Asset} calls {Called} with input poses or parameters that "
                       "it no longer has; compile the graph again",
                       data.asset, called.data_->asset);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        binding.unitCount_ =
            math::Min(binding.unitCount_ + called.unitCount_, AnimationMaxGraphUnits + 1);
    }

    return Result<void>::Success();
}

Result<SharedPtr<const AnimationGraphBinding>>
BindAnimationGraph(SharedPtr<const AnimationGraphData> data, const AnimationGraphMesh& mesh,
                   Allocator& allocator) noexcept {
    ROCKS_ASSERT(mesh.bones && mesh.skeletonBones);
    AnimationGraphBinder binder(mesh, allocator);
    return binder.Bind(data);
}

} // namespace rocks
