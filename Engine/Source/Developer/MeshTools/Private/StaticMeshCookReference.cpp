// 대상 메시 쿠킹 입력이다(StaticMeshCookReference.h).
#include "StaticMeshCookReference.h"

#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <Object/ObjectRegistry.h>

#include "MeshBuildSettingsKey.h"
#include "MeshCookCommon.h"

namespace rocks::mesh_cook {

Result<void> ReferencedMeshFail(const CookContext& context, AssetId target,
                                AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept {
    auto failed = CookFail(context, code, error, detail);
    if (context.failure != nullptr) {
        context.failure->related = target;
    }

    return failed;
}

Result<void> ResolveReferencedMesh(CookContext& context, NamePool& names, Name profileName,
                                   ObjectHandle self, ObjectHandle other, ReferencedMeshLod lod,
                                   ReferencedMeshInput& out) noexcept {
    out = ReferencedMeshInput{};
    if (other.IsNull() || other == self) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto id = OutermostPackageId(registry, access, other);
    if (!id) {
        return CookFail(context, AssetDiagnosticCode::MissingDependency, id.Error());
    }

    if (id.Value().IsNull()) {
        return CookFail(context, AssetDiagnosticCode::MissingDependency,
                        ErrorCode::InvalidArgument);
    }

    const AssetId target = id.Value();
    auto outermost = registry.GetOutermost(access, other);
    if (!outermost) {
        return ReferencedMeshFail(context, target, AssetDiagnosticCode::MissingDependency,
                                  outermost.Error());
    }

    PackageBulkSource* bulk = nullptr;
    if (outermost.Value() == context.package) {
        bulk = context.bulkSource;
    } else if (context.dependencies == nullptr) {
        return ReferencedMeshFail(context, target, AssetDiagnosticCode::MissingDependency,
                                  ErrorCode::InvalidArgument);
    } else {
        bulk = context.dependencies->BulkSource(target);
        if (bulk == nullptr) {
            AssetDiagnostic failure;
            if (auto opened = context.dependencies->Open(target, &failure); !opened) {
                return ReferencedMeshFail(context, target, AssetDiagnosticCode::MissingDependency,
                                          opened.Error());
            }

            bulk = context.dependencies->BulkSource(target);
        }
    }

    if (bulk == nullptr) {
        return ReferencedMeshFail(context, target, AssetDiagnosticCode::MissingDependency,
                                  ErrorCode::NotFound);
    }

    auto type = registry.AcquireType(access, other);
    if (!type || type.Value().Id() != TypeIdOf<StaticMesh>()) {
        return ReferencedMeshFail(context, target, AssetDiagnosticCode::MissingDependency,
                                  type ? ErrorCode::TypeMismatch : type.Error());
    }

    auto borrowed = registry.Resolve<StaticMesh>(access, other);
    if (!borrowed) {
        return ReferencedMeshFail(context, target, AssetDiagnosticCode::MissingDependency,
                                  borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return ReferencedMeshFail(context, target, AssetDiagnosticCode::None, value.Error());
    }

    const StaticMesh& mesh = *value.Value();
    Array<LodInput> inputs(*context.allocator);
    if (mesh.sourceLods.Size() > StaticMeshMaxLods) {
        return ReferencedMeshFail(context, target, AssetDiagnosticCode::InvalidSetting,
                                  ErrorCode::InvalidArgument, mesh.sourceLods.Size());
    }

    if (auto chosen = SelectLodInputs(mesh, profileName, inputs, nullptr); !chosen) {
        return ReferencedMeshFail(context, target, AssetDiagnosticCode::None, chosen.Error());
    }

    if (inputs.IsEmpty()) {
        return ReferencedMeshFail(context, target, AssetDiagnosticCode::InvalidSource,
                                  ErrorCode::InvalidArgument);
    }

    const uint32 selected =
        lod == ReferencedMeshLod::Collision
            ? StaticMeshCollisionLod(MapLod(inputs.View(), mesh.lodForCollision), inputs.Size())
            : 0;
    out.input = inputs[selected];
    // 기하만 쓰는 빌드에는 라이트맵 UV가 필요 없다(그 경고가 이 메시 쿠킹에 섞이지 않게 —
    // Docs/Design/Ignis 14.7.2절).
    out.input.build.generateLightmapUVs = false;
    NuggetKeyWriter writer;
    writer.WriteGuid(target.value);
    writer.WriteBool(out.input.baked);
    const MeshSourceData& data = InputData(mesh, out.input);
    if (auto written = WriteSourceKey(writer, names, data); !written) {
        return ReferencedMeshFail(context, target, AssetDiagnosticCode::None, written.Error());
    }

    if (auto written = WriteBuildSettingsKey(*context.registry, context.access, *context.allocator,
                                             writer, out.input.build);
        !written) {
        return ReferencedMeshFail(context, target, AssetDiagnosticCode::None, written.Error());
    }

    WriteSectionKey(writer, mesh.sectionInfo.View(), out.input.sourceLod, data.polygonGroupCount);
    writer.WriteI64(lod == ReferencedMeshLod::Collision ? mesh.lodForCollision : 0);
    auto key = writer.Finish();
    if (!key) {
        return ReferencedMeshFail(context, target, AssetDiagnosticCode::None, key.Error());
    }

    out.mesh = other;
    out.asset = target;
    out.bulk = bulk;
    out.key = key.Value();
    return Result<void>::Success();
}

Result<void> BuildReferencedMesh(CookContext& context, NamePool& names,
                                 const ReferencedMeshInput& target, MeshColorFormat color,
                                 StaticMeshRenderLod& lod, Array<uint8>& bytes,
                                 MeshBuildBounds& bounds) noexcept {
    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    MeshSource source(allocator);
    Array<MeshBuildSectionInfo> build(allocator);
    Array<MeshSectionInfo> pack(allocator);
    Array<NameLease> leases(allocator);
    Array<StringView> slots(allocator);
    {
        auto borrowed = registry.Resolve<StaticMesh>(access, target.mesh);
        if (!borrowed) {
            return ReferencedMeshFail(context, target.asset, AssetDiagnosticCode::MissingDependency,
                                      borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return ReferencedMeshFail(context, target.asset, AssetDiagnosticCode::None,
                                      value.Error());
        }

        const StaticMesh& mesh = *value.Value();
        const MeshSourceData& data = InputData(mesh, target.input);
        MeshDiagnostic failure;
        if (auto loaded = source.Load(data, *target.bulk, names, &failure); !loaded) {
            return ReferencedMeshFail(context, target.asset, AssetDiagnosticCode::InvalidSource,
                                      loaded.Error(), target.input.sourceLod);
        }

        if (auto acquired = AcquireSlotNames(names, mesh.materialSlots, leases, slots); !acquired) {
            return CookFail(context, AssetDiagnosticCode::None, acquired.Error());
        }

        if (auto chosen = ChooseSections(mesh.sectionInfo.View(), target.input.sourceLod,
                                         data.polygonGroupCount, build, pack);
            !chosen) {
            return CookFail(context, AssetDiagnosticCode::None, chosen.Error());
        }
    }

    StaticMeshBuildInput input;
    input.source = &source;
    input.settings = target.input.build;
    input.slotNames = slots.View();
    input.sectionInfo = build.View();
    input.scratch = &allocator;
    StaticMeshBuildResult built(allocator);
    MeshDiagnostic failure;
    if (auto done = BuildStaticMeshLod(input, built, &failure); !done) {
        return ReferencedMeshFail(context, target.asset, failure.code, done.Error(),
                                  target.input.sourceLod);
    }

    if (auto made = PackStaticMeshLod(built, target.input.build, pack.View(), color, bytes, lod);
        !made) {
        return CookFail(context, AssetDiagnosticCode::None, made.Error());
    }

    bounds = built.bounds;
    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
