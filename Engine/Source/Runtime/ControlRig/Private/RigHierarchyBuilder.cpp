#include <ControlRig/RigHierarchyBuilder.h>

#include "RigControlTransform.h"
#include "RigParentUpdate.h"

namespace rocks {

namespace {

constexpr RigPoseKind BothRigPoses[] = {RigPoseKind::Initial, RigPoseKind::Current};

} // namespace

Result<uint32> RigHierarchyBuilder::Add(RigElementKind kind, Name name, uint32 parent,
                                        const Transform3d& local) noexcept {
    RigHierarchy& rig = hierarchy_;
    const auto rotation = local.rotation.TryNormalize();
    if (!name.IsValid() || name.IsNone() || !rotation || !local.translation.IsFinite() ||
        !local.scale.IsFinite() ||
        (parent != RigHierarchy::NoElement && !rig.AllowsChildren(parent))) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const RigElementKey key{kind, name};
    if (rig.Find(key) != RigHierarchy::NoElement) {
        return Result<uint32>::Failure(ErrorCode::AlreadyExists);
    }

    const uint32 element = rig.ElementCount();
    if (element == RigHierarchy::MaxElements) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    // 자리를 모두 얻은 뒤에 넣는다.
    const usize count = static_cast<usize>(element) + 1;
    if (auto reserved = rig.elements_.TryEnsureCapacity(count); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto reserved = rig.links_.TryEnsureCapacity(rig.links_.Size() + 1); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto reserved = rig.stack_.TryEnsureCapacity(count); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto reserved = rig.visits_.TryEnsureCapacity(count); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto reserved = rig.ranks_.TryEnsureCapacity(count * RigHierarchy::PoseCount); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto inserted = rig.indices_.Insert(key, element); !inserted) {
        return Result<uint32>::Failure(inserted.Error());
    }

    RigHierarchy::Element added;
    added.key = key;
    added.hasShortNamesake = rig.HasShortNamesake(key);
    for (RigHierarchy::ElementPose& pose : added.poses) {
        pose.local = local;
        pose.local.rotation = rotation.Value();
    }

    (void)rig.elements_.TryPushBack(added);
    (void)rig.visits_.TryPushBack(0);
    rig.MarkRanksStale();
    if (parent != RigHierarchy::NoElement) {
        RigHierarchy::Link link;
        link.parent = parent;
        link.child = element;
        (void)rig.links_.TryPushBack(link);
        rig.AppendLink(static_cast<uint32>(rig.links_.Size() - 1));
    }

    ++rig.topologyVersion_;
    return Result<uint32>::Success(element);
}

Result<uint32> RigHierarchyBuilder::AddBone(Name name, uint32 parent,
                                            const Transform3d& local) noexcept {
    return Add(RigElementKind::Bone, name, parent, local);
}

Result<uint32> RigHierarchyBuilder::AddPivot(Name name, uint32 parent,
                                             const Transform3d& local) noexcept {
    return Add(RigElementKind::Pivot, name, parent, local);
}

Result<uint32> RigHierarchyBuilder::AddSocket(Name name, uint32 parent,
                                              const Transform3d& local) noexcept {
    return Add(RigElementKind::Socket, name, parent, local);
}

Result<uint32> RigHierarchyBuilder::AddModule(Name name, uint32 parent) noexcept {
    RigHierarchy& rig = hierarchy_;
    if (!name.IsValid() || name.IsNone() ||
        (parent != RigHierarchy::NoModule && parent >= rig.ModuleCount())) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (rig.FindModule(name) != RigHierarchy::NoModule) {
        return Result<uint32>::Failure(ErrorCode::AlreadyExists);
    }

    const uint32 module = rig.ModuleCount();
    if (module == RigHierarchy::MaxModules) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto added = rig.modules_.TryPushBack(RigHierarchy::Module{name, parent}); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(uint32(module));
}

Result<void> RigHierarchyBuilder::SetModule(uint32 element, uint32 module,
                                            Name shortName) noexcept {
    RigHierarchy& rig = hierarchy_;
    ROCKS_ASSERT(element < rig.ElementCount() && module < rig.ModuleCount());
    const RigElementKey shortKey{rig.Kind(element), shortName};
    ErrorCode error = ErrorCode::None;
    if (!shortName.IsValid() || shortName.IsNone() ||
        rig.ModuleOf(element) != RigHierarchy::NoModule) {
        error = ErrorCode::InvalidArgument;
    } else if (rig.shortIndices_.Find(RigModuleElementKey{module, shortKey}) != nullptr) {
        error = ErrorCode::AlreadyExists;
    } else if (auto added =
                   rig.shortIndices_.Insert(RigModuleElementKey{module, shortKey}, element);
               !added) {
        error = added.Error();
    }

    if (error != ErrorCode::None) {
        Remove(element);
        return Result<void>::Failure(error);
    }

    RigHierarchy::Element& entry = rig.elements_[element];
    entry.module = module;
    entry.shortName = shortName;
    const uint32 namesake = rig.Find(shortKey);
    if (namesake != RigHierarchy::NoElement) {
        rig.elements_[namesake].hasShortNamesake = true;
    }

    ++rig.topologyVersion_;
    return Result<void>::Success();
}

Result<uint32> RigHierarchyBuilder::AddControl(Name name, uint32 parent,
                                               const RigControlSettings& settings,
                                               const Transform3d& offset) noexcept {
    const auto rotation = offset.rotation.TryNormalize();
    if (!settings.IsValid() || !rotation || !offset.translation.IsFinite() ||
        !offset.scale.IsFinite()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    RigHierarchy& rig = hierarchy_;
    if (auto reserved = rig.controls_.TryEnsureCapacity(rig.controls_.Size() + 1); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    const RigControlValue value = settings.ApplyLimits(
        RigControlFromTransform(settings, Transform3d::Identity(), Rotator<double>()));
    auto added = Add(RigElementKind::Control, name, parent, RigControlToTransform(settings, value));
    if (!added) {
        return added;
    }

    RigHierarchy::Control control;
    control.settings = settings;
    for (const RigPoseKind pose : BothRigPoses) {
        const uint32 index = RigHierarchy::IndexOf(pose);
        control.offsets[index] = offset;
        control.offsets[index].rotation = rotation.Value();
        if (HasRigControlAngles(settings.type)) {
            control.angles[index] = value.AsRotator(RigControlAngleIndex(settings.type));
        }
    }

    rig.elements_[added.Value()].detail = static_cast<uint32>(rig.controls_.Size());
    (void)rig.controls_.TryPushBack(control);
    return added;
}

Result<uint32> RigHierarchyBuilder::AddCurve(Name name) noexcept {
    RigHierarchy& rig = hierarchy_;
    if (auto reserved = rig.curves_.TryEnsureCapacity(rig.curves_.Size() + 1); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    auto added = Add(RigElementKind::Curve, name, RigHierarchy::NoElement, Transform3d::Identity());
    if (added) {
        rig.elements_[added.Value()].detail = static_cast<uint32>(rig.curves_.Size());
        (void)rig.curves_.TryPushBack(RigHierarchy::Curve{});
    }

    return added;
}

Result<void> RigHierarchyBuilder::CheckParent(uint32 element, uint32 parent,
                                              bool isFollowed) const noexcept {
    if (!HasRigTransform(hierarchy_.Kind(element)) ||
        (parent != RigHierarchy::NoElement && !hierarchy_.AllowsChildren(parent))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (parent != RigHierarchy::NoElement && isFollowed) {
        for (const RigPoseKind pose : BothRigPoses) {
            if (hierarchy_.DependsOn(parent, element, pose)) {
                return Result<void>::Failure(ErrorCode::CycleDetected);
            }
        }
    }

    return Result<void>::Success();
}

template <class Edit>
void RigHierarchyBuilder::ChangeParents(uint32 element, RigParentChange change,
                                        Edit&& edit) noexcept {
    // 채널은 자리가 아니라 값이므로 부모가 바뀌어도 local을 지킨다.
    if (hierarchy_.IsChannel(element)) {
        change = RigParentChange::KeepLocal;
    }

    // 부모의 목록이 바뀌므로 가중만 견주어서는 차례가 그대로인지 알 수 없다.
    hierarchy_.MarkRanksStale();
    // edit는 두 자세의 부모를 함께 바꾼다. 안쪽이 바꾼 뒤에 바깥쪽이 마저 맞춘다.
    hierarchy_.ChangeParents(
        element, 0, change, [&]() noexcept { hierarchy_.ChangeParents(element, 1, change, edit); });
    ++hierarchy_.topologyVersion_;
}

template <class Keep>
void RigHierarchyBuilder::FilterLinks(Keep&& keep) noexcept {
    RigHierarchy& rig = hierarchy_;
    for (RigHierarchy::Element& element : rig.elements_) {
        element.firstParent = RigHierarchy::NoElement;
        element.lastParent = RigHierarchy::NoElement;
        element.firstChild = RigHierarchy::NoElement;
        element.lastChild = RigHierarchy::NoElement;
        element.parentCount = 0;
    }

    uint32 count = 0;
    for (uint32 link = 0; link < rig.links_.Size(); ++link) {
        if (keep(rig.links_[link])) {
            rig.links_[count] = rig.links_[link];
            rig.AppendLink(count);
            ++count;
        }
    }

    rig.visitedCount_ += rig.links_.Size();
    (void)rig.links_.TryResize(count);
    rig.MarkRanksStale();
}

Result<void> RigHierarchyBuilder::AddParent(uint32 element, uint32 parent,
                                            const RigParentWeight& weight,
                                            RigParentChange change) noexcept {
    RigHierarchy& rig = hierarchy_;
    if (!rig.AllowsParentChange(element) || parent == RigHierarchy::NoElement ||
        !weight.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (element == parent) {
        // 가중이 0이어도 자신은 따를 수 없으므로 목록에 두지 않는다.
        return Result<void>::Failure(ErrorCode::CycleDetected);
    }

    if (rig.FindLink(element, parent) != RigHierarchy::NoElement) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (rig.ParentCount(element) == RigHierarchy::MaxParents) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 손과 칼이 서로를 부모 목록에 두고 하나씩만 따르는 rig가 있으므로 가중이 0이면 순환이 아니다.
    if (auto checked = CheckParent(element, parent, weight.AffectsAny()); !checked) {
        return checked;
    }

    if (auto reserved = rig.links_.TryEnsureCapacity(rig.links_.Size() + 1); !reserved) {
        return reserved;
    }

    ChangeParents(element, change, [&]() noexcept {
        RigHierarchy::Link link;
        link.parent = parent;
        link.child = element;
        link.weights[0] = weight;
        link.weights[1] = weight;
        (void)rig.links_.TryPushBack(link);
        rig.AppendLink(static_cast<uint32>(rig.links_.Size() - 1));
    });
    return Result<void>::Success();
}

Result<void> RigHierarchyBuilder::SetParent(uint32 element, uint32 parent,
                                            RigParentChange change) noexcept {
    if (auto checked = CheckParent(element, parent, true); !checked) {
        return checked;
    }

    RigHierarchy& rig = hierarchy_;
    if (auto reserved = rig.links_.TryEnsureCapacity(rig.links_.Size() + 1); !reserved) {
        return reserved;
    }

    ChangeParents(element, change, [&]() noexcept {
        // 에셋을 읽을 때는 부모 없이 더한 요소를 하나씩 잇는다. 그때마다 모든 연결을 훑지 않는다.
        if (rig.ParentCount(element) != 0) {
            FilterLinks([element](const RigHierarchy::Link& link) noexcept {
                return link.child != element;
            });
        }

        if (parent != RigHierarchy::NoElement) {
            RigHierarchy::Link link;
            link.parent = parent;
            link.child = element;
            (void)rig.links_.TryPushBack(link);
            rig.AppendLink(static_cast<uint32>(rig.links_.Size() - 1));
        }
    });
    return Result<void>::Success();
}

Result<void> RigHierarchyBuilder::RemoveParent(uint32 element, uint32 parent,
                                               RigParentChange change) noexcept {
    if (parent == RigHierarchy::NoElement ||
        hierarchy_.FindLink(element, parent) == RigHierarchy::NoElement) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ChangeParents(element, change, [&]() noexcept {
        FilterLinks([element, parent](const RigHierarchy::Link& link) noexcept {
            return link.child != element || link.parent != parent;
        });
    });
    return Result<void>::Success();
}

Result<void> RigHierarchyBuilder::Rename(uint32 element, Name name) noexcept {
    RigHierarchy& rig = hierarchy_;
    if (!name.IsValid() || name.IsNone() || rig.ModuleOf(element) != RigHierarchy::NoModule) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const RigElementKey key{rig.Kind(element), name};
    const uint32 found = rig.Find(key);
    if (found != RigHierarchy::NoElement && found != element) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (found == RigHierarchy::NoElement) {
        if (auto inserted = rig.indices_.Insert(key, element); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        (void)rig.indices_.Erase(rig.Key(element));
    }

    rig.elements_[element].key = key;
    rig.elements_[element].hasShortNamesake = rig.HasShortNamesake(key);
    ++rig.topologyVersion_;
    return Result<void>::Success();
}

void RigHierarchyBuilder::Remove(uint32 element) noexcept {
    RigHierarchy& rig = hierarchy_;
    ROCKS_ASSERT(element < rig.ElementCount());
    for (const RigPoseKind pose : BothRigPoses) {
        rig.HoldChildren(element, RigHierarchy::IndexOf(pose));
    }

    // 어느 모듈이 단 것이든 지운다.
    const RigHierarchy::Element& removed = rig.elements_[element];
    while (removed.firstTag != RigHierarchy::NoElement) {
        const RigHierarchy::Tag tag = rig.tags_[removed.firstTag];
        (void)rig.RemoveTag(element, tag.name, tag.module);
    }

    while (removed.firstMetadata != RigHierarchy::NoElement) {
        (void)rig.ClearMetadata(element, rig.metadata_[removed.firstMetadata].module);
    }

    const RigElementKind kind = rig.Kind(element);
    const uint32 detail = rig.elements_[element].detail;
    (void)rig.indices_.Erase(rig.Key(element));
    if (rig.ModuleOf(element) != RigHierarchy::NoModule) {
        (void)rig.shortIndices_.Erase(RigHierarchy::ShortKey(rig.elements_[element]));
    }

    (void)rig.elements_.TryRemoveAt(element);
    (void)rig.visits_.TryRemoveAt(element);
    if (kind == RigElementKind::Control) {
        (void)rig.controls_.TryRemoveAt(detail);
    } else if (kind == RigElementKind::Curve) {
        (void)rig.curves_.TryRemoveAt(detail);
    }

    for (uint32 index = 0; index < rig.ElementCount(); ++index) {
        RigHierarchy::Element& entry = rig.elements_[index];
        if (entry.key.kind == kind && detail != RigHierarchy::NoElement && entry.detail > detail) {
            --entry.detail;
        }

        if (index >= element) {
            *rig.indices_.Find(entry.key) = index;
            if (entry.module != RigHierarchy::NoModule) {
                *rig.shortIndices_.Find(RigHierarchy::ShortKey(entry)) = index;
            }
        }
    }

    FilterLinks([element](RigHierarchy::Link& link) noexcept {
        if (link.parent == element || link.child == element) {
            return false;
        }

        link.parent -= link.parent > element ? 1 : 0;
        link.child -= link.child > element ? 1 : 0;
        return true;
    });
    ++rig.topologyVersion_;
}

void RigHierarchyBuilder::Clear() noexcept {
    RigHierarchy& rig = hierarchy_;
    rig.elements_.Clear();
    rig.links_.Clear();
    rig.controls_.Clear();
    rig.curves_.Clear();
    rig.tags_.Clear();
    rig.freeTag_ = RigHierarchy::NoElement;
    rig.metadata_.Clear();
    rig.freeMetadata_ = RigHierarchy::NoElement;
    rig.ownMetadata_ = RigHierarchy::NoElement;
    rig.indices_.Clear();
    rig.modules_.Clear();
    rig.shortIndices_.Clear();
    rig.stack_.Clear();
    rig.visits_.Clear();
    rig.MarkRanksStale();
    ++rig.topologyVersion_;
}

} // namespace rocks
