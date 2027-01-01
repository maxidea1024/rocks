// 내보낼 나무를 메시 에셋에 쓴다(Docs/Design/Foliage 19.4–19.6절).
#include "PlantMeshAssetWriter.h"

#include "PlantGraphExportLog.h"
#include "PlantPhysicsWriter.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/MeshSectionEditing.h>
#include <MeshTools/SkeletalMeshImport.h>
#include <MeshTools/StaticMeshImport.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PlantGraphTools/Export/PlantSlotKeeping.h>

namespace rocks::plant {

namespace {

// 읽는 동안만 쓰는 것이라 body 안에서 에셋을 열지 않는다.
template <class T, class Body>
Result<void> ReadPlantAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle object, Body&& body) noexcept {
    auto borrowed = registry.Resolve<T>(access, object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? body(*value.Value()) : Result<void>::Failure(value.Error());
}

template <class T, class Body>
Result<void> EditPlantAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle object, Body&& body) noexcept {
    auto borrowed = registry.ResolveForWrite<T>(access, object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? body(*value.Value()) : Result<void>::Failure(value.Error());
}

bool AreSameNames(Span<const StringView> left, Span<const StringView> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 메시에 있던 슬롯의 이름과 머티리얼이다.
struct OldSlots {
    explicit OldSlots(Allocator& allocator) noexcept : names(allocator), materials(allocator) {
    }

    Array<NameLease> names;
    Array<AssetId> materials;
};

class MeshWriter {
public:
    MeshWriter(PlantExportContext& context, EditorPackageSet& packages, ObjectHandle mesh,
               const PlantMeshWrite& write) noexcept
        : context_(context), packages_(packages), registry_(packages.Registry()),
          access_(packages.Access()), allocator_(registry_.ObjectAllocator()), mesh_(mesh),
          write_(write), old_(allocator_), materials_(allocator_), slots_(allocator_),
          collision_(allocator_) {
    }

    Result<void> Run() noexcept {
        return write_.settings.meshType == PlantExportMeshType::Skeletal ? RunAs<SkeletalMesh>()
                                                                         : RunAs<StaticMesh>();
    }

private:
    template <class T>
    Result<void> RunAs() noexcept {
        if (context_.IsExistingOutput(mesh_)) {
            if (auto read = ReadPlantAsset<T>(
                    registry_, access_, mesh_,
                    [this](const T& mesh) noexcept { return ReadSlots(mesh.materialSlots); });
                !read) {
                return read;
            }

            if (auto cleared = ClearStaleSections<T>(); !cleared) {
                return cleared;
            }
        }

        if (auto chosen = ChooseMaterials(); !chosen) {
            return chosen;
        }

        if (auto imported = Import(static_cast<T*>(nullptr)); !imported) {
            return imported;
        }

        // 머티리얼을 여는 일은 메시를 빌리기 전에 한다.
        Array<ObjectHandle> materials(allocator_);
        for (const AssetId material : materials_) {
            auto opened = material.IsNull() ? Result<ObjectHandle>::Success({})
                                            : context_.OpenAsset(material);
            if (!opened) {
                return Result<void>::Failure(opened.Error());
            }

            if (auto added = materials.TryPushBack(opened.Value()); !added) {
                return added;
            }
        }

        return EditPlantAsset<T>(registry_, access_, mesh_,
                                 [&](T& mesh) noexcept { return Finish(mesh, materials.View()); });
    }

    Result<void> ReadSlots(const StructRefArray<MeshMaterialSlot>& slots) noexcept {
        for (usize index = 0; index < slots.Size(); ++index) {
            auto name = registry_.Names()->Acquire(slots[index].importedSlotName);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            AssetId material{};
            if (const ObjectHandle handle = slots[index].material.Handle(); !handle.IsNull()) {
                auto outermost = registry_.GetOutermost(access_, handle);
                if (!outermost) {
                    return Result<void>::Failure(outermost.Error());
                }

                const EditorPackageInfo* const info = packages_.FindByPackage(outermost.Value());
                material = info != nullptr ? info->id : AssetId{};
            }

            if (auto added = old_.names.TryPushBack(Move(name.Value())); !added) {
                return added;
            }

            if (auto added = old_.materials.TryPushBack(material); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 섹션의 설정은 번호로 이어진다. 섹션이 쓰는 슬롯이 달라졌으면 엉뚱한 부분의 것이 되므로
    // 임포트가 물려받기 전에 지운다.
    template <class T>
    Result<void> ClearStaleSections() noexcept {
        MeshSource before(allocator_);
        bool hasInfo = false;
        if (auto read = ReadPlantAsset<T>(registry_, access_, mesh_,
                                          [&](const T& mesh) noexcept {
                                              for (const MeshSectionInfoEntry& entry :
                                                   mesh.sectionInfo) {
                                                  hasInfo = hasInfo || entry.lod == 0;
                                              }

                                              return hasInfo && !mesh.sourceLods.IsEmpty()
                                                         ? LoadSource(mesh, before)
                                                         : Result<void>::Success();
                                          });
            !read || !hasInfo) {
            return read;
        }

        Array<StringView> oldNames(allocator_);
        Array<StringView> newNames(allocator_);
        if (auto read = ReadGroupSlotNames(before, oldNames); !read) {
            return read;
        }

        if (auto read = ReadGroupSlotNames(write_.draft.mesh, newNames); !read) {
            return read;
        }

        if (AreSameNames(oldNames.View(), newNames.View())) {
            return Result<void>::Success();
        }

        Log::Warning(LogPlantExport,
                     "{Path}: the sections of the plant changed, so their settings were cleared",
                     write_.path);
        return EditPlantAsset<T>(registry_, access_, mesh_, [](T& mesh) noexcept {
            for (usize index = mesh.sectionInfo.Size(); index > 0; --index) {
                if (mesh.sectionInfo[index - 1].lod != 0) {
                    continue;
                }

                if (auto removed = mesh.sectionInfo.TryRemoveAt(index - 1); !removed) {
                    return removed;
                }
            }

            return Result<void>::Success();
        });
    }

    template <class T>
    Result<void> LoadSource(const T& mesh, MeshSource& out) noexcept {
        const MeshSourceData* const data = SectionSourceOf(mesh, 0);
        if (data == nullptr) {
            return Result<void>::Success();
        }

        auto bulk = context_.OutputBulk(mesh_);
        return bulk ? out.Load(*data, *bulk.Value(), *registry_.Names())
                    : Result<void>::Failure(bulk.Error());
    }

    Result<void> ChooseMaterials() noexcept {
        Array<PlantMeshSlot> before(allocator_);
        for (usize index = 0; index < old_.names.Size(); ++index) {
            const PlantMeshSlot slot{.name = old_.names[index].View(),
                                     .material = old_.materials[index]};
            if (auto added = before.TryPushBack(slot); !added) {
                return added;
            }
        }

        if (auto kept = KeepPlantSlotMaterials(write_.draft.slots.View(), before.View(),
                                               write_.record, materials_);
            !kept) {
            return kept;
        }

        for (usize index = 0; index < materials_.Size(); ++index) {
            const StringView name = write_.draft.slots[index].name.View();
            StaticMeshImportSlot slot;
            slot.slotName = name;
            slot.importedSlotName = name;
            slot.material = materials_[index];
            if (auto added = slots_.TryPushBack(slot); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    template <class Build>
    static void SetBuild(Build& build) noexcept {
        build.recomputeNormals = false;
        build.recomputeTangents = true;
        build.generateLightmapUVs = false;
        build.buildScale = Vec3d::One();
    }

    void SetPolyte(VirtualGeometrySettings& polyte) const noexcept {
        polyte.enabled = true;
        polyte.shapePreservation = write_.settings.shapePreservation;
    }

    Result<void> Import(StaticMesh*) noexcept {
        StaticMeshImportLod lod;
        lod.source = &write_.draft.mesh;
        SetBuild(lod.build);
        StaticMeshImportSpec spec;
        spec.lods = {&lod, 1};
        spec.slots = slots_.View();
        SetPolyte(spec.virtualGeometry);
        if (write_.replacesCollision) {
            if (auto built = AddPlantCapsules(write_.draft, PlantExportBone::None, collision_);
                !built) {
                return built;
            }

            spec.collision = &collision_;
        }

        return ImportStaticMesh(context_, mesh_, spec);
    }

    Result<void> Import(SkeletalMesh*) noexcept {
        Array<SkeletonImportBone> bones(allocator_);
        for (const PlantExportBone& bone : write_.draft.bones) {
            const SkeletonImportBone made{.name = bone.name.View(),
                                          .parentIndex = bone.parent == PlantExportBone::None
                                                             ? NoParentBone
                                                             : static_cast<int32>(bone.parent),
                                          .referencePose = bone.pose};
            if (auto added = bones.TryPushBack(made); !added) {
                return added;
            }
        }

        SkeletalMeshImportLod lod;
        lod.source = &write_.draft.mesh;
        SetBuild(lod.build);
        SkeletalMeshImportSpec spec;
        spec.lods = {&lod, 1};
        spec.bones = bones.View();
        spec.slots = slots_.View();
        spec.skeleton = write_.skeleton;
        SetPolyte(spec.virtualGeometry);
        return ImportSkeletalMesh(context_, mesh_, spec);
    }

    Result<void> Finish(StaticMesh& mesh, Span<const ObjectHandle> materials) noexcept {
        return FinishShared(mesh, materials);
    }

    Result<void> Finish(SkeletalMesh& mesh, Span<const ObjectHandle> materials) noexcept {
        // 임포트는 다시 쓸 때 물리 에셋의 참조를 바꾸지 않는다.
        if (write_.replacesCollision) {
            if (auto linked =
                    registry_.SetReference(access_, mesh_, mesh.physicsAsset, write_.physics);
                !linked) {
                return linked;
            }
        }

        return FinishShared(mesh, materials);
    }

    template <class T>
    Result<void> FinishShared(T& mesh, Span<const ObjectHandle> materials) noexcept {
        // 임포트가 사람의 설정으로 지킨 것 가운데 내보내기가 늘 정하는 것이다.
        SetBuild(mesh.sourceLods[0].build);
        SetPolyte(mesh.virtualGeometry);
        for (usize index = 0; index < materials.Size(); ++index) {
            if (auto set = registry_.SetElementReference(access_, mesh_, mesh.materialSlots, index,
                                                         mesh.materialSlots[index].material,
                                                         materials[index]);
                !set) {
                return set;
            }
        }

        return WriteAssembly(mesh.assembly);
    }

    Result<void> WriteAssembly(MeshAssembly& assembly) noexcept {
        assembly.attachments.Clear();
        if (auto cleared = registry_.ClearElements(access_, mesh_, assembly.parts); !cleared) {
            return cleared;
        }

        for (const PlantExportPart& part : write_.draft.parts) {
            auto added = registry_.AddElement(access_, mesh_, assembly.parts);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            MeshAssemblyPart& made = assembly.parts[added.Value()];
            for (const uint32 slot : part.slots) {
                if (auto mapped = made.materialSlots.TryPushBack(static_cast<int32>(slot));
                    !mapped) {
                    return mapped;
                }
            }

            if (auto set = registry_.SetElementReference(access_, mesh_, assembly.parts,
                                                         added.Value(), made.staticMesh,
                                                         write_.leafMeshes[part.leafMesh]);
                !set) {
                return set;
            }
        }

        return AddAttachments(assembly);
    }

    Result<void> AddAttachments(MeshAssembly& assembly) noexcept {
        Array<Name> bones(allocator_);
        for (const PlantExportBone& bone : write_.draft.bones) {
            auto name = registry_.Names()->TryIntern(bone.name.View());
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (auto added = bones.TryPushBack(name.Value()); !added) {
                return added;
            }
        }

        if (auto reserved = assembly.attachments.TryReserve(write_.draft.attachments.Size());
            !reserved) {
            return reserved;
        }

        for (const PlantExportAttachment& source : write_.draft.attachments) {
            MeshAssemblyAttachment made(allocator_);
            made.part = static_cast<int32>(source.part);
            made.transform = source.transform;
            if (source.bone != PlantExportBone::None) {
                MeshAssemblyBone bone;
                bone.name = bones[source.bone];
                if (auto added = made.bones.TryPushBack(bone); !added) {
                    return added;
                }
            }

            if (auto added = assembly.attachments.TryPushBack(Move(made)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    PlantExportContext& context_;
    EditorPackageSet& packages_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    Allocator& allocator_;
    ObjectHandle mesh_;
    const PlantMeshWrite& write_;
    OldSlots old_;
    // draft의 슬롯마다 적을 머티리얼이다.
    Array<AssetId> materials_;
    Array<StaticMeshImportSlot> slots_;
    SimpleCollision collision_;
};

} // namespace

Result<bool> IsPlantCollisionUntouched(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle mesh, ObjectHandle physics,
                                       const PlantExportRecord* record) noexcept {
    const ContentHash expected = record != nullptr ? record->collision : ContentHash{};
    auto type = registry.AcquireType(access, mesh);
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    bool isUntouched = false;
    if (type.Value().Id() == TypeIdOf<StaticMesh>()) {
        auto read =
            ReadPlantAsset<StaticMesh>(registry, access, mesh, [&](const StaticMesh& value) {
                isUntouched = HashPlantCollision(value.simpleCollision) == expected;
                return Result<void>::Success();
            });
        return read ? Result<bool>::Success(isUntouched) : Result<bool>::Failure(read.Error());
    }

    ObjectHandle linked{};
    auto read =
        ReadPlantAsset<SkeletalMesh>(registry, access, mesh, [&](const SkeletalMesh& value) {
            linked = value.physicsAsset.Handle();
            return Result<void>::Success();
        });
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    if (linked.IsNull()) {
        return Result<bool>::Success(expected == ContentHash{});
    }

    if (linked != physics) {
        return Result<bool>::Success(false);
    }

    read = ReadPlantAsset<PhysicsAsset>(registry, access, physics, [&](const PhysicsAsset& value) {
        auto hash = HashPlantCollision(value, *registry.Names());
        if (!hash) {
            return Result<void>::Failure(hash.Error());
        }

        isUntouched = hash.Value() == expected;
        return Result<void>::Success();
    });
    return read ? Result<bool>::Success(isUntouched) : Result<bool>::Failure(read.Error());
}

Result<void> WritePlantMesh(PlantExportContext& context, EditorPackageSet& packages,
                            ObjectHandle mesh, const PlantMeshWrite& write) noexcept {
    return MeshWriter(context, packages, mesh, write).Run();
}

} // namespace rocks::plant
