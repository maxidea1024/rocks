#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshBakeInput.h>
#include <MeshTools/StaticMeshLodAdjustment.h>

#include "MeshCookCommon.h"
#include "StaticMeshBakeInputData.h"
#include "StaticMeshLodInputs.h"

// 정적 메시 굽기 LOD의 입력(Docs/Design/Ignis 14.20.9절).
namespace rocks {

namespace {

namespace static_mesh_bake_input {

Result<void> CopySource(const MeshSourceData& source, MeshSourceData& out) noexcept {
    out.formatVersion = source.formatVersion;
    out.vertexCount = source.vertexCount;
    out.cornerCount = source.cornerCount;
    out.edgeCount = source.edgeCount;
    out.polygonCount = source.polygonCount;
    out.triangleCount = source.triangleCount;
    out.polygonGroupCount = source.polygonGroupCount;
    out.topology = source.topology;
    return out.attributes.TryAppend(source.attributes.View());
}

Result<void> CopySlotNames(const StaticMesh& mesh, NamePool& names, Array<String>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    Array<NameLease> leases(allocator);
    Array<StringView> views(allocator);
    if (auto acquired = mesh_cook::AcquireSlotNames(names, mesh.materialSlots, leases, views);
        !acquired) {
        return acquired;
    }

    for (const StringView view : views) {
        String name(allocator);
        if (auto copied = name.TryAppend(view); !copied) {
            return copied;
        }

        if (auto pushed = out.TryPushBack(Move(name)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadLod(const StaticMesh& mesh, const mesh_cook::LodInput& input,
                     Array<mesh_cook::StaticMeshBakeLodInput>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    mesh_cook::StaticMeshBakeLodInput lod(allocator);
    lod.input = input;
    if (input.reduceFrom == MeshNoIndex && !input.empty) {
        if (auto copied = CopySource(mesh_cook::InputData(mesh, input), lod.source); !copied) {
            return copied;
        }
    }

    Array<MeshSectionInfo> pack(allocator);
    if (auto chosen =
            mesh_cook::ChooseSections(mesh.sectionInfo.View(), input.sectionLod,
                                      mesh_cook::InputGroupCount(mesh, input), lod.sections, pack);
        !chosen) {
        return chosen;
    }

    return out.TryPushBack(Move(lod));
}

} // namespace static_mesh_bake_input

} // namespace

StaticMeshBakeInput::StaticMeshBakeInput(Allocator& allocator) noexcept : allocator_(&allocator) {
}

StaticMeshBakeInput::~StaticMeshBakeInput() = default;
StaticMeshBakeInput::StaticMeshBakeInput(StaticMeshBakeInput&& other) noexcept = default;
StaticMeshBakeInput& StaticMeshBakeInput::operator=(StaticMeshBakeInput&& other) noexcept = default;

Result<void> StaticMeshBakeInput::ListBulks(Array<BulkDataRef>& out) const noexcept {
    if (data_.Get() == nullptr) {
        return Result<void>::Success();
    }

    for (const mesh_cook::StaticMeshBakeLodInput& lod : data_->lods) {
        if (lod.input.reduceFrom != MeshNoIndex || lod.input.empty) {
            continue;
        }

        if (auto pushed = out.TryPushBack(lod.source.topology); !pushed) {
            return pushed;
        }

        for (const MeshAttributeRecord& record : lod.source.attributes) {
            if (auto pushed = out.TryPushBack(record.data); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ReadStaticMeshBakeInput(const StaticMesh& mesh, NamePool& names,
                                     const StaticMeshLodAdjustment& adjustment,
                                     StaticMeshBakeInput& out) noexcept {
    Allocator& allocator = *out.allocator_;
    Array<mesh_cook::LodInput> inputs(allocator);
    if (auto selected = mesh_cook::SelectLodInputs(mesh, Name(), adjustment, inputs, nullptr);
        !selected) {
        return selected;
    }

    if (inputs.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<mesh_cook::StaticMeshBakeInputData>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    mesh_cook::StaticMeshBakeInputData& data = *made.Value();
    if (auto copied = static_mesh_bake_input::CopySlotNames(mesh, names, data.slotNames); !copied) {
        return copied;
    }

    for (const mesh_cook::LodInput& input : inputs) {
        if (auto read = static_mesh_bake_input::ReadLod(mesh, input, data.lods); !read) {
            return read;
        }
    }

    out.data_ = Move(made.Value());
    return Result<void>::Success();
}

} // namespace rocks
