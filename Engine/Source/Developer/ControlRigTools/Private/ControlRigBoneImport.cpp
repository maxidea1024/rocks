#include <Base/Compiler.h>
#include <ControlRigTools/ControlRigBoneImport.h>

#include <Animation/Skeleton.h>
#include <Base/NumericLimits.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigHierarchyBuilder.h>
#include <Core/Assert.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Move.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {
namespace control_rig_bone_import {

inline constexpr uint32 None = NumericLimits<uint32>::Max();

// 스켈레톤의 본 하나다. 가상 본은 원본 본의 뒤에 온다.
struct ImportedBone {
    Name name;
    // 이 목록의 번호다. 없으면 None이다.
    uint32 parent = None;
    Transform3d local;
    // 이름이 같은 rig 본의 번호다. 없으면 None이다.
    uint32 element = None;
};

// 부모가 빠져 새 부모를 갖는 요소다.
struct MovedElement {
    explicit MovedElement(Allocator& allocator) noexcept : parents(allocator) {
    }

    uint32 element = None;
    Array<ControlRigParent> parents;
    Transform3d transform;
};

class BoneImport {
public:
    BoneImport(const Skeleton& skeleton, ControlRig& rig) noexcept
        : skeleton_(skeleton), rig_(rig), allocator_(rig.elements.GetAllocator()),
          bones_(allocator_), indices_(allocator_), isRemoved_(allocator_),
          removedNames_(allocator_), moved_(allocator_), fresh_(allocator_), result_(allocator_),
          old_(allocator_) {
    }

    Result<void> Run() noexcept {
        if (auto read = ReadBones(); !read) {
            return read;
        }

        if (auto matched = MatchElements(); !matched) {
            return matched;
        }

        if (auto moved = MoveChildren(); !moved) {
            return moved;
        }

        if (auto prepared = Prepare(); !prepared) {
            return prepared;
        }

        Commit();
        return Result<void>::Success();
    }

private:
    Result<void> ReadBones() noexcept {
        const usize rawCount = skeleton_.bones.bones.Size();
        const usize count = rawCount + skeleton_.virtualBones.Size();
        if (auto reserved = bones_.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto reserved = indices_.Reserve(count); !reserved) {
            return reserved;
        }

        Array<Transform3d> globals(allocator_);
        if (auto reserved = globals.TryReserve(count); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < rawCount; ++index) {
            const BoneInfo& bone = skeleton_.bones.bones[index];
            ImportedBone added;
            added.name = bone.name;
            added.local = skeleton_.bones.referencePose[index].ToTransform3d();
            Transform3d global = added.local;
            if (bone.parentIndex != NoParentBone) {
                added.parent = static_cast<uint32>(bone.parentIndex);
                global = Transform3d::MultiplyDiscardShear(added.local, globals[added.parent]);
            }

            (void)globals.TryPushBack(global);
            if (auto pushed = Push(added); !pushed) {
                return pushed;
            }
        }

        // 가상 본의 기준 자세는 대상 본의 자리다(UE FReferenceSkeleton::RebuildRefSkeleton).
        for (const VirtualBone& bone : skeleton_.virtualBones) {
            const uint32* const source = indices_.Find(bone.sourceBone);
            const uint32* const target = indices_.Find(bone.targetBone);
            ROCKS_ASSERT(source != nullptr && target != nullptr);
            const Transform3d global = globals[*target];
            ImportedBone added;
            added.name = bone.name;
            added.parent = *source;
            added.local = global.RelativeToDiscardShear(globals[*source]);
            (void)globals.TryPushBack(global);
            if (auto pushed = Push(added); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Push(const ImportedBone& bone) noexcept {
        auto inserted = indices_.Insert(bone.name, static_cast<uint32>(bones_.Size()));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        return bones_.TryPushBack(bone);
    }

    // rig의 요소를 셋으로 나눈다: 스켈레톤의 본과 이름이 같은 것, 빠질 것, 그대로 둘 것.
    Result<void> MatchElements() noexcept {
        if (auto sized = isRemoved_.TryResize(rig_.elements.Size()); !sized) {
            return sized;
        }

        for (uint32 index = 0; index < rig_.elements.Size(); ++index) {
            const ControlRigElement& element = rig_.elements[index];
            isRemoved_[index] = false;
            if (element.kind != RigElementKind::Bone) {
                ++keptCount_;
                continue;
            }

            const uint32* const bone = indices_.Find(element.name);
            if (bone != nullptr && bones_[*bone].element == None) {
                bones_[*bone].element = index;
            } else if (bone == nullptr && element.isFromSkeleton) {
                isRemoved_[index] = true;
                if (auto added = removedNames_.Add(element.name); !added) {
                    return Result<void>::Failure(added.Error());
                }
            } else {
                ++keptCount_;
            }
        }

        return Result<void>::Success();
    }

    bool IsMatched(uint32 element) const noexcept {
        if (rig_.elements[element].kind != RigElementKind::Bone) {
            return false;
        }

        const uint32* const bone = indices_.Find(rig_.elements[element].name);
        return bone != nullptr && bones_[*bone].element == element;
    }

    // 빠질 본을 따르던 요소에 위의 남은 요소를 이어 준다. 지금 자리를 지킨다.
    Result<void> MoveChildren() noexcept {
        for (uint32 index = 0; index < rig_.elements.Size(); ++index) {
            if (isRemoved_[index] || IsMatched(index)) {
                continue;
            }

            auto losesParent = LosesParent(rig_.elements[index]);
            if (!losesParent) {
                return Result<void>::Failure(losesParent.Error());
            }

            if (losesParent.Value()) {
                if (auto moved = MoveChild(index); !moved) {
                    return moved;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<bool> LosesParent(const ControlRigElement& element) noexcept {
        for (const ControlRigParent& parent : element.parents) {
            if (parent.kind != RigElementKind::Bone || !removedNames_.Contains(parent.name)) {
                continue;
            }

            // 계층은 부모를 바꿀 일이 있을 때만 만든다. 잘못된 rig에도 본은 가져올 수 있다.
            if (!hasOld_) {
                if (auto built = BuildRigHierarchy(rig_, old_); !built) {
                    return Result<bool>::Failure(built.Error());
                }

                hasOld_ = true;
            }

            return Result<bool>::Success(true);
        }

        return Result<bool>::Success(false);
    }

    Result<void> MoveChild(uint32 element) noexcept {
        MovedElement moved(allocator_);
        moved.element = element;
        const ControlRigElement& source = rig_.elements[element];
        const bool isControl = source.kind == RigElementKind::Control;
        const Transform3d global =
            isControl ? old_.ControlOffset(element, RigSpace::Global, RigPoseKind::Initial)
                      : old_.Transform(element, RigSpace::Global, RigPoseKind::Initial);
        Array<uint32> parents(allocator_);
        for (uint32 index = 0; index < old_.ParentCount(element); ++index) {
            uint32 parent = old_.Parent(element, index);
            while (parent != RigHierarchy::NoElement && isRemoved_[parent]) {
                parent = old_.ParentCount(parent) != 0 ? old_.Parent(parent, 0)
                                                       : RigHierarchy::NoElement;
            }

            if (parent == RigHierarchy::NoElement) {
                continue;
            }

            // 빠진 본 대신 따를 요소를 이미 따르고 있으면 가중치를 더한다.
            const Vec3d& weight = source.parents[index].weight;
            if (const usize known = IndexOf(parents.View(), parent); known != parents.Size()) {
                moved.parents[known].weight += weight;
                continue;
            }

            ControlRigParent entry;
            entry.kind = rig_.elements[parent].kind;
            entry.name = rig_.elements[parent].name;
            entry.weight = weight;
            if (auto pushed = moved.parents.TryPushBack(entry); !pushed) {
                return pushed;
            }

            if (auto pushed = parents.TryPushBack(parent); !pushed) {
                return pushed;
            }
        }

        if (auto changed = ChangeParents(element, moved.parents.View(), parents.View()); !changed) {
            return changed;
        }

        // 채널은 자리가 아니라 값이다. 부모가 바뀌어도 그대로다.
        if (IsChannel(element)) {
            moved.transform = source.transform;
            return moved_.TryPushBack(Move(moved));
        }

        // 새 부모를 기준으로 한 자리를 계층에서 읽는다.
        const bool isPlaced =
            isControl
                ? old_.SetControlOffset(element, global, RigSpace::Global, RigPoseKind::Initial)
                : old_.SetTransform(element, global, RigSpace::Global, RigPoseKind::Initial);
        if (!isPlaced) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        moved.transform = isControl
                              ? old_.ControlOffset(element, RigSpace::Local, RigPoseKind::Initial)
                              : old_.Transform(element, RigSpace::Local, RigPoseKind::Initial);
        return moved_.TryPushBack(Move(moved));
    }

    bool IsChannel(uint32 element) const noexcept {
        return old_.Kind(element) == RigElementKind::Control &&
               old_.ControlSettings(element).role == RigControlRole::Channel;
    }

    // 없으면 parents의 크기다.
    static usize IndexOf(Span<const uint32> parents, uint32 parent) noexcept {
        usize index = 0;
        while (index < parents.Size() && parents[index] != parent) {
            ++index;
        }

        return index;
    }

    Result<void> ChangeParents(uint32 element, Span<const ControlRigParent> entries,
                               Span<const uint32> parents) noexcept {
        RigHierarchyBuilder builder(old_);
        if (old_.Kind(element) == RigElementKind::Bone || IsChannel(element)) {
            return builder.SetParent(element,
                                     parents.IsEmpty() ? RigHierarchy::NoElement : parents[0],
                                     RigParentChange::KeepLocal);
        }

        if (auto cleared =
                builder.SetParent(element, RigHierarchy::NoElement, RigParentChange::KeepLocal);
            !cleared) {
            return cleared;
        }

        for (usize index = 0; index < parents.Size(); ++index) {
            const Vec3d& weight = entries[index].weight;
            if (auto added = builder.AddParent(element, parents[index],
                                               RigParentWeight(weight.x, weight.y, weight.z),
                                               RigParentChange::KeepLocal);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 실패할 수 있는 일을 모두 한다. rig는 아직 바꾸지 않는다.
    Result<void> Prepare() noexcept {
        const usize count = bones_.Size() + keptCount_;
        if (count > RigHierarchy::MaxElements) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto reserved = result_.TryReserve(count); !reserved) {
            return reserved;
        }

        if (auto reserved = fresh_.TryReserve(bones_.Size()); !reserved) {
            return reserved;
        }

        for (const ImportedBone& bone : bones_) {
            ControlRigElement element(allocator_);
            element.name = bone.name;
            element.transform = bone.local;
            element.isFromSkeleton = true;
            if (bone.parent != None) {
                ControlRigParent parent;
                parent.name = bones_[bone.parent].name;
                if (auto pushed = element.parents.TryPushBack(parent); !pushed) {
                    return pushed;
                }
            }

            (void)fresh_.TryPushBack(Move(element));
        }

        return Result<void>::Success();
    }

    void Commit() noexcept {
        for (usize index = 0; index < bones_.Size(); ++index) {
            ControlRigElement& added = fresh_[index];
            if (bones_[index].element != None) {
                ControlRigElement& previous = rig_.elements[bones_[index].element];
                added.tags = Move(previous.tags);
                added.metadata = Move(previous.metadata);
                added.isFromSkeleton = previous.isFromSkeleton;
            }

            (void)result_.TryPushBack(Move(added));
        }

        for (MovedElement& moved : moved_) {
            ControlRigElement& element = rig_.elements[moved.element];
            element.parents = Move(moved.parents);
            element.transform = moved.transform;
        }

        for (uint32 index = 0; index < rig_.elements.Size(); ++index) {
            if (!isRemoved_[index] && !IsMatched(index)) {
                (void)result_.TryPushBack(Move(rig_.elements[index]));
            }
        }

        rig_.elements = Move(result_);
    }

    const Skeleton& skeleton_;
    ControlRig& rig_;
    Allocator& allocator_;
    Array<ImportedBone> bones_;
    // 이름에서 bones_의 번호를 찾는다.
    HashMap<Name, uint32> indices_;
    Array<bool> isRemoved_;
    HashSet<Name> removedNames_;
    usize keptCount_ = 0;
    Array<MovedElement> moved_;
    Array<ControlRigElement> fresh_;
    Array<ControlRigElement> result_;
    RigHierarchy old_;
    bool hasOld_ = false;
};

} // namespace control_rig_bone_import

Result<void> ImportRigBones(const Skeleton& skeleton, NamePool& names, ControlRig& rig) noexcept {
    Allocator& allocator = rig.elements.GetAllocator();
    if (auto valid = ValidateSkeleton(skeleton, names, allocator); !valid) {
        return valid;
    }

    SoftObjectRef<Object> source(allocator);
    if (auto assigned = source.TryAssign(skeleton.Id(), StringView()); !assigned) {
        return assigned;
    }

    control_rig_bone_import::BoneImport import(skeleton, rig);
    if (auto imported = import.Run(); !imported) {
        return imported;
    }

    rig.skeletonSource = Move(source);
    return Result<void>::Success();
}

Result<void> ImportRigCurves(const Skeleton& skeleton, ControlRig& rig) noexcept {
    Allocator& allocator = rig.elements.GetAllocator();
    HashSet<Name> known(allocator);
    for (const ControlRigElement& element : rig.elements) {
        if (element.kind == RigElementKind::Curve) {
            if (auto added = known.Add(element.name); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    Array<Name> missing(allocator);
    for (const SkeletonCurveInfo& curve : skeleton.curves) {
        if (curve.name.IsNone() || known.Contains(curve.name)) {
            continue;
        }

        if (auto added = known.Add(curve.name); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto pushed = missing.TryPushBack(curve.name); !pushed) {
            return pushed;
        }
    }

    const usize count = rig.elements.Size() + missing.Size();
    if (count > RigHierarchy::MaxElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = rig.elements.TryReserve(count); !reserved) {
        return reserved;
    }

    for (const Name name : missing) {
        ControlRigElement element(allocator);
        element.kind = RigElementKind::Curve;
        element.name = name;
        (void)rig.elements.TryPushBack(Move(element));
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
