// 편집 패키지의 원본에서 식물 그래프의 메시를 빌드한다(Docs/Design/Foliage 19.7절).
#include "PlantAssetAccess.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/StaticMeshBakeInput.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <PlantGraphExport/PlantPackageMeshes.h>

namespace rocks::plant {

namespace {

// 쿠킹의 한도다(MeshAssemblyCollect).
constexpr usize MaxLeafNesting = 16;

Result<void> AddLeafSlot(StringView name, AssetId material, PlantLeafMesh& out) noexcept {
    PlantLeafSlot slot(out.slots.GetAllocator());
    if (auto assigned = slot.name.TryAssign(name); !assigned) {
        return assigned;
    }

    if (!material.IsNull()) {
        if (auto assigned = slot.material.TryAssign(material, ""); !assigned) {
            return assigned;
        }
    }

    return out.slots.TryPushBack(Move(slot));
}

} // namespace

Result<ObjectHandle> PlantPackageMeshes::Open(const SoftObjectRef<StaticMesh>& mesh) noexcept {
    auto package = packages_.Open(mesh.asset);
    if (!package) {
        return package;
    }

    auto object =
        packages_.Registry().FindChild(packages_.Access(), package.Value(), mesh.objectPath.View());
    if (!object) {
        return object;
    }

    auto type = packages_.Registry().AcquireType(packages_.Access(), object.Value());
    if (!type) {
        return Result<ObjectHandle>::Failure(type.Error());
    }

    return type.Value().Id() == GeneratedType<StaticMesh>::Id()
               ? Move(object)
               : Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
}

AssetId PlantPackageMeshes::IdOf(ObjectHandle object) const noexcept {
    if (object.IsNull()) {
        return {};
    }

    auto outermost = packages_.Registry().GetOutermost(packages_.Access(), object);
    const EditorPackageInfo* const info =
        outermost ? packages_.FindByPackage(outermost.Value()) : nullptr;
    return info != nullptr ? info->id : AssetId{};
}

Result<void> PlantPackageMeshes::BuildGeometry(ObjectHandle mesh, PlantLeafGeometry& out) noexcept {
    const EditorPackageInfo* const info = packages_.Find(IdOf(mesh));
    if (info == nullptr || info->store == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    PackageBulkSource& bulk = *info->store;
    NamePool& names = *packages_.Registry().Names();
    StaticMeshBakeInput input(allocator_);
    if (auto read = ReadPlantAsset<StaticMesh>(
            packages_.Registry(), packages_.Access(), mesh,
            [&](const StaticMesh& value) noexcept {
                return ReadStaticMeshBakeInput(value, names, StaticMeshLodAdjustment{}, input);
            });
        !read) {
        return read;
    }

    Array<StaticMeshBuildResult> lods(allocator_);
    StaticMeshBakeBuildOptions options;
    options.scheduler = scheduler_;
    options.scratch = &allocator_;
    if (auto built = BuildStaticMeshBakeLods(input, bulk, names, lods, options); !built) {
        return built;
    }

    StaticMeshBuildResult& lod = lods[0];
    for (const MeshBuildSection& section : lod.sections) {
        const PlantLeafSection made{.firstIndex = section.firstIndex,
                                    .indexCount = section.triangleCount * 3,
                                    .slot = section.materialIndex};
        if (auto added = out.sections.TryPushBack(made); !added) {
            return added;
        }
    }

    out.positions = Move(lod.positions);
    out.normals = Move(lod.normals);
    out.uvChannels = lod.texCoordChannels;
    out.uvs = Move(lod.texCoords);
    out.colors = Move(lod.colors);
    out.indices = Move(lod.indices);
    return Result<void>::Success();
}

Result<SharedPtr<const PlantSourceMesh>>
PlantPackageMeshes::Find(const SoftObjectRef<StaticMesh>& mesh) noexcept {
    using Out = Result<SharedPtr<const PlantSourceMesh>>;
    auto object = Open(mesh);
    if (!object) {
        return Out::Failure(object.Error());
    }

    const AssetId asset = mesh.asset;
    const uint64 generation = packages_.Find(asset)->generation;
    Entry* known = nullptr;
    for (Entry& entry : entries_) {
        known = entry.asset == asset ? &entry : known;
    }

    if (known != nullptr && known->generation == generation) {
        return Out::Success(known->mesh);
    }

    bool isAssembly = false;
    auto read = ReadPlantAsset<StaticMesh>(packages_.Registry(), packages_.Access(), object.Value(),
                                           [&](const StaticMesh& value) noexcept {
                                               isAssembly = !value.assembly.IsEmpty();
                                               return Result<void>::Success();
                                           });
    if (!read || isAssembly) {
        return Out::Failure(read ? ErrorCode::Unsupported : read.Error());
    }

    PlantLeafGeometry geometry(allocator_);
    if (auto built = BuildGeometry(object.Value(), geometry); !built) {
        // 미는 메시는 높이 그림 없이 읽을 수 없어 InvalidArgument다.
        return Out::Failure(built.Error() == ErrorCode::InvalidArgument ? ErrorCode::Unsupported
                                                                        : built.Error());
    }

    if (geometry.indices.Size() / 3 > PlantNodeTriangleLimit) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = SharedPtr<PlantSourceMesh>::TryMake(allocator_, allocator_);
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto filled = made.Value()->Fill(Move(geometry.positions), Move(geometry.indices));
        !filled) {
        return Out::Failure(filled.Error());
    }

    SharedPtr<const PlantSourceMesh> shared(Move(made.Value()));
    if (known != nullptr) {
        known->generation = generation;
        known->mesh = shared;
        return Out::Success(Move(shared));
    }

    auto added =
        entries_.TryPushBack(Entry{.asset = asset, .generation = generation, .mesh = shared});
    return added ? Out::Success(Move(shared)) : Out::Failure(added.Error());
}

Result<void> PlantPackageMeshes::ReadSlots(ObjectHandle mesh, PlantLeafMesh& out) noexcept {
    return ReadPlantAsset<StaticMesh>(
        packages_.Registry(), packages_.Access(), mesh,
        [&](const StaticMesh& value) noexcept -> Result<void> {
            for (usize index = 0; index < value.materialSlots.Size(); ++index) {
                const MeshMaterialSlot& slot = value.materialSlots[index];
                auto name = packages_.Registry().Names()->Acquire(slot.slotName);
                if (!name) {
                    return Result<void>::Failure(name.Error());
                }

                if (auto added =
                        AddLeafSlot(name.Value().View(), IdOf(slot.material.Handle()), out);
                    !added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
}

Result<uint32> PlantPackageMeshes::CountAttachments(ObjectHandle mesh, AssetId target,
                                                    Array<ObjectHandle>& stack,
                                                    PlantLeafIssue& issue) noexcept {
    using Out = Result<uint32>;
    if (!target.IsNull() && IdOf(mesh) == target) {
        issue = PlantLeafIssue::ContainsTarget;
        return Out::Success(0);
    }

    if (stack.Size() >= MaxLeafNesting) {
        issue = PlantLeafIssue::NestedTooDeeply;
        return Out::Success(0);
    }

    Array<ObjectHandle> parts(allocator_);
    Array<uint32> uses(allocator_);
    if (auto read = ReadPlantAsset<StaticMesh>(
            packages_.Registry(), packages_.Access(), mesh,
            [&](const StaticMesh& value) noexcept -> Result<void> {
                for (usize index = 0; index < value.assembly.parts.Size(); ++index) {
                    auto added = parts.TryPushBack(value.assembly.parts[index].staticMesh.Handle());
                    if (!added) {
                        return added;
                    }
                }

                if (auto sized = uses.TryResize(parts.Size()); !sized) {
                    return sized;
                }

                for (const MeshAssemblyAttachment& attachment : value.assembly.attachments) {
                    if (attachment.part >= 0 &&
                        static_cast<usize>(attachment.part) < parts.Size()) {
                        ++uses[attachment.part];
                    }
                }

                return Result<void>::Success();
            });
        !read) {
        return Out::Failure(read.Error());
    }

    if (auto pushed = stack.TryPushBack(mesh); !pushed) {
        return Out::Failure(pushed.Error());
    }

    // 쿠킹은 부품의 바탕도 붙임 하나로 센다.
    uint64 count = 1;
    for (usize index = 0; index < parts.Size(); ++index) {
        if (uses[index] == 0 || parts[index].IsNull()) {
            continue;
        }

        auto inner = CountAttachments(parts[index], target, stack, issue);
        if (!inner || issue != PlantLeafIssue::None) {
            return inner;
        }

        count += static_cast<uint64>(uses[index]) * inner.Value();
        // 겹겹이 곱해지면 넘칠 수 있다. 한도보다 큰 수면 어느 것이든 같다.
        count = math::Min<uint64>(count, NumericLimits<uint32>::Max());
    }

    (void)stack.TryPopBack();
    return Out::Success(static_cast<uint32>(count));
}

Result<ObjectHandle> PlantPackageMeshes::ReadLeaf(const SoftObjectRef<StaticMesh>& mesh,
                                                  const LeafOptions& options, PlantLeafMesh& out,
                                                  PlantLeafIssue& issue) noexcept {
    using Out = Result<ObjectHandle>;
    issue = PlantLeafIssue::None;
    const auto refuse = [&issue](ErrorCode error) noexcept {
        if (error == ErrorCode::OutOfMemory) {
            return Out::Failure(error);
        }

        issue = PlantLeafIssue::Unreadable;
        return Out::Success({});
    };
    auto object = Open(mesh);
    if (!object) {
        return refuse(object.Error());
    }

    // logicalPath는 아직 저장하지 않은 패키지에만 있다.
    const EditorPackageInfo& info = *packages_.Find(mesh.asset);
    auto path = info.unsaved
                    ? packages_.Layout().ParsePath(info.logicalPath.View())
                    : packages_.Layout().TryMakeLogicalPath(info.mount, info.fileName.View());
    if (!path) {
        return refuse(path.Error());
    }

    if (auto assigned = out.name.TryAssign(path.Value().Name()); !assigned) {
        return Out::Failure(assigned.Error());
    }

    if (auto read = ReadSlots(object.Value(), out); !read) {
        return refuse(read.Error());
    }

    Array<ObjectHandle> stack(allocator_);
    auto count = CountAttachments(object.Value(), options.target, stack, issue);
    if (!count) {
        return refuse(count.Error());
    }

    out.attachmentCount = count.Value();
    if (!options.expands || issue != PlantLeafIssue::None) {
        return object;
    }

    bool isDisplaced = false;
    if (auto read = ReadPlantAsset<StaticMesh>(
            packages_.Registry(), packages_.Access(), object.Value(),
            [&](const StaticMesh& value) noexcept {
                if (!value.assembly.IsEmpty()) {
                    issue = PlantLeafIssue::AssemblyCannotExpand;
                }

                isDisplaced = value.virtualGeometry.enabled && !value.displacementMaps.IsEmpty();
                return Result<void>::Success();
            });
        !read) {
        return refuse(read.Error());
    }

    if (issue != PlantLeafIssue::None) {
        return object;
    }

    if (auto built = BuildGeometry(object.Value(), out.geometry); !built) {
        if (isDisplaced && built.Error() == ErrorCode::InvalidArgument) {
            issue = PlantLeafIssue::DisplacedCannotExpand;
            return object;
        }

        return refuse(built.Error());
    }

    // 없는 슬롯을 가리키는 섹션은 머티리얼이 없는 것으로 그린다. 그런 슬롯 하나를 만들어 잇는다.
    const uint32 known = static_cast<uint32>(out.slots.Size());
    for (PlantLeafSection& section : out.geometry.sections) {
        if (section.slot < known) {
            continue;
        }

        if (out.slots.Size() == known) {
            if (auto added = AddLeafSlot("Default", {}, out); !added) {
                return Out::Failure(added.Error());
            }
        }

        section.slot = known;
    }

    return object;
}

} // namespace rocks::plant
