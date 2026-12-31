#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/Math/Float16.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/StaticMeshBakeLods.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Object/ObjectRegistry.h>

#include "MeshCookCommon.h"
#include "StaticMeshCookReference.h"
#include "StaticMeshLodBuild.h"
#include "StaticMeshLodInputs.h"

// 정적 메시 굽기 LOD 빌드(Docs/Design/Ignis 14.8.4절).
namespace rocks {

namespace {

namespace static_mesh_bake_lods {

// float → half → float 반올림이다(쿠킹 UV half 저장과 같은 값).
float ThroughHalf(float value) noexcept {
    return Float16::FromFloat(value).ToFloat();
}

void RoundTexCoordsToHalf(StaticMeshBuildResult& built) noexcept {
    for (Vec2& uv : built.texCoords) {
        uv.x = ThroughHalf(uv.x);
        uv.y = ThroughHalf(uv.y);
    }
}

// 원본 읽기만 다른 두 겹지정의 몸이다. bulk는 MeshSource::Load가 받는 원본(Package 또는
// PackageBulkSource)이다.
template <class Bulk>
Result<void> Build(const StaticMesh& mesh, Bulk& bulk, NamePool& names,
                   const StaticMeshLodAdjustment& adjustment, Array<StaticMeshBuildResult>& out,
                   MeshDiagnostic* failure, uint32* failedLod) noexcept {
    Allocator& allocator = out.GetAllocator();
    Array<mesh_cook::LodInput> inputs(allocator);
    if (auto selected = mesh_cook::SelectLodInputs(mesh, Name(), adjustment, inputs, nullptr);
        !selected) {
        return selected;
    }

    if (inputs.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<NameLease> slotLeases(allocator);
    Array<StringView> slots(allocator);
    if (auto acquired = mesh_cook::AcquireSlotNames(names, mesh.materialSlots, slotLeases, slots);
        !acquired) {
        return acquired;
    }

    Array<StaticMeshBuildResult> results(allocator);
    if (auto reserved = results.TryReserve(inputs.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < inputs.Size(); ++index) {
        const mesh_cook::LodInput& input = inputs[index];
        const auto fail = [&](Result<void> result) noexcept {
            if (failedLod != nullptr) {
                *failedLod = static_cast<uint32>(index);
            }

            return result;
        };

        MeshSource source(allocator);
        // 앞 LOD를 줄이는 LOD는 원본을 읽지 않는다.
        if (input.reduceFrom == MeshNoIndex && !input.empty) {
            if (auto loaded = source.Load(mesh_cook::InputData(mesh, input), bulk, names, failure);
                !loaded) {
                return fail(Move(loaded));
            }
        }

        Array<MeshBuildSectionInfo> build(allocator);
        Array<MeshSectionInfo> pack(allocator);
        if (auto chosen =
                mesh_cook::ChooseSections(mesh.sectionInfo.View(), input.sectionLod,
                                          mesh_cook::InputGroupCount(mesh, input), build, pack);
            !chosen) {
            return fail(Move(chosen));
        }

        mesh_cook::LodBuildArgs buildArgs;
        buildArgs.input = &input;
        buildArgs.source = &source;
        buildArgs.base = input.reduceFrom != MeshNoIndex ? &results[input.reduceFrom] : nullptr;
        buildArgs.slotNames = slots.View();
        buildArgs.sectionInfo = build.View();
        buildArgs.scratch = &allocator;
        StaticMeshBuildResult built(allocator);
        if (auto done = mesh_cook::BuildLodInput(buildArgs, built, failure); !done) {
            return fail(Move(done));
        }

        (void)results.TryPushBack(Move(built));
    }

    // 뒤 LOD는 반올림하지 않은 결과를 줄여야 쿠킹과 같다. 그래서 다 만든 뒤에 반올림한다.
    for (usize index = 0; index < inputs.Size(); ++index) {
        if (!inputs[index].build.useFullPrecisionUVs) {
            RoundTexCoordsToHalf(results[index]);
        }
    }

    out = Move(results);
    return Result<void>::Success();
}

} // namespace static_mesh_bake_lods

} // namespace

Result<void> BuildStaticMeshBakeLods(const StaticMesh& mesh, const Package& package,
                                     NamePool& names, const StaticMeshLodAdjustment& adjustment,
                                     Array<StaticMeshBuildResult>& out, MeshDiagnostic* failure,
                                     uint32* failedLod) noexcept {
    return static_mesh_bake_lods::Build(mesh, package, names, adjustment, out, failure, failedLod);
}

Result<void> BuildStaticMeshBakeLods(const StaticMesh& mesh, PackageBulkSource& bulk,
                                     NamePool& names, const StaticMeshLodAdjustment& adjustment,
                                     Array<StaticMeshBuildResult>& out, MeshDiagnostic* failure,
                                     uint32* failedLod) noexcept {
    return static_mesh_bake_lods::Build(mesh, bulk, names, adjustment, out, failure, failedLod);
}

Result<void> BuildStaticMeshBakeOccluder(CookContext& context, ObjectHandle mesh,
                                         StaticMeshBuildResult& out) noexcept {
    NamePool* names = context.registry->Names();
    if (names == nullptr || mesh.IsNull()) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    mesh_cook::ReferencedMeshInput target;
    if (auto resolved =
            mesh_cook::ResolveReferencedMesh(context, *names, Name(), ObjectHandle{}, mesh,
                                             mesh_cook::ReferencedMeshLod::First, target);
        !resolved) {
        return resolved;
    }

    StaticMeshBuildResult built(out.positions.GetAllocator());
    Array<MeshSectionInfo> sections(*context.allocator);
    if (auto done = mesh_cook::BuildReferencedLod(context, *names, target, built, sections);
        !done) {
        return done;
    }

    if (!target.chain[target.chainCount - 1].build.useFullPrecisionUVs) {
        static_mesh_bake_lods::RoundTexCoordsToHalf(built);
    }

    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
