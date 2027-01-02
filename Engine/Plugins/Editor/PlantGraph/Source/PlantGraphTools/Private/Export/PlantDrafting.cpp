// 나무를 내보낼 메시로 만든다(Docs/Design/Foliage 19.3, 19.6절).
#include "../Bones/PlantBoneLookup.h"
#include "PlantMeshWriter.h"
#include "PlantSlotList.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <PlantGraph/Nodes/PlantBoneReductionSettings.h>
#include <PlantGraphTools/Bones/PlantBoneBuilding.h>
#include <PlantGraphTools/Bones/PlantSkinning.h>
#include <PlantGraphTools/Export/PlantCapsules.h>
#include <PlantGraphTools/Export/PlantDrafting.h>

namespace rocks::plant {

namespace {

constexpr uint32 UnusedIndex = NumericLimits<uint32>::Max();

// 취소를 이만큼의 잎마다 본다.
constexpr usize LeavesPerCheck = 256;

class DraftBuilder {
public:
    DraftBuilder(const PlantExportSettings& settings, const PlantDraftInput& input,
                 WorkerScheduler* scheduler, const CancelToken& cancel, PlantExportDraft& draft,
                 PlantDraftProblem& problem) noexcept
        : settings_(settings), input_(input), scheduler_(scheduler), cancel_(cancel), draft_(draft),
          problem_(problem), allocator_(draft.slots.GetAllocator()), slotList_(draft.slots),
          ownBones_(allocator_), weights_(allocator_), trunkSlots_(allocator_),
          leafCounts_(allocator_), leafSlots_(allocator_) {
    }

    Result<void> Run() noexcept {
        if (input_.body.mesh.indices.IsEmpty()) {
            return Fail(PlantExportFault::EmptyTrunk, 0, 0, ErrorCode::InvalidArgument);
        }

        hasLeaves_ = settings_.exportFoliage && input_.foliage != nullptr;
        ROCKS_ASSERT(!hasLeaves_ || input_.leafMeshes.Size() == input_.foliage->meshes.Size());
        using Step = Result<void> (DraftBuilder::*)() noexcept;
        const Step steps[] = {&DraftBuilder::CountLeaves,  &DraftBuilder::CheckSize,
                              &DraftBuilder::CollectSlots, &DraftBuilder::MakeBones,
                              &DraftBuilder::WriteMesh,    &DraftBuilder::Attach,
                              &DraftBuilder::AddCapsules};
        for (const Step step : steps) {
            if (auto going = cancel_.CheckCancelled(); !going) {
                return going;
            }

            if (auto done = (this->*step)(); !done) {
                return done;
            }
        }

        return Result<void>::Success();
    }

private:
    bool IsSkeletal() const noexcept {
        return settings_.meshType == PlantExportMeshType::Skeletal;
    }

    bool IsExpanded() const noexcept {
        return hasLeaves_ && !settings_.createAssembly;
    }

    Result<void> Fail(PlantExportFault fault, usize count, usize limit,
                      ErrorCode error = ErrorCode::CapacityExceeded) noexcept {
        problem_ = {.fault = fault, .count = count, .limit = limit};
        return Result<void>::Failure(error);
    }

    static bool IsShown(const PlantLeaf& leaf) noexcept {
        return leaf.scale > PlantExportDraft::MinLeafScale;
    }

    Result<void> CountLeaves() noexcept {
        if (!hasLeaves_) {
            return Result<void>::Success();
        }

        auto sized = leafCounts_.TryResize(input_.foliage->meshes.Size());
        if (sized) {
            for (const PlantLeaf& leaf : input_.foliage->leaves) {
                leafCounts_[leaf.mesh] += IsShown(leaf) ? 1 : 0;
            }
        }

        return sized;
    }

    Result<void> CheckSize() noexcept {
        usize attachments = 0;
        usize vertices = input_.body.mesh.vertices.Size();
        for (usize mesh = 0; mesh < leafCounts_.Size(); ++mesh) {
            const PlantLeafMesh& leaf = input_.leafMeshes[mesh];
            attachments += leafCounts_[mesh] * leaf.attachmentCount;
            vertices += leafCounts_[mesh] * leaf.geometry.positions.Size();
            if (IsExpanded() && leafCounts_[mesh] > 0 && leaf.geometry.indices.IsEmpty()) {
                return Fail(PlantExportFault::EmptyLeafMesh, mesh, 0, ErrorCode::InvalidArgument);
            }
        }

        if (IsExpanded()) {
            return vertices > PlantExportDraft::MaxVertices
                       ? Fail(PlantExportFault::TooManyVertices, vertices,
                              PlantExportDraft::MaxVertices)
                       : Result<void>::Success();
        }

        return attachments > PlantExportDraft::MaxAttachments
                   ? Fail(PlantExportFault::TooManyAttachments, attachments,
                          PlantExportDraft::MaxAttachments)
                   : Result<void>::Success();
    }

    Result<uint32> AddSlot(const SoftObjectRef<MaterialBase>& material, StringView name) noexcept {
        auto slot = slotList_.Add(material, name);
        if (!slot && slot.Error() == ErrorCode::CapacityExceeded) {
            (void)Fail(PlantExportFault::TooManySlots, draft_.slots.Size() + 1,
                       PlantExportDraft::MaxSlots);
        }

        return slot;
    }

    Result<void> CollectSlots() noexcept {
        const PlantBody& body = input_.body;
        Array<bool> isUsed(allocator_);
        if (auto sized = isUsed.TryResize(body.materials.Size()); !sized) {
            return sized;
        }

        for (const PlantTrunkPart& part : body.mesh.parts) {
            if (part.indexCount > 0) {
                isUsed[part.slot] = true;
            }
        }

        for (usize index = 0; index < body.materials.Size(); ++index) {
            auto slot = isUsed[index] ? AddSlot(body.materials[index], "Trunk")
                                      : Result<uint32>::Success(UnusedIndex);
            if (!slot) {
                return Result<void>::Failure(slot.Error());
            }

            if (auto added = trunkSlots_.TryPushBack(slot.Value()); !added) {
                return added;
            }
        }

        for (usize mesh = 0; mesh < leafCounts_.Size(); ++mesh) {
            if (auto added = CollectLeafSlots(mesh); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 쓰지 않는 잎 메시면 빈 목록을 더한다.
    Result<void> CollectLeafSlots(usize mesh) noexcept {
        Array<uint32> slots(allocator_);
        const PlantLeafMesh& leaf = input_.leafMeshes[mesh];
        for (usize index = 0; leafCounts_[mesh] > 0 && index < leaf.slots.Size(); ++index) {
            StringBuilder name(allocator_);
            if (auto made =
                    name.TryAppendFormat("{}_{}", leaf.name.View(), leaf.slots[index].name.View());
                !made) {
                return made;
            }

            auto slot = AddSlot(leaf.slots[index].material, name.View());
            if (!slot) {
                return Result<void>::Failure(slot.Error());
            }

            if (auto added = slots.TryPushBack(slot.Value()); !added) {
                return added;
            }
        }

        return leafSlots_.TryPushBack(Move(slots));
    }

    Result<void> MakeBones() noexcept {
        if (!IsSkeletal()) {
            return Result<void>::Success();
        }

        bones_ = input_.bones;
        if (bones_ == nullptr) {
            auto built =
                BuildPlantBones(PlantBoneReductionSettings(), input_.body, input_.tree, ownBones_);
            if (!built) {
                return built.Error() == ErrorCode::CapacityExceeded
                           ? Fail(PlantExportFault::TooManyBones, PlantBones::MaxBones + 1,
                                  PlantBones::MaxBones)
                           : Move(built);
            }

            bones_ = &ownBones_;
        }

        for (const PlantBone& bone : bones_->bones) {
            if (auto added = AddBone(bone); !added) {
                return added;
            }
        }

        return WeighPlantTrunk(input_.body, *bones_, scheduler_, weights_, cancel_);
    }

    Result<void> AddBone(const PlantBone& bone) noexcept {
        PlantExportBone added(allocator_);
        added.parent = bone.parent;
        if (bone.parent == PlantBone::None) {
            added.pose = Transform(Quatd(bone.rotation), Vec3d(bone.position), Vec3d::One());
            if (auto named = added.name.TryAssign("Root"); !named) {
                return named;
            }

            return draft_.bones.TryPushBack(Move(added));
        }

        const PlantBone& parent = bones_->bones[bone.parent];
        const Quatd back = Quatd(parent.rotation).Conjugate();
        const Quatd rotation = back * Quatd(bone.rotation);
        auto unit = rotation.TryNormalize();
        added.pose = Transform(unit ? unit.Value() : rotation,
                               back.RotateVector(Vec3d(bone.position) - Vec3d(parent.position)),
                               Vec3d::One());
        // 가지의 번호는 다른 가지가 빠져도 그대로라, 이름으로 단 소켓이 제자리에 남는다.
        const auto index = static_cast<uint32>(draft_.bones.Size());
        StringBuilder name(allocator_);
        auto done =
            name.TryAppendFormat("Branch{}_{}", input_.body.skeleton.branches[bone.branch].number,
                                 index - bones_->chains[bone.branch].firstBone);
        if (done) {
            done = added.name.TryAssign(name.View());
        }

        return done ? draft_.bones.TryPushBack(Move(added)) : Move(done);
    }

    Result<void> WriteMesh() noexcept {
        uint32 uvChannels = PlantTrunkVertex::UvCount;
        bool hasColors = false;
        for (usize mesh = 0; IsExpanded() && mesh < leafCounts_.Size(); ++mesh) {
            if (leafCounts_[mesh] > 0) {
                const PlantLeafGeometry& leaf = input_.leafMeshes[mesh].geometry;
                uvChannels = math::Max(uvChannels, leaf.uvChannels);
                hasColors = hasColors || !leaf.colors.IsEmpty();
            }
        }

        PlantMeshWriter writer(draft_.slots.View(), draft_.mesh);
        auto done = writer.Begin(uvChannels, hasColors, IsSkeletal());
        if (done) {
            done = writer.AddTrunk(input_.body, trunkSlots_.View(), weights_.View());
        }

        for (usize mesh = 0; done && IsExpanded() && mesh < leafCounts_.Size(); ++mesh) {
            if (leafCounts_[mesh] > 0) {
                done = AddLeavesOf(mesh, writer);
            }
        }

        return done;
    }

    Result<void> AddLeavesOf(usize mesh, PlantMeshWriter& writer) noexcept {
        auto done = writer.BeginLeaves(input_.leafMeshes[mesh].geometry, leafSlots_[mesh].View());
        const Span<const PlantLeaf> leaves = input_.foliage->leaves.View();
        for (usize index = 0; done && index < leaves.Size(); ++index) {
            if (index % LeavesPerCheck == 0) {
                done = cancel_.CheckCancelled();
            }

            if (done && leaves[index].mesh == mesh && IsShown(leaves[index])) {
                done = writer.AddLeaf(leaves[index], BoneOfLeaf(leaves[index]));
            }
        }

        return done;
    }

    uint32 BoneOfLeaf(const PlantLeaf& leaf) const noexcept {
        return IsSkeletal() ? BoneOfPlantLeaf(*bones_, leaf) : PlantExportBone::None;
    }

    Result<void> Attach() noexcept {
        if (!hasLeaves_ || IsExpanded()) {
            return Result<void>::Success();
        }

        Array<uint32> partOfMesh(allocator_);
        for (usize mesh = 0; mesh < leafCounts_.Size(); ++mesh) {
            const bool isUsed = leafCounts_[mesh] > 0;
            const uint32 part = isUsed ? static_cast<uint32>(draft_.parts.Size()) : UnusedIndex;
            if (auto added = partOfMesh.TryPushBack(part); !added) {
                return added;
            }

            if (!isUsed) {
                continue;
            }

            PlantExportPart made(allocator_);
            made.leafMesh = static_cast<uint32>(mesh);
            made.slots = Move(leafSlots_[mesh]);
            if (auto added = draft_.parts.TryPushBack(Move(made)); !added) {
                return added;
            }
        }

        for (const PlantLeaf& leaf : input_.foliage->leaves) {
            if (!IsShown(leaf)) {
                continue;
            }

            const PlantExportAttachment attachment{
                .part = partOfMesh[leaf.mesh],
                .transform = Transform(Quatd(leaf.rotation), Vec3d(leaf.position),
                                       Vec3d::One() * static_cast<double>(leaf.scale)),
                .bone = BoneOfLeaf(leaf)};
            if (auto added = draft_.attachments.TryPushBack(attachment); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddCapsules() noexcept {
        Array<PlantCapsule> capsules(allocator_);
        if (auto built =
                BuildPlantCapsules(settings_.collision, input_.body, input_.tree, capsules);
            !built) {
            return built;
        }

        Array<bool> hasBody(allocator_);
        if (auto sized = hasBody.TryResize(draft_.bones.Size()); !sized) {
            return sized;
        }

        for (const PlantCapsule& capsule : capsules) {
            const PlantExportCapsule placed = Place(capsule);
            if (auto added = draft_.capsules.TryPushBack(placed); !added) {
                return added;
            }

            if (placed.bone != PlantExportBone::None && !hasBody[placed.bone]) {
                hasBody[placed.bone] = true;
                ++draft_.bodyCount;
            }
        }

        return draft_.bodyCount > PlantExportDraft::MaxBodies
                   ? Fail(PlantExportFault::TooManyBodies, draft_.bodyCount,
                          PlantExportDraft::MaxBodies)
                   : Result<void>::Success();
    }

    PlantExportCapsule Place(const PlantCapsule& capsule) const noexcept {
        const Vec3 axis = capsule.end - capsule.start;
        PlantExportCapsule placed;
        placed.center = (capsule.start + capsule.end) * 0.5f;
        placed.rotation = math::FindBetweenNormals(Vec3::Up(), axis.NormalizedOr(Vec3::Up()));
        placed.radius = capsule.radius;
        placed.length = axis.Length();
        if (IsSkeletal()) {
            placed.bone = LastBoneAt(*bones_, capsule.branch, capsule.pointInBranch);
            const PlantBone& bone = bones_->bones[placed.bone];
            const Quat back = bone.rotation.Conjugate();
            placed.center = back.RotateVector(placed.center - bone.position);
            placed.rotation = back * placed.rotation;
        }

        return placed;
    }

    const PlantExportSettings& settings_;
    const PlantDraftInput& input_;
    WorkerScheduler* scheduler_;
    const CancelToken& cancel_;
    PlantExportDraft& draft_;
    PlantDraftProblem& problem_;
    Allocator& allocator_;
    PlantSlotList slotList_;
    PlantBones ownBones_;
    // 스킨 메시의 본이다. 정적 메시면 null이다.
    const PlantBones* bones_ = nullptr;
    Array<PlantBoneWeights> weights_;
    // 줄기의 슬롯마다의 색인이다. 쓰지 않으면 UnusedIndex다.
    Array<uint32> trunkSlots_;
    // 잎 메시마다 내보낼 잎의 수다. 잎을 내보내지 않으면 비었다.
    Array<usize> leafCounts_;
    Array<Array<uint32>> leafSlots_;
    bool hasLeaves_ = false;
};

} // namespace

Result<void> BuildPlantExportDraft(const PlantExportSettings& settings,
                                   const PlantDraftInput& input, WorkerScheduler* scheduler,
                                   PlantExportDraft& draft, PlantDraftProblem& problem,
                                   const CancelToken& cancel) noexcept {
    problem = {};
    PlantExportDraft built(draft.slots.GetAllocator());
    auto done = DraftBuilder(settings, input, scheduler, cancel, built, problem).Run();
    if (done) {
        draft = Move(built);
    }

    return done;
}

} // namespace rocks::plant
