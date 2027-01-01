// Export 노드 하나를 에셋으로 쓴다(Docs/Design/Foliage 19.4절).
#include "PlantNodeExport.h"

#include "PlantAssetAccess.h"
#include "PlantMeshAssetWriter.h"
#include "PlantPhysicsWriter.h"
#include "PlantRecordKeeping.h"
#include "PlantSkeletonWriter.h"

#include <Animation/Skeleton.generated.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Material/MaterialSurfaceSidesResolution.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PlantGraphTools/Export/PlantDrafting.h>
#include <PlantGraphTools/Export/PlantFingerprint.h>

namespace rocks::plant {

namespace {

// 노드가 아니라 실행 전체를 멈추는 오류다.
bool StopsRun(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::Cancelled;
}

} // namespace

PlantNodeExport::PlantNodeExport(const Settings& settings, PlantExportItem& item,
                                 Allocator& allocator) noexcept
    : settings_(settings), item_(item), allocator_(allocator),
      packages_(settings.service.Packages()),
      meshes_(allocator, packages_, settings.options.scheduler), surfaces_(allocator, packages_),
      targets_(allocator), leaves_(allocator), leafObjects_(allocator), leafAssets_(allocator),
      draft_(allocator), next_(allocator) {
}

template <class... Args>
Result<void> PlantNodeExport::Stop(StringView format, const Args&... args) noexcept {
    StringBuilder text(allocator_);
    if (auto made = text.TryAppendFormat(format, args...); !made) {
        return made;
    }

    if (auto assigned = item_.problem.TryAssign(text.View()); !assigned) {
        return assigned;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> PlantNodeExport::StopAt(StringView what, StringView path, ErrorCode error,
                                     const AssetDiagnostic* diagnostic) noexcept {
    if (StopsRun(error)) {
        return Result<void>::Failure(error);
    }

    return diagnostic != nullptr && diagnostic->code != AssetDiagnosticCode::None
               ? Stop("{} {} ({}, {})", what, path, ErrorCodeName(error),
                      AssetDiagnosticName(diagnostic->code))
               : Stop("{} {} ({})", what, path, ErrorCodeName(error));
}

template <class... Args>
Result<void> PlantNodeExport::Warn(StringView format, const Args&... args) noexcept {
    StringBuilder text(allocator_);
    if (auto made = text.TryAppendFormat(format, args...); !made) {
        return made;
    }

    String warning(item_.warnings.GetAllocator());
    if (auto assigned = warning.TryAssign(text.View()); !assigned) {
        return assigned;
    }

    return item_.warnings.TryPushBack(Move(warning));
}

bool PlantNodeExport::IsSkeletal() const noexcept {
    return settings_.node.settings.meshType == PlantExportMeshType::Skeletal;
}

const PlantExportRecord* PlantNodeExport::OwnRecord() const noexcept {
    const PlantExportRecord* const record = settings_.record;
    return record != nullptr && !targets_.mesh.existing.IsNull() &&
                   record->mesh.asset == targets_.mesh.existing
               ? record
               : nullptr;
}

Result<void> PlantNodeExport::Run() noexcept {
    auto done = Export();
    if (done) {
        return done;
    }

    item_.state = PlantExportState::Failed;
    if (StopsRun(done.Error())) {
        return done;
    }

    if (!item_.problem.IsEmpty()) {
        return Result<void>::Success();
    }

    auto stopped = StopAt("the plant cannot be exported to", item_.meshPath.View(), done.Error());
    return StopsRun(stopped.Error()) ? Move(stopped) : Result<void>::Success();
}

Result<void> PlantNodeExport::Export() noexcept {
    if (settings_.node.error != ErrorCode::None) {
        return Stop("the settings of the Export node cannot be read ({})",
                    ErrorCodeName(settings_.node.error));
    }

    if (auto found = FindTargets(); !found || item_.state == PlantExportState::Skipped) {
        return found;
    }

    if (auto computed = Compute(); !computed) {
        return computed;
    }

    if (auto read = ReadLeaves(); !read) {
        return read;
    }

    if (auto made = MakeDraft(); !made) {
        return made;
    }

    if (auto warned = WarnMovedMesh(); !warned) {
        return warned;
    }

    if (!settings_.options.isForced && IsUnchanged()) {
        item_.state = PlantExportState::Unchanged;
        return Result<void>::Success();
    }

    if (auto checked = CheckMaterials(); !checked) {
        return checked;
    }

    if (settings_.options.isCheck) {
        item_.state = PlantExportState::Planned;
        return Result<void>::Success();
    }

    if (auto written = Write(); !written) {
        return written;
    }

    item_.state = PlantExportState::Written;
    item_.mesh = mesh_.id;
    return Result<void>::Success();
}

Result<void> PlantNodeExport::FindTargets() noexcept {
    const PlantExportSettings& node = settings_.node.settings;
    const PlantTargetRequest request{.graph = item_.graphPath.View(),
                                     .settings = node,
                                     .record = settings_.record,
                                     .needsPhysics = IsSkeletal() &&
                                                     node.collision != PlantCollisionMode::None};
    auto found = FindPlantExportTargets(settings_.service, request, targets_);
    if (auto assigned = item_.meshPath.TryAssign(targets_.mesh.path.View()); !assigned) {
        return assigned;
    }

    if (!found) {
        return StopAt("cannot look for the assets at", targets_.mesh.path.View(), found.Error(),
                      &targets_.diagnostic);
    }

    item_.mesh = targets_.mesh.existing;
    item_.issue = targets_.issue;
    if (targets_.issue != PlantExportIssue::None) {
        return targets_.diagnostic.code != AssetDiagnosticCode::None
                   ? Stop("{}: {} ({})", targets_.issuePath,
                          PlantExportIssueMessage(targets_.issue),
                          AssetDiagnosticName(targets_.diagnostic.code))
                   : Stop("{}: {}", targets_.issuePath, PlantExportIssueMessage(targets_.issue));
    }

    if (targets_.isSkipped) {
        item_.state = PlantExportState::Skipped;
    }

    return Result<void>::Success();
}

Result<void> PlantNodeExport::Compute() noexcept {
    PlantGraphPlan plan(allocator_);
    Array<PlantGraphProblem> problems(allocator_);
    const Guid targets[] = {settings_.node.node};
    auto step = plan.Build(settings_.nodes, packages_.Registry(), packages_.Access(),
                           settings_.document, targets, problems, &meshes_, &surfaces_);
    PlantGraphRunner::Output output(allocator_);
    if (step) {
        step = settings_.runner.Run(plan, settings_.options.cancel, output,
                                    settings_.options.scheduler);
        for (const PlantGraphProblem& problem : output.problems) {
            if (auto added = problems.TryPushBack(problem); !added) {
                return added;
            }
        }
    }

    if (!step && StopsRun(step.Error())) {
        return step;
    }

    for (const PlantGraphProblem& problem : problems) {
        if (problem.IsWarning()) {
            if (auto warned =
                    Warn("node {}: {}", problem.node, PlantGraphProblemMessage(problem.kind));
                !warned) {
                return warned;
            }
        } else if (!step && item_.problem.IsEmpty()) {
            auto stopped =
                Stop("node {}: {}", problem.node, PlantGraphProblemMessage(problem.kind));
            if (StopsRun(stopped.Error())) {
                return stopped;
            }
        }
    }

    if (!step) {
        return step;
    }

    value_ = output.values[0];
    return Result<void>::Success();
}

Result<void> PlantNodeExport::ReadLeaves() noexcept {
    const PlantFoliage* const foliage = value_.Foliage();
    const PlantExportSettings& node = settings_.node.settings;
    if (foliage == nullptr || !node.exportFoliage) {
        return Result<void>::Success();
    }

    Array<bool> isUsed(allocator_);
    if (auto sized = isUsed.TryResize(foliage->meshes.Size()); !sized) {
        return sized;
    }

    for (const PlantLeaf& leaf : foliage->leaves) {
        isUsed[leaf.mesh] = isUsed[leaf.mesh] || leaf.scale > PlantExportDraft::MinLeafScale;
    }

    const PlantPackageMeshes::LeafOptions options{.expands = !node.createAssembly,
                                                  .target = targets_.mesh.existing};
    for (usize index = 0; index < foliage->meshes.Size(); ++index) {
        const SoftObjectRef<StaticMesh>& reference = foliage->meshes[index];
        PlantLeafMesh leaf(allocator_);
        ObjectHandle object{};
        if (isUsed[index]) {
            auto read = meshes_.ReadLeaf(reference, options, leaf, item_.leafIssue);
            if (!read) {
                return Result<void>::Failure(read.Error());
            }

            if (item_.leafIssue != PlantLeafIssue::None) {
                auto entry = settings_.service.Index().FindById(reference.asset);
                return entry ? Stop("leaf mesh {}: {}", entry.Value()->path,
                                    PlantLeafIssueMessage(item_.leafIssue))
                             : Stop("leaf mesh {}: {}", reference.asset,
                                    PlantLeafIssueMessage(item_.leafIssue));
            }

            object = read.Value();
        }

        auto step = leaves_.TryPushBack(Move(leaf));
        if (step) {
            step = leafObjects_.TryPushBack(object);
        }

        if (step) {
            step = leafAssets_.TryPushBack(reference.asset);
        }

        if (!step) {
            return step;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantNodeExport::MakeDraft() noexcept {
    const bool hasLeaves = !leaves_.IsEmpty();
    PlantDraftProblem problem;
    auto made = BuildPlantExportDraft(settings_.node.settings,
                                      {.body = value_.Body(),
                                       .tree = value_.BodyTree(),
                                       .foliage = hasLeaves ? value_.Foliage() : nullptr,
                                       .bones = value_.Bones(),
                                       .leafMeshes = leaves_.View()},
                                      settings_.options.scheduler, draft_, problem,
                                      settings_.options.cancel);
    item_.fault = problem.fault;
    if (!made) {
        if (problem.fault == PlantExportFault::None) {
            return made;
        }

        if (problem.fault == PlantExportFault::EmptyLeafMesh) {
            return Stop("leaf mesh {}: {}", leaves_[problem.count].name,
                        PlantExportFaultMessage(problem.fault));
        }

        return problem.limit > 0 ? Stop("{} ({} of {})", PlantExportFaultMessage(problem.fault),
                                        problem.count, problem.limit)
                                 : Stop("{}", PlantExportFaultMessage(problem.fault));
    }

    // 조립 메시면 잎의 내용은 이름과 슬롯뿐이고, 펼쳤으면 이미 옮겼다.
    item_.triangles = draft_.mesh.Count(MeshElement::Triangle);
    item_.bones = draft_.bones.Size();
    item_.attachments = draft_.attachments.Size();
    item_.capsules = draft_.capsules.Size();
    item_.bodies = draft_.bodyCount;
    fingerprint_ = FingerprintPlantExport(settings_.node.settings, draft_, leafAssets_.View());
    return Result<void>::Success();
}

bool PlantNodeExport::IsUnchanged() const noexcept {
    const PlantExportRecord* const record = OwnRecord();
    if (record == nullptr || record->fingerprint != fingerprint_) {
        return false;
    }

    const AssetIndex& index = settings_.service.Index();
    const bool needsPhysics = IsSkeletal() && record->collision != ContentHash{};
    return (!IsSkeletal() || static_cast<bool>(index.FindById(record->skeleton.asset))) &&
           (!needsPhysics || static_cast<bool>(index.FindById(record->physics.asset)));
}

Result<void> PlantNodeExport::WarnMovedMesh() noexcept {
    const PlantExportRecord* const record = settings_.record;
    if (record == nullptr || record->mesh.asset.IsNull() || OwnRecord() != nullptr ||
        settings_.node.settings.existingAsset == PlantExportPolicy::Append) {
        return Result<void>::Success();
    }

    auto entry = settings_.service.Index().FindById(record->mesh.asset);
    return entry ? Warn("the mesh that was exported before is at {} and is not changed",
                        entry.Value()->path)
                 : Result<void>::Success();
}

Result<void> PlantNodeExport::CheckMaterials() noexcept {
    for (const PlantExportSlot& slot : draft_.slots) {
        if (slot.material.asset.IsNull()) {
            continue;
        }

        AssetDiagnostic diagnostic;
        if (auto opened = packages_.Open(slot.material.asset, nullptr, &diagnostic); !opened) {
            return StopAt("cannot open the material of slot", slot.name.View(), opened.Error(),
                          &diagnostic);
        }
    }

    return WarnMaskedLeaves();
}

Result<void> PlantNodeExport::WarnMaskedLeaves() noexcept {
    if (settings_.node.settings.shapePreservation != VirtualGeometryShapePreservation::Voxelize) {
        return Result<void>::Success();
    }

    for (const PlantLeafMesh& leaf : leaves_) {
        for (const PlantLeafSlot& slot : leaf.slots) {
            const EditorPackageInfo* const info = packages_.Find(slot.material.asset);
            if (slot.material.asset.IsNull() || info == nullptr) {
                continue;
            }

            auto material = packages_.Registry().FindChild(packages_.Access(), info->package, "");
            if (!material) {
                continue;
            }

            auto sides = ResolveMaterialSurfaceSides(packages_.Registry(), packages_.Access(),
                                                     material.Value());
            if (sides && sides.Value().blendMode == BlendMode::Masked) {
                if (auto warned = Warn("leaf mesh {} has a masked material; far away its voxels "
                                       "ignore the mask",
                                       leaf.name);
                    !warned) {
                    return warned;
                }

                break;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PlantNodeExport::OpenOutput(const PlantExportTarget& target, TypeId type,
                                         Output& out) noexcept {
    AssetDiagnostic diagnostic;
    ObjectHandle package{};
    if (target.existing.IsNull()) {
        auto path = packages_.Layout().ParsePath(target.path.View());
        if (!path) {
            return StopAt("cannot create", target.path.View(), path.Error());
        }

        auto made = packages_.Create(path.Value(), type, {}, &diagnostic);
        if (!made) {
            return StopAt("cannot create", target.path.View(), made.Error(), &diagnostic);
        }

        package = made.Value();
        out.isNew = true;
    } else {
        auto opened = packages_.Open(target.existing, nullptr, &diagnostic);
        if (!opened) {
            return StopAt("cannot open", target.path.View(), opened.Error(), &diagnostic);
        }

        package = opened.Value();
    }

    auto asset = packages_.Registry().FindChild(packages_.Access(), package, "");
    if (!asset) {
        return StopAt("cannot open", target.path.View(), asset.Error());
    }

    out.id = packages_.FindByPackage(package)->id;
    out.asset = asset.Value();
    return Result<void>::Success();
}

Result<void> PlantNodeExport::FillOutputs() noexcept {
    ObjectRegistry& registry = packages_.Registry();
    PlantExportContext context(packages_, allocator_);
    if (auto added = context.AddOutput(mesh_.id,
                                       IsSkeletal() ? GeneratedType<SkeletalMesh>::Id()
                                                    : GeneratedType<StaticMesh>::Id(),
                                       mesh_.isNew);
        !added) {
        return Result<void>::Failure(added.Error());
    }

    if (IsSkeletal()) {
        auto added =
            context.AddOutput(skeleton_.id, GeneratedType<Skeleton>::Id(), skeleton_.isNew);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        auto written = EditPlantAsset<Skeleton>(
            registry, packages_.Access(), skeleton_.asset, [&](Skeleton& skeleton) noexcept {
                return WritePlantSkeleton(draft_.bones.View(), targets_.skeleton.path.View(),
                                          *registry.Names(), skeleton);
            });
        if (!written) {
            return StopAt("cannot write", targets_.skeleton.path.View(), written.Error());
        }
    }

    if (!physics_.id.IsNull()) {
        if (auto written = WritePlantPhysics(draft_, targets_.physics.path.View(), registry,
                                             packages_.Access(), physics_.asset);
            !written) {
            return StopAt("cannot write", targets_.physics.path.View(), written.Error());
        }
    }

    const PlantMeshWrite write{.settings = settings_.node.settings,
                               .draft = draft_,
                               .path = targets_.mesh.path.View(),
                               .record = OwnRecord(),
                               .leafMeshes = leafObjects_.View(),
                               .skeleton = skeleton_.id,
                               .physics = physics_.asset,
                               .replacesCollision = replacesCollision_};
    if (auto written = WritePlantMesh(context, packages_, mesh_.asset, write); !written) {
        return StopAt("cannot write", targets_.mesh.path.View(), written.Error(),
                      &context.Failure());
    }

    for (const EditorWarning& warning : context.Warnings()) {
        if (auto warned =
                Warn("{}: {}", targets_.mesh.path, AssetDiagnosticName(warning.diagnostic.code));
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantNodeExport::ReadCollision() noexcept {
    ObjectRegistry& registry = packages_.Registry();
    if (!IsSkeletal()) {
        return ReadPlantAsset<StaticMesh>(registry, packages_.Access(), mesh_.asset,
                                          [this](const StaticMesh& mesh) noexcept {
                                              collision_ = HashPlantCollision(mesh.simpleCollision);
                                              return Result<void>::Success();
                                          });
    }

    if (physics_.id.IsNull()) {
        return Result<void>::Success();
    }

    return ReadPlantAsset<PhysicsAsset>(
        registry, packages_.Access(), physics_.asset, [&](const PhysicsAsset& physics) noexcept {
            auto hash = HashPlantCollision(physics, *registry.Names());
            collision_ = hash ? hash.Value() : ContentHash{};
            return hash ? Result<void>::Success() : Result<void>::Failure(hash.Error());
        });
}

Result<void> PlantNodeExport::Write() noexcept {
    Array<AssetId> before(allocator_);
    if (auto listed = packages_.CollectOpen(before); !listed) {
        return listed;
    }

    if (auto opened = OpenOutput(targets_.mesh,
                                 IsSkeletal() ? GeneratedType<SkeletalMesh>::Id()
                                              : GeneratedType<StaticMesh>::Id(),
                                 mesh_);
        !opened) {
        return opened;
    }

    ObjectHandle oldPhysics{};
    if (!mesh_.isNew) {
        if (IsSkeletal() && !targets_.physics.existing.IsNull()) {
            Output existing;
            if (auto opened =
                    OpenOutput(targets_.physics, GeneratedType<PhysicsAsset>::Id(), existing);
                !opened) {
                return opened;
            }

            oldPhysics = existing.asset;
        } else if (const PlantExportRecord* const record = OwnRecord();
                   IsSkeletal() && record != nullptr && !record->physics.asset.IsNull()) {
            // 충돌을 끈 노드는 물리 에셋의 자리를 찾지 않는다.
            if (const EditorPackageInfo* const info = packages_.Find(record->physics.asset);
                info != nullptr) {
                auto asset = packages_.Registry().FindChild(packages_.Access(), info->package, "");
                oldPhysics = asset ? asset.Value() : ObjectHandle{};
            }
        }

        auto untouched = IsPlantCollisionUntouched(packages_.Registry(), packages_.Access(),
                                                   mesh_.asset, oldPhysics, OwnRecord());
        if (!untouched) {
            return Result<void>::Failure(untouched.Error());
        }

        replacesCollision_ = untouched.Value();
        if (!replacesCollision_) {
            if (auto warned =
                    Warn("the collision of {} is not what this graph exported last, so it is kept",
                         targets_.mesh.path);
                !warned) {
                return warned;
            }
        }
    }

    if (IsSkeletal()) {
        if (auto opened = OpenOutput(targets_.skeleton, GeneratedType<Skeleton>::Id(), skeleton_);
            !opened) {
            return opened;
        }

        if (replacesCollision_ && draft_.bodyCount > 0) {
            if (auto opened =
                    OpenOutput(targets_.physics, GeneratedType<PhysicsAsset>::Id(), physics_);
                !opened) {
                return opened;
            }
        }
    }

    Output* const outputs[] = {&skeleton_, &physics_, &mesh_};
    const PlantExportTarget* const places[] = {&targets_.skeleton, &targets_.physics,
                                               &targets_.mesh};
    auto step = FillOutputs();
    for (usize index = 0; step && index < 3; ++index) {
        const Output& output = *outputs[index];
        if (output.id.IsNull()) {
            continue;
        }

        step = packages_.MarkDirty(output.id);
        // 저장하면 참조를 잃는다. 하나도 쓰기 전에 본다.
        if (step && packages_.FirstUnresolved(*packages_.Find(output.id)) != nullptr) {
            step = Stop("{} refers to an asset that is missing; fix the reference first",
                        places[index]->path);
        }
    }

    if (step) {
        step = ReadCollision();
    }

    if (!step) {
        // 열려 있던 것은 닫을 때 버려지지 않는다.
        for (const AssetId open : before) {
            for (usize index = 0; index < 3; ++index) {
                if (!StopsRun(step.Error()) && open == outputs[index]->id) {
                    if (auto warned = Warn("{} is open and was changed in part; discard its edits "
                                           "before exporting again",
                                           places[index]->path);
                        !warned) {
                        return warned;
                    }
                }
            }
        }

        return step;
    }

    for (usize index = 0; step && index < 3; ++index) {
        step = outputs[index]->id.IsNull() ? Result<void>::Success()
                                           : Save(*outputs[index], *places[index]);
    }

    auto recorded = step ? MakeRecord() : MakeBrokenRecord();
    return recorded ? Move(step) : Move(recorded);
}

Result<void> PlantNodeExport::Save(Output& output, const PlantExportTarget& target) noexcept {
    AssetDiagnostic diagnostic;
    if (auto saved =
            packages_.Save(output.id, *settings_.lock, EditorSaveOptions{}, nullptr, &diagnostic);
        !saved) {
        return StopAt("cannot save", target.path.View(), saved.Error(), &diagnostic);
    }

    output.isSaved = true;
    return Result<void>::Success();
}

Result<void> PlantNodeExport::MakeRecord() noexcept {
    const PlantExportRecord* const before = OwnRecord();
    next_.node = settings_.node.node;
    next_.fingerprint = fingerprint_;
    // 사람이 고친 충돌은 기록과 계속 달라야 다음에도 지킨다.
    next_.collision = replacesCollision_  ? collision_
                      : before != nullptr ? before->collision
                                          : ContentHash{};
    auto step = next_.mesh.TryAssign(mesh_.id, "");
    if (step && !skeleton_.id.IsNull()) {
        step = next_.skeleton.TryAssign(skeleton_.id, "");
    }

    // 떼어 낸 물리 에셋도 적어 두어야 충돌을 다시 켤 때 우리 것인 줄 안다.
    if (step && !physics_.id.IsNull()) {
        step = next_.physics.TryAssign(physics_.id, "");
    } else if (step && before != nullptr) {
        step = next_.physics.TryAssign(before->physics);
        if (step && replacesCollision_ && before->collision != ContentHash{} && IsSkeletal()) {
            auto entry = settings_.service.Index().FindById(before->physics.asset);
            if (entry) {
                step = Warn("{} is no longer used", entry.Value()->path);
            }
        }
    }

    for (const PlantExportSlot& slot : draft_.slots) {
        PlantExportedSlot made(allocator_);
        if (step) {
            step = made.name.TryAssign(slot.name.View());
        }

        if (step) {
            step = made.material.TryAssign(slot.material);
        }

        if (step) {
            step = next_.slots.TryPushBack(Move(made));
        }
    }

    hasRecord_ = static_cast<bool>(step);
    return step;
}

// 저장하다 멈췄다. 메시는 옛것 그대로이므로 슬롯은 옛 기록의 것이어야 하고, 먼저 저장한 것은
// 다음에 우리 것인 줄 알아야 한다.
Result<void> PlantNodeExport::MakeBrokenRecord() noexcept {
    if (!skeleton_.isSaved && !physics_.isSaved && OwnRecord() == nullptr) {
        return Result<void>::Success();
    }

    auto step = OwnRecord() != nullptr ? CopyPlantRecord(*OwnRecord(), next_)
                                       : next_.mesh.TryAssign(mesh_.id, "");
    next_.node = settings_.node.node;
    next_.fingerprint = ContentHash{};
    if (step && skeleton_.isSaved) {
        step = next_.skeleton.TryAssign(skeleton_.id, "");
    }

    if (step && physics_.isSaved) {
        next_.collision = collision_;
        step = next_.physics.TryAssign(physics_.id, "");
    }

    hasRecord_ = static_cast<bool>(step);
    return step;
}

} // namespace rocks::plant
