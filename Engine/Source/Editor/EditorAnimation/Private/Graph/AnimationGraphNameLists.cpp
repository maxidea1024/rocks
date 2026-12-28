#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphNameLists.h"

#include <Animation/BoneBlendProfile.h>
#include <Animation/BoneBlendProfileMode.h>
#include <Animation/BranchFilter.generated.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationModifyCurvesProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseCurveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.generated.h>
#include <AnimationGraph/Nodes/AnimationRemoveCurvesProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.generated.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateSecondsProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateValueProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncBetweenProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncMarkerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncNodeProperties.generated.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphNames.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <GraphView/GraphViewModel.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphReadView.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_graph_name_lists {

using Source = AnimationNameSource;

// 목록이 있는 필드 하나다.
struct NamedField {
    const TypeSchema& (*schema)() noexcept;
    StringView name;
    Source source;
};

// field가 가리키는 것이다. 이름 목록이 없는 필드면 비었다.
Optional<Source> FindSource(const Guid& field) noexcept {
    const NamedField fields[] = {
        {&GeneratedType<AnimationSlotNodeProperties>::Schema, "slot", Source::Slot},
        {&GeneratedType<BranchFilter>::Schema, "boneName", Source::Bone},
        {&GeneratedType<AnimationPoseLayer>::Schema, "mask", Source::BlendMask},
        {&GeneratedType<AnimationLayerProperties>::Schema, "blendProfile", Source::BlendProfile},
        {&GeneratedType<AnimationInertializeNodeProperties>::Schema, "boneProfile",
         Source::BlendProfile},
        {&GeneratedType<AnimationStateTransitionProperties>::Schema, "boneProfile",
         Source::BlendProfile},
        {&GeneratedType<AnimationSelectBlend>::Schema, "boneProfile", Source::BlendProfile},
        {&GeneratedType<AnimationPoseCurveProperties>::Schema, "name", Source::Curve},
        {&GeneratedType<AnimationModifyCurvesProperties>::Schema, "curves", Source::Curve},
        {&GeneratedType<AnimationRemoveCurvesProperties>::Schema, "curves", Source::Curve},
        {&GeneratedType<AnimationSavedPoseProperties>::Schema, "name", Source::SavedPose},
        {&GeneratedType<AnimationStateSecondsProperties>::Schema, "machine", Source::StateMachine},
        {&GeneratedType<AnimationStateValueProperties>::Schema, "machine", Source::StateMachine},
        {&GeneratedType<AnimationStateValueProperties>::Schema, "state", Source::State},
        {&GeneratedType<AnimationClipNodeProperties>::Schema, "syncGroup", Source::SyncGroup},
        {&GeneratedType<AnimationClipSampleProperties>::Schema, "syncGroup", Source::SyncGroup},
        {&GeneratedType<AnimationBlendNodeProperties>::Schema, "syncGroup", Source::SyncGroup},
        {&GeneratedType<AnimationBlendSampleProperties>::Schema, "syncGroup", Source::SyncGroup},
        {&GeneratedType<AnimationSyncNodeProperties>::Schema, "syncGroup", Source::SyncGroup},
        {&GeneratedType<AnimationSyncMarkerProperties>::Schema, "syncGroup", Source::SyncGroup},
        {&GeneratedType<AnimationSyncBetweenProperties>::Schema, "syncGroup", Source::SyncGroup},
        {&GeneratedType<AnimationStateTransitionProperties>::Schema, "requiredSyncGroup",
         Source::SyncGroup},
    };
    for (const NamedField& named : fields) {
        for (const FieldSchema& candidate : named.schema().fields) {
            if (candidate.id == field &&
                StringView(candidate.name.Data(), candidate.name.Size()) == named.name) {
                return named.source;
            }
        }
    }

    return {};
}

void SortNames(Array<String>& names) noexcept {
    algo::Sort(names.View(), [](const String& left, const String& right) noexcept {
        return nodegraph::CompareNameText(left.View(), right.View()) < 0;
    });
}

} // namespace animation_graph_name_lists

AnimationGraphNameLists::AnimationGraphNameLists(Allocator& allocator) noexcept
    : allocator_(allocator), readers_(allocator) {
}

AnimationGraphNameLists::~AnimationGraphNameLists() noexcept = default;

void AnimationGraphNameLists::Start(AnimationGraphNameListsArgs&& args) noexcept {
    args_ = Move(args);
}

void AnimationGraphNameLists::Stop() noexcept {
    args_ = {};
    readers_.Clear();
}

Result<void> AnimationGraphNameLists::SetReaders(Span<const AnimationNameReader> readers) noexcept {
    readers_.Clear();
    return readers_.TryAppend(readers);
}

bool AnimationGraphNameLists::Offers(const Guid& field) const noexcept {
    const Optional<AnimationNameSource> source = animation_graph_name_lists::FindSource(field);
    if (!source || !args_.model) {
        return false;
    }

    if (*source != AnimationNameSource::SavedPose) {
        return true;
    }

    // 저장하는 노드도 같은 속성을 쓴다. 거기서는 이름을 새로 정한다.
    bool isUse = !readers_.IsEmpty();
    for (const AnimationNameReader& reader : readers_) {
        isUse = isUse && reader.kind == AnimationNodeKind::UsePose;
    }

    return isUse;
}

Result<void> AnimationGraphNameLists::List(const Guid& field, Array<String>& out) const noexcept {
    const Optional<AnimationNameSource> source = animation_graph_name_lists::FindSource(field);
    if (!source || !args_.model) {
        return Result<void>::Success();
    }

    if (*source != AnimationNameSource::State) {
        return Collect(*source, {}, out);
    }

    // 고른 노드마다 상태 기계가 다르면 모두 보인다.
    Array<String> states(allocator_);
    for (const AnimationNameReader& reader : readers_) {
        if (auto collected = Collect(*source, reader, states); !collected) {
            return collected;
        }

        for (String& state : states) {
            bool isListed = false;
            for (const String& listed : out) {
                isListed = isListed || NameTextEquals(listed.View(), state.View());
            }

            if (isListed) {
                continue;
            }

            if (auto added = out.TryPushBack(Move(state)); !added) {
                return added;
            }
        }
    }

    animation_graph_name_lists::SortNames(out);
    return Result<void>::Success();
}

Result<void> AnimationGraphNameLists::Collect(AnimationNameSource source,
                                              const AnimationNameReader& reader,
                                              Array<String>& out) const noexcept {
    out.Clear();
    if (!args_.model) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsSkeletonName(source)) {
        const ObjectHandle skeleton = SkeletonObject();
        if (skeleton.IsNull()) {
            return Result<void>::Success();
        }

        return ReadObject<Skeleton>(args_.packages->Registry(), args_.packages->Access(), skeleton,
                                    [&](const Skeleton& value) noexcept {
                                        return CollectSkeletonNames(value, source, out);
                                    });
    }

    auto read = args_.model->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::GraphDocument& document = view.Document();
    const AnimationGraphCatalog& catalog = args_.nodes->Catalog();
    if (source == AnimationNameSource::State) {
        const auto machine = args_.nodes->Names().Acquire(reader.machine);
        return machine ? CollectAnimationStateNames(document, catalog, reader.place,
                                                    machine.Value().View(), allocator_, out)
                       : Result<void>::Failure(machine.Error());
    }

    const AnimationGraphNameKind kind =
        source == AnimationNameSource::SavedPose      ? AnimationGraphNameKind::SavedPose
        : source == AnimationNameSource::StateMachine ? AnimationGraphNameKind::StateMachine
                                                      : AnimationGraphNameKind::SyncGroup;
    return CollectAnimationGraphNames(document, catalog, kind, allocator_, out);
}

ObjectHandle AnimationGraphNameLists::SkeletonObject() const noexcept {
    ObjectHandle skeleton;
    if (args_.packages != nullptr) {
        (void)ReadObject<AnimationGraph>(args_.packages->Registry(), args_.packages->Access(),
                                         args_.object, [&](const AnimationGraph& graph) noexcept {
                                             skeleton = graph.skeleton.Handle();
                                             return Result<void>::Success();
                                         });
    }

    return skeleton;
}

Result<void> AnimationGraphNameLists::AddName(Name name, Array<String>& out) const noexcept {
    if (name.IsNone()) {
        return Result<void>::Success();
    }

    const auto text = args_.nodes->Names().Acquire(name);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    String copy(allocator_);
    auto added = copy.TryAssign(text.Value().View());
    return added ? out.TryPushBack(Move(copy)) : Move(added);
}

Result<void> AnimationGraphNameLists::CollectSkeletonNames(const Skeleton& skeleton,
                                                           AnimationNameSource source,
                                                           Array<String>& out) const noexcept {
    Result<void> added = Result<void>::Success();
    const auto add = [&](Name name) noexcept { added = added ? AddName(name, out) : Move(added); };
    switch (source) {
    case AnimationNameSource::Slot: {
        // 스켈레톤에 적혀 있지 않아도 있는 슬롯이다.
        String standard(allocator_);
        added = standard.TryAssign(DefaultAnimationSlotName);
        added = added ? out.TryPushBack(Move(standard)) : Move(added);
        for (const AnimationSlotGroup& group : skeleton.slotGroups) {
            for (const Name slot : group.slots) {
                const auto text = args_.nodes->Names().Acquire(slot);
                if (!text || !NameTextEquals(text.Value().View(), DefaultAnimationSlotName)) {
                    add(slot);
                }
            }
        }

        break;
    }

    case AnimationNameSource::Bone:
        // 뼈대의 순서로 보인다. 부모가 자식보다 먼저다.
        for (const auto& bone : skeleton.bones.bones) {
            add(bone.name);
        }

        for (const VirtualBone& bone : skeleton.virtualBones) {
            add(bone.name);
        }

        break;

    case AnimationNameSource::BlendProfile:
    case AnimationNameSource::BlendMask:
        for (const BoneBlendProfile& profile : skeleton.blendProfiles) {
            const bool isMask = profile.mode == BoneBlendProfileMode::BlendMask;
            if (isMask == (source == AnimationNameSource::BlendMask)) {
                add(profile.name);
            }
        }

        break;

    case AnimationNameSource::Curve:
        for (const SkeletonCurveInfo& curve : skeleton.curves) {
            add(curve.name);
        }

        if (added) {
            animation_graph_name_lists::SortNames(out);
        }

        break;

    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return added;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
