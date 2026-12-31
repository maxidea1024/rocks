#include "ControlRigMeshRows.h"

#include "ControlRigElementValue.h"
#include "ControlRigLinkMath.h"

#include <ControlRig/ControlRigInstance.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshPoseView.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::detail {

namespace control_rig_mesh_rows {

bool IsUsable(ControlRigLinkState state) noexcept {
    return state == ControlRigLinkState::Linked || state == ControlRigLinkState::UnusableTransform;
}

bool IsSame(const Transform3d& left, const Transform3d& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

bool Has(Span<const ObjectHandle> components, ObjectHandle component) noexcept {
    for (const ObjectHandle value : components) {
        if (value == component) {
            return true;
        }
    }

    return false;
}

// 앞의 count줄 가운데 본이 같은 것이 있는지다.
bool HasBone(Span<const ControlRigMeshRow> rows, usize count, uint32 bone) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (rows[index].bone == bone) {
            return true;
        }
    }

    return false;
}

bool HasCurve(Span<const ControlRigMeshRow> rows, Name curve) noexcept {
    for (const ControlRigMeshRow& row : rows) {
        if (row.curve == curve) {
            return true;
        }
    }

    return false;
}

bool HasElement(Span<const ControlRigMeshRow> rows, uint32 element) noexcept {
    for (const ControlRigMeshRow& row : rows) {
        if (row.element == element) {
            return true;
        }
    }

    return false;
}

// 컴포넌트의 자리를 element에 넣는 잇기가 있는지다.
bool IsMovedByLink(const ControlRigLinkTable& table, Span<const ControlRigLink> links,
                   uint32 element) noexcept {
    const Span<const ControlRigLinkSlot> slots = table.Slots();
    for (usize index = 0; index < slots.Size(); ++index) {
        if (links[index].direction == ControlRigLinkDirection::Input &&
            slots[index].element == element && IsUsable(slots[index].state)) {
            return true;
        }
    }

    return false;
}

} // namespace control_rig_mesh_rows

// --- 짝짓기 ---

Result<uint32> ControlRigMeshRows::MeshOf(World& world, ObjectHandle component,
                                          Array<Mesh>& meshes) noexcept {
    using Found = Result<uint32>;
    for (usize index = 0; index < meshes.Size(); ++index) {
        if (meshes[index].component == component) {
            return Found::Success(static_cast<uint32>(index));
        }
    }

    Mesh mesh(meshes.GetAllocator());
    mesh.component = component;
    (void)world.With<SkeletalMeshComponent>(
        component,
        [&](const SkeletalMeshComponent& value) noexcept { mesh.shared = value.PoseView().mesh; });
    if (!mesh.shared) {
        return Found::Failure(ErrorCode::NotFound);
    }

    auto added = meshes.TryPushBack(Move(mesh));
    return added ? Found::Success(static_cast<uint32>(meshes.Size() - 1))
                 : Found::Failure(added.Error());
}

Result<void> ControlRigMeshRows::AddLink(World& world, const ControlRigLink& link, uint32 index,
                                         const ControlRigLinkSlot& slot,
                                         Array<Mesh>& meshes) noexcept {
    const auto mesh = MeshOf(world, slot.component, meshes);
    if (!mesh) {
        // 찾은 뒤에 사라졌다. 다음 프레임에 표가 바뀐다.
        return mesh.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                   : Result<void>::Failure(mesh.Error());
    }

    ControlRigMeshRow row;
    row.element = slot.element;
    row.space = link.space;
    row.weight = RigLinkWeight(link.weight);
    row.offset = link.offset.ToTransform3d();
    row.link = index;
    if (link.elementKind == RigElementKind::Curve) {
        row.curve = link.bone.IsNone() ? link.element : link.bone;
        return meshes[mesh.Value()].curves.TryPushBack(row);
    }

    row.bone = static_cast<uint32>(slot.bone);
    return meshes[mesh.Value()].bones.TryPushBack(row);
}

Result<bool> ControlRigMeshRows::AddMeshLink(World& world, const ControlRigInstance& rig,
                                             const ControlRigLinkTable& table,
                                             Span<const ControlRigLink> links,
                                             const ControlRigMeshLink& link, uint32 index,
                                             Array<Mesh>& meshes) noexcept {
    const bool isInput = link.direction == ControlRigLinkDirection::Input;
    const auto isTaken = [&](uint32 element) noexcept {
        if (control_rig_mesh_rows::IsMovedByLink(table, links, element)) {
            return true;
        }

        for (const Mesh& mesh : meshes) {
            // 이 잇기가 더한 줄은 요소가 모두 다르다.
            if (control_rig_mesh_rows::HasElement(mesh.bones.View(), element) ||
                control_rig_mesh_rows::HasElement(mesh.curves.View(), element)) {
                return true;
            }
        }

        return false;
    };

    const auto found = MeshOf(world, table.Meshes()[index].component, meshes);
    if (!found) {
        return found.Error() == ErrorCode::NotFound ? Result<bool>::Success(true)
                                                    : Result<bool>::Failure(found.Error());
    }

    Mesh& mesh = meshes[found.Value()];
    ControlRigMeshRow row;
    row.space = link.space;
    row.meshLink = index;
    bool hasMatch = false;
    const PoseSkeleton& bones = mesh.shared->bones;
    const usize boneRows = mesh.bones.Size();
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        row.bone = bone;
        row.element = rig.Hierarchy().Find({RigElementKind::Bone, bones.BoneName(bone)});
        if (row.element == RigHierarchy::NoElement) {
            continue;
        }

        hasMatch = true;
        if (isInput ? isTaken(row.element)
                    : control_rig_mesh_rows::HasBone(mesh.bones.View(), boneRows, bone)) {
            continue;
        }

        if (auto added = mesh.bones.TryPushBack(row); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (!link.linksCurves) {
        return Result<bool>::Success(hasMatch);
    }

    row.bone = 0;
    // morph의 커브는 스켈레톤에 없을 수 있다.
    const Span<const Name> lists[] = {mesh.shared->curveNames.View(),
                                      mesh.shared->morphCurves.View()};
    for (const Span<const Name>& names : lists) {
        for (const Name name : names) {
            row.curve = name;
            row.element = rig.Hierarchy().Find({RigElementKind::Curve, name});
            if (row.element == RigHierarchy::NoElement) {
                continue;
            }

            hasMatch = true;
            if (isInput ? isTaken(row.element)
                        : control_rig_mesh_rows::HasCurve(mesh.curves.View(), name)) {
                continue;
            }

            if (auto added = mesh.curves.TryPushBack(row); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }
    }

    return Result<bool>::Success(hasMatch);
}

Result<void> ControlRigMeshRows::FinishOutputs(Array<Mesh>& meshes) noexcept {
    for (usize index = meshes.Size(); index > 0; --index) {
        Mesh& mesh = meshes[index - 1];
        bool isUsed = false;
        for (const ControlRigMeshRow& row : mesh.bones) {
            isUsed = isUsed || row.weight > 0.0f;
            mesh.usesWorld = mesh.usesWorld || row.space == ControlRigLinkSpace::World;
        }

        for (const ControlRigMeshRow& row : mesh.curves) {
            isUsed = isUsed || row.weight > 0.0f;
        }

        // 가중이 모두 0이면 잇지 않은 것과 같다. 메시는 하던 재생을 한다.
        if (!isUsed) {
            (void)meshes.TryRemoveAt(index - 1);
            continue;
        }

        algo::Sort(mesh.bones.View(),
                   [](const ControlRigMeshRow& left, const ControlRigMeshRow& right) noexcept {
                       return left.bone < right.bone;
                   });
        if (auto reserved = mesh.given.curves.TryReserve(static_cast<uint32>(mesh.curves.Size()));
            !reserved) {
            return reserved;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigMeshRows::Refresh(World& world, ObjectHandle self,
                                         const ControlRigInstance& rig, ControlRigLinkTable& table,
                                         Span<const ControlRigLink> links,
                                         Span<const ControlRigMeshLink> meshLinks) noexcept {
    // 다시 만들기를 기다리는 동안에는 짝지을 요소가 없다. 자세를 주던 메시는 그대로 둔다.
    if (serial_ == table.Serial() || rig.ConstructionSerial() == 0) {
        return Result<void>::Success();
    }

    Array<Mesh> inputs(inputs_.GetAllocator());
    Array<Mesh> outputs(outputs_.GetAllocator());
    const Span<const ControlRigLinkSlot> slots = table.Slots();
    for (usize index = 0; index < slots.Size(); ++index) {
        if (!slots[index].usesPose || !control_rig_mesh_rows::IsUsable(slots[index].state)) {
            continue;
        }

        const bool isInput = links[index].direction == ControlRigLinkDirection::Input;
        if (auto added = AddLink(world, links[index], static_cast<uint32>(index), slots[index],
                                 isInput ? inputs : outputs);
            !added) {
            return added;
        }
    }

    // 이미 있는 줄이 이기므로 뒤의 잇기부터 더한다.
    for (usize index = meshLinks.Size(); index > 0; --index) {
        const ControlRigMeshLink& link = meshLinks[index - 1];
        ControlRigMeshLinkSlot& slot = table.Meshes()[index - 1];
        if (slot.found != ControlRigLinkState::Linked) {
            continue;
        }

        const bool isInput = link.direction == ControlRigLinkDirection::Input;
        const auto added = AddMeshLink(world, rig, table, links, link,
                                       static_cast<uint32>(index - 1), isInput ? inputs : outputs);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        table.NoteMesh(self, rig, link, slot,
                       added.Value() ? ControlRigLinkState::Linked
                                     : ControlRigLinkState::NothingInCommon);
    }

    if (auto finished = FinishOutputs(outputs); !finished) {
        return finished;
    }

    Array<ObjectHandle> claimed(claimed_.GetAllocator());
    if (auto reserved = claimed.TryReserve(outputs.Size() + claimed_.Size()); !reserved) {
        return reserved;
    }

    for (const Mesh& mesh : outputs) {
        (void)claimed.TryPushBack(mesh.component);
    }

    for (const ObjectHandle component : claimed_) {
        if (!control_rig_mesh_rows::Has(claimed.View(), component) &&
            IsWaiting(table, links, meshLinks, component)) {
            (void)claimed.TryPushBack(component);
        }
    }

    const Array<ObjectHandle> before = Move(claimed_);
    inputs_ = Move(inputs);
    outputs_ = Move(outputs);
    claimed_ = Move(claimed);
    serial_ = table.Serial();
    for (const ObjectHandle old : before) {
        if (!control_rig_mesh_rows::Has(claimed_.View(), old)) {
            ReleaseMesh(world, self, old);
        }
    }

    return Result<void>::Success();
}

bool ControlRigMeshRows::IsWaiting(const ControlRigLinkTable& table,
                                   Span<const ControlRigLink> links,
                                   Span<const ControlRigMeshLink> meshLinks,
                                   ObjectHandle component) noexcept {
    const Span<const ControlRigLinkSlot> slots = table.Slots();
    for (usize index = 0; index < slots.Size(); ++index) {
        if (slots[index].component == component && slots[index].usesPose &&
            slots[index].found == ControlRigLinkState::WaitingForMesh &&
            links[index].direction == ControlRigLinkDirection::Output &&
            RigLinkWeight(links[index].weight) > 0.0f) {
            return true;
        }
    }

    const Span<const ControlRigMeshLinkSlot> meshes = table.Meshes();
    for (usize index = 0; index < meshes.Size(); ++index) {
        if (meshes[index].component == component &&
            meshes[index].found == ControlRigLinkState::WaitingForMesh &&
            meshLinks[index].direction == ControlRigLinkDirection::Output) {
            return true;
        }
    }

    return false;
}

void ControlRigMeshRows::ReleaseMesh(World& world, ObjectHandle self,
                                     ObjectHandle component) noexcept {
    (void)world.With<SkeletalMeshComponent>(
        component, [&](SkeletalMeshComponent& mesh) noexcept { mesh.ReleasePose(self); });
}

void ControlRigMeshRows::Release(World& world, ObjectHandle self) noexcept {
    for (Mesh& mesh : outputs_) {
        mesh.isCurrent = false;
    }

    for (const ObjectHandle component : claimed_) {
        ReleaseMesh(world, self, component);
    }
}

// --- 입력 ---

Result<void> ControlRigMeshRows::Read(World& world, const Transform3d& rigToWorld,
                                      ControlRigLinkTable& table,
                                      Array<ControlRigElementInput>& inputs,
                                      Array<ControlRigCurveInput>& curves) noexcept {
    for (Mesh& mesh : inputs_) {
        const PoseSkeleton& bones = mesh.shared->bones;
        if (auto sized = places_.TryResize(bones.BoneCount()); !sized) {
            return sized;
        }

        if (auto reserved = inputs.TryReserve(inputs.Size() + mesh.bones.Size()); !reserved) {
            return reserved;
        }

        if (auto reserved = curves.TryReserve(curves.Size() + mesh.curves.Size()); !reserved) {
            return reserved;
        }

        const auto read = world.With<SkeletalMeshComponent>(
            mesh.component, [&](const SkeletalMeshComponent& component) noexcept {
                const SkeletalMeshPoseView pose = component.PoseView();
                // 메시가 바뀌었거나 아직 한 번도 계산하지 않았다. 앞의 것은 다음 프레임에 다시
                // 잇는다.
                if (pose.mesh != mesh.shared || pose.component.Size() != bones.BoneCount()) {
                    return;
                }

                ReadMeshPlaces(bones, pose.component, pose.evaluated, places_.View());
                const Transform3d meshToWorld =
                    component.WorldTransformOrComponents().ToTransform3d();
                for (ControlRigMeshRow& row : mesh.bones) {
                    const bool isLink = row.link != ControlRigElementInput::NoLink;
                    const Transform3d place =
                        row.space == ControlRigLinkSpace::World
                            ? PlaceRigTransform(places_[row.bone], meshToWorld)
                            : places_[row.bone];
                    ControlRigElementInput input;
                    input.element = row.element;
                    input.target = ElementPlaceFrom(place, row.offset, rigToWorld, row.space);
                    input.weight = row.weight;
                    input.base = isLink ? &table.Slots()[row.link].base : nullptr;
                    input.solved = isLink ? &table.Slots()[row.link].solved : &row.solved;
                    input.link = row.link;
                    input.meshLink = row.meshLink;
                    (void)inputs.TryPushBack(input);
                }

                for (ControlRigMeshRow& row : mesh.curves) {
                    const bool isLink = row.link != ControlRigElementInput::NoLink;
                    ControlRigCurveInput input;
                    input.element = row.element;
                    input.value = pose.curves != nullptr ? pose.curves->Get(row.curve) : 0.0f;
                    input.weight = row.weight;
                    input.base = isLink ? &table.Slots()[row.link].curveBase : nullptr;
                    input.solved = isLink ? &table.Slots()[row.link].solved : &row.solved;
                    (void)curves.TryPushBack(input);
                }
            });
        // 사라진 메시도 다음 프레임에 끊긴다.
        (void)read;
    }

    return Result<void>::Success();
}

void ControlRigMeshRows::ForgetSolved() noexcept {
    for (Mesh& mesh : inputs_) {
        for (ControlRigMeshRow& row : mesh.bones) {
            row.solved.isSolved = false;
        }

        for (ControlRigMeshRow& row : mesh.curves) {
            row.solved.isSolved = false;
        }
    }
}

usize ControlRigMeshRows::SolvedCount() const noexcept {
    usize count = 0;
    for (const Mesh& mesh : inputs_) {
        for (const ControlRigMeshRow& row : mesh.bones) {
            count += row.solved.isSolved ? 1 : 0;
        }

        for (const ControlRigMeshRow& row : mesh.curves) {
            count += row.solved.isSolved ? 1 : 0;
        }
    }

    return count;
}

// --- 출력 ---

void ControlRigMeshRows::Keep(const ControlRigInstance& rig, bool isSolved) noexcept {
    const RigHierarchy& hierarchy = rig.Hierarchy();
    for (Mesh& mesh : outputs_) {
        if (mesh.hasValues && !isSolved) {
            continue;
        }

        for (ControlRigMeshRow& row : mesh.bones) {
            row.place = hierarchy.Transform(row.element, RigSpace::Global);
        }

        for (ControlRigMeshRow& row : mesh.curves) {
            row.value = hierarchy.CurveValue(row.element);
        }

        mesh.hasValues = true;
        mesh.isCurrent = false;
    }
}

Result<void> ControlRigMeshRows::Write(World& world, ObjectHandle self, usize index,
                                       const Transform3d& rigToWorld) noexcept {
    Mesh& mesh = outputs_[index];
    if (!mesh.hasValues) {
        return Result<void>::Success();
    }

    const uint32 boneCount = mesh.shared->bones.BoneCount();
    if (auto sized = places_.TryResize(boneCount); !sized) {
        return sized;
    }

    if (auto sized = local_.TryResize(boneCount); !sized) {
        return sized;
    }

    posed_.Clear();
    if (auto reserved = posed_.TryReserve(mesh.bones.Size()); !reserved) {
        return reserved;
    }

    Result<void> written = Result<void>::Success();
    (void)world.With<SkeletalMeshComponent>(
        mesh.component, [&](SkeletalMeshComponent& component) noexcept {
            // 이번 프레임에 메시가 바뀌었다. 다음 프레임에 다시 잇는다.
            if (component.PoseView().mesh != mesh.shared) {
                return;
            }

            const Transform3d meshToWorld = component.WorldTransformOrComponents().ToTransform3d();
            const bool isInPlace =
                !mesh.usesWorld || (control_rig_mesh_rows::IsSame(mesh.givenRig, rigToWorld) &&
                                    control_rig_mesh_rows::IsSame(mesh.givenMesh, meshToWorld));
            // 메시를 바꿨다가 되돌리면 자료는 같아도 준 자세는 버려졌다.
            if (mesh.isCurrent && isInPlace && component.HoldsPoseOf(self)) {
                return;
            }

            for (const ControlRigMeshRow& row : mesh.bones) {
                if (row.weight > 0.0f) {
                    ControlRigPosedBone posed;
                    posed.bone = row.bone;
                    posed.weight = row.weight;
                    posed.place = ComponentPlaceFrom(row.place, row.offset, rigToWorld, row.space);
                    if (row.space == ControlRigLinkSpace::World) {
                        posed.place =
                            RemoveRigTransform(posed.place, meshToWorld, Transform3d::Identity());
                    }

                    (void)posed_.TryPushBack(posed);
                }
            }

            BuildMeshPose(mesh.shared->bones, posed_.View(), places_.View(), local_.View());
            usize next = 0;
            for (ControlRigMeshRow& row : mesh.bones) {
                row.isRefused = row.weight > 0.0f && posed_[next].isRefused;
                next += row.weight > 0.0f ? 1 : 0;
            }

            mesh.given.curves.Clear();
            for (const ControlRigMeshRow& row : mesh.curves) {
                const float value = static_cast<float>(row.value * row.weight);
                if (written && math::IsFinite(value)) {
                    written = mesh.given.curves.TrySet(row.curve, value);
                }
            }

            if (!written) {
                return;
            }

            // 거절되면(다른 컴포넌트가 방금 잡았거나, 처리기가 놓았다) 다음 프레임에 까닭을 본다.
            auto given = component.TakePose(self);
            if (given) {
                given = component.GivePose(self, local_.View(), mesh.given);
            }

            if (!given && given.Error() == ErrorCode::OutOfMemory) {
                written = Move(given);
                return;
            }

            mesh.isCurrent = given.IsOk();
            mesh.givenRig = rigToWorld;
            mesh.givenMesh = meshToWorld;
        });
    return written;
}

} // namespace rocks::detail
