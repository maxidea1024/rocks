#include "StaticMeshCollisionInputs.h"

#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshPacking.h>
#include <Object/ObjectRegistry.h>

#include "MeshBuildSettingsKey.h"
#include "MeshCookCommon.h"

// 정적 메시 충돌 삼각형의 입력과 빌드(Docs/Design/PhysicsModule 7.1.30절 PH6e5a).
namespace rocks::mesh_cook {

namespace {

// complex 충돌 메시 실패다(CookFail에 진단 related = 대상 패키지 id — 쿠킹하는 에셋의 실패와
// 가른다).
Result<void> ComplexFail(const CookContext& context, AssetId target, AssetDiagnosticCode code,
                         ErrorCode error, uint64 detail = 0) noexcept {
    auto failed = CookFail(context, code, error, detail);
    if (context.failure != nullptr) {
        context.failure->related = target;
    }

    return failed;
}

} // namespace

Result<void> ResolveComplexMesh(CookContext& context, NamePool& names, Name profileName,
                                ObjectHandle self, ObjectHandle complex,
                                ComplexMeshInput& out) noexcept {
    out = ComplexMeshInput{};
    if (complex.IsNull() || complex == self) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto id = OutermostPackageId(registry, access, complex);
    if (!id) {
        return CookFail(context, AssetDiagnosticCode::MissingDependency, id.Error());
    }

    if (id.Value().IsNull()) {
        return CookFail(context, AssetDiagnosticCode::MissingDependency,
                        ErrorCode::InvalidArgument);
    }

    const AssetId target = id.Value();
    auto outermost = registry.GetOutermost(access, complex);
    if (!outermost) {
        return ComplexFail(context, target, AssetDiagnosticCode::MissingDependency,
                           outermost.Error());
    }

    PackageBulkSource* bulk = nullptr;
    if (outermost.Value() == context.package) {
        bulk = context.bulkSource;
    } else if (context.dependencies == nullptr) {
        return ComplexFail(context, target, AssetDiagnosticCode::MissingDependency,
                           ErrorCode::InvalidArgument);
    } else {
        bulk = context.dependencies->BulkSource(target);
        if (bulk == nullptr) {
            AssetDiagnostic failure;
            if (auto opened = context.dependencies->Open(target, &failure); !opened) {
                return ComplexFail(context, target, AssetDiagnosticCode::MissingDependency,
                                   opened.Error());
            }

            bulk = context.dependencies->BulkSource(target);
        }
    }

    if (bulk == nullptr) {
        return ComplexFail(context, target, AssetDiagnosticCode::MissingDependency,
                           ErrorCode::NotFound);
    }

    auto type = registry.AcquireType(access, complex);
    if (!type || type.Value().Id() != TypeIdOf<StaticMesh>()) {
        return ComplexFail(context, target, AssetDiagnosticCode::MissingDependency,
                           type ? ErrorCode::TypeMismatch : type.Error());
    }

    auto borrowed = registry.Resolve<StaticMesh>(access, complex);
    if (!borrowed) {
        return ComplexFail(context, target, AssetDiagnosticCode::MissingDependency,
                           borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return ComplexFail(context, target, AssetDiagnosticCode::None, value.Error());
    }

    const StaticMesh& mesh = *value.Value();
    Array<LodInput> inputs(*context.allocator);
    if (mesh.sourceLods.Size() > StaticMeshMaxLods) {
        return ComplexFail(context, target, AssetDiagnosticCode::InvalidSetting,
                           ErrorCode::InvalidArgument, mesh.sourceLods.Size());
    }

    if (auto selected = SelectLodInputs(mesh, profileName, inputs, nullptr); !selected) {
        return ComplexFail(context, target, AssetDiagnosticCode::None, selected.Error());
    }

    if (inputs.IsEmpty()) {
        return ComplexFail(context, target, AssetDiagnosticCode::InvalidSource,
                           ErrorCode::InvalidArgument);
    }

    const uint32 collision =
        StaticMeshCollisionLod(MapLod(inputs.View(), mesh.lodForCollision), inputs.Size());
    out.input = inputs[collision];
    // 충돌용 빌드에는 라이트맵 UV가 필요 없다(그 경고가 이 메시 쿠킹에 섞이지 않게 —
    // Docs/Design/Ignis 14.7.2절).
    out.input.build.generateLightmapUVs = false;
    NuggetKeyWriter writer;
    writer.WriteGuid(target.value);
    writer.WriteBool(out.input.baked);
    const MeshSourceData& data = InputData(mesh, out.input);
    if (auto written = WriteSourceKey(writer, names, data); !written) {
        return ComplexFail(context, target, AssetDiagnosticCode::None, written.Error());
    }

    if (auto written = WriteBuildSettingsKey(*context.registry, context.access, *context.allocator,
                                             writer, out.input.build);
        !written) {
        return ComplexFail(context, target, AssetDiagnosticCode::None, written.Error());
    }

    WriteSectionKey(writer, mesh.sectionInfo.View(), out.input.sourceLod, data.polygonGroupCount);
    writer.WriteI64(mesh.lodForCollision);
    auto key = writer.Finish();
    if (!key) {
        return ComplexFail(context, target, AssetDiagnosticCode::None, key.Error());
    }

    out.mesh = complex;
    out.asset = target;
    out.bulk = bulk;
    out.key = key.Value();
    return Result<void>::Success();
}

Result<void> BuildPackedMeshLod(CookContext& context, NamePool& names, AssetId asset,
                                ObjectHandle mesh, PackageBulkSource& bulk, const LodInput& input,
                                MeshColorFormat color, PackedMeshLod& out) noexcept {
    Allocator& allocator = *context.allocator;
    MeshSource source(allocator);
    Array<MeshBuildSectionInfo> buildSections(allocator);
    Array<MeshSectionInfo> packSections(allocator);
    Array<NameLease> slotLeases(allocator);
    Array<StringView> slots(allocator);
    {
        auto borrowed = context.registry->Resolve<StaticMesh>(context.access, mesh);
        if (!borrowed) {
            return ComplexFail(context, asset, AssetDiagnosticCode::MissingDependency,
                               borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return ComplexFail(context, asset, AssetDiagnosticCode::None, value.Error());
        }

        const StaticMesh& target = *value.Value();
        const MeshSourceData& data = InputData(target, input);
        MeshDiagnostic failure;
        if (auto loaded = source.Load(data, bulk, names, &failure); !loaded) {
            return ComplexFail(context, asset, AssetDiagnosticCode::InvalidSource, loaded.Error(),
                               input.sourceLod);
        }

        if (auto acquired = AcquireSlotNames(names, target.materialSlots, slotLeases, slots);
            !acquired) {
            return ComplexFail(context, asset, AssetDiagnosticCode::None, acquired.Error());
        }

        if (auto chosen = ChooseSections(target.sectionInfo.View(), input.sourceLod,
                                         data.polygonGroupCount, buildSections, packSections);
            !chosen) {
            return ComplexFail(context, asset, AssetDiagnosticCode::None, chosen.Error());
        }
    }

    StaticMeshBuildInput build;
    build.source = &source;
    build.settings = input.build;
    build.slotNames = slots.View();
    build.sectionInfo = buildSections.View();
    build.scratch = &allocator;
    StaticMeshBuildResult built(allocator);
    MeshDiagnostic failure;
    if (auto done = BuildStaticMeshLod(build, built, &failure); !done) {
        return ComplexFail(context, asset, failure.code, done.Error(), input.sourceLod);
    }

    if (auto packed =
            PackStaticMeshLod(built, input.build, packSections.View(), color, out.bytes, out.lod);
        !packed) {
        return ComplexFail(context, asset, AssetDiagnosticCode::None, packed.Error());
    }

    out.box = Box<double>(built.bounds.boxMin, built.bounds.boxMax);
    out.sphereRadius = built.bounds.sphereRadius;
    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
