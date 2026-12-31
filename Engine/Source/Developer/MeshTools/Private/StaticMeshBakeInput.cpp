#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshBakeDisplacement.h>
#include <MeshTools/StaticMeshBakeInput.h>
#include <MeshTools/StaticMeshLodAdjustment.h>

#include "MeshCookCommon.h"
#include "MeshDisplacementInput.h"
#include "MeshSourceCopy.h"
#include "StaticMeshBakeInputData.h"
#include "StaticMeshLodInputs.h"

// 정적 메시 굽기 LOD의 입력(Docs/Design/Ignis 14.20.9절).
namespace rocks {

namespace {

namespace static_mesh_bake_input {

Result<void> ReadLod(const StaticMesh& mesh, const mesh_cook::LodInput& input,
                     Array<mesh_cook::StaticMeshBakeLodInput>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    mesh_cook::StaticMeshBakeLodInput lod(allocator);
    lod.input = input;
    if (input.reduceFrom == MeshNoIndex && !input.empty) {
        if (auto copied = mesh_cook::CopyMeshSource(mesh_cook::InputData(mesh, input), lod.source);
            !copied) {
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

// 미는 메시면 높이 그림을 옮긴다. 밀지 않으면 displacement를 보지 않는다.
Result<void> CopyDisplacement(const StaticMesh& mesh,
                              const StaticMeshBakeDisplacement* displacement,
                              mesh_cook::StaticMeshBakeDisplacementData& out) noexcept {
    if (!mesh.assembly.IsEmpty() || !mesh_cook::MayDisplace(mesh)) {
        return Result<void>::Success();
    }

    if (displacement == nullptr || displacement->IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.settings = displacement->Data()->settings;
    return out.sources.TryAppend(displacement->Data()->sources.View());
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
                                     StaticMeshBakeInput& out,
                                     const StaticMeshBakeDisplacement* displacement) noexcept {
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
    if (auto copied = mesh_cook::CopySlotNames(mesh, names, data.slotNames); !copied) {
        return copied;
    }

    if (auto copied =
            static_mesh_bake_input::CopyDisplacement(mesh, displacement, data.displacement);
        !copied) {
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
