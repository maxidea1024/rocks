// Sparks가 부르는 절차 메시 함수다(Docs/Design/DynamicMesh 4.5절).
#include "ProceduralMeshLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshGeometry.h>
#include <ProceduralMesh/ProceduralMeshSlicing.h>
#include <ProceduralMesh/ProceduralShapes.h>
#include <ProceduralMesh/ProceduralMeshSystem.generated.h>
#include <ProceduralMesh/ProceduralMeshSystem.h>
#include <ProceduralMesh/StaticMeshSections.h>
#include <World/World.h>

namespace rocks {

ProceduralMeshSystem::ProceduralMeshSystem(Allocator& allocator) noexcept
    : ScriptWorldSystem(allocator), allocator_(&allocator) {
}

template <class Build>
Result<void> ProceduralMeshSystem::Place(WeakObjectRef<ProceduralMeshComponent> mesh, int32 section,
                                         bool collision, Build&& build) const noexcept {
    World* const world = BoundWorld();
    if (world == nullptr || mesh.Handle().IsNull()) {
        return Result<void>::Failure(world == nullptr ? ErrorCode::Destroyed
                                                      : ErrorCode::InvalidArgument);
    }

    ProceduralMeshGeometry geometry(*allocator_);
    if (auto built = build(geometry); !built) {
        return built;
    }

    ProceduralMeshStreams streams;
    streams.positions = geometry.positions.View();
    streams.normals = geometry.normals.View();
    streams.uvs[0] = geometry.uvs.View();
    streams.uvs[1] = geometry.uv1s.View();
    streams.tangents = geometry.tangents.View();
    return world->With<ProceduralMeshComponent>(
        mesh.Handle(), [&](ProceduralMeshComponent& component) noexcept {
            return component.CreateMeshSection(section, streams, geometry.indices.View(),
                                               collision);
        });
}

void ProceduralMeshSystem::WarnFailed(StringView function, ErrorCode error) const noexcept {
    Log::Warning(LogProceduralMesh, "'ProceduralMeshSystem.{Function}' failed ({Error})", function,
                 ErrorCodeName(error));
}

Result<void> ProceduralMeshSystem::CreateBox(WeakObjectRef<ProceduralMeshComponent> mesh,
                                             int32 section, Vec3d halfExtent,
                                             bool collision) const noexcept {
    return Place(mesh, section, collision, [&](ProceduralMeshGeometry& out) noexcept {
        return GenerateBoxMesh(Vec3(static_cast<float>(halfExtent.x),
                                    static_cast<float>(halfExtent.y),
                                    static_cast<float>(halfExtent.z)),
                               out);
    });
}

Result<void> ProceduralMeshSystem::CreateGrid(WeakObjectRef<ProceduralMeshComponent> mesh,
                                              int32 section, int32 numX, int32 numY, float spacing,
                                              bool collision) const noexcept {
    return Place(mesh, section, collision, [&](ProceduralMeshGeometry& out) noexcept {
        return CreateGridWelded(numX, numY, spacing, out);
    });
}

Result<void> ProceduralMeshSystem::CreateSplitGrid(WeakObjectRef<ProceduralMeshComponent> mesh,
                                                   int32 section, int32 numX, int32 numY,
                                                   float spacing, bool collision) const noexcept {
    return Place(mesh, section, collision, [&](ProceduralMeshGeometry& out) noexcept {
        return CreateGridSplit(numX, numY, spacing, out);
    });
}

Array<int32> ProceduralMeshSystem::GridTriangles(int32 numX, int32 numY,
                                                 bool winding) const noexcept {
    Array<int32> out(*allocator_);
    Array<uint32> triangles(*allocator_);
    Result<void> made = CreateGridTriangles(numX, numY, winding, triangles);
    if (made) {
        made = out.TryReserve(triangles.Size());
    }

    if (!made) {
        WarnFailed("GridTriangles", made.Error());
        return out;
    }

    for (const uint32 index : triangles) {
        (void)out.TryPushBack(static_cast<int32>(index));
    }

    return out;
}

WeakObjectRef<ProceduralMeshComponent>
ProceduralMeshSystem::Slice(WeakObjectRef<ProceduralMeshComponent> mesh, Vec3d planePosition,
                            Vec3d planeNormal, bool createOtherHalf, ProceduralMeshCapOption cap,
                            const SoftObjectRef<MaterialBase>& capMaterial) const noexcept {
    World* const world = BoundWorld();
    if (world == nullptr || mesh.Handle().IsNull()) {
        WarnFailed("Slice", world == nullptr ? ErrorCode::Destroyed : ErrorCode::InvalidArgument);
        return {};
    }

    ProceduralMeshSliceOptions options;
    options.createOtherHalf = createOtherHalf;
    options.cap = cap;
    options.capMaterial = capMaterial.IsNull() ? nullptr : &capMaterial;
    auto piece = SliceProceduralMesh(*world, mesh.Handle(), planePosition, planeNormal, options);
    if (!piece) {
        WarnFailed("Slice", piece.Error());
        return {};
    }

    return WeakObjectRef<ProceduralMeshComponent>(piece.Value());
}

Result<void> ProceduralMeshSystem::CopyFromStaticMesh(WeakObjectRef<StaticMeshComponent> source,
                                                      int32 lod,
                                                      WeakObjectRef<ProceduralMeshComponent> mesh,
                                                      bool collision) const noexcept {
    World* const world = BoundWorld();
    if (world == nullptr) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (source.Handle().IsNull() || mesh.Handle().IsNull() || lod < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return CopyFromStaticMeshComponent(*world, source.Handle(), static_cast<uint32>(lod),
                                       mesh.Handle(), collision);
}

} // namespace rocks
