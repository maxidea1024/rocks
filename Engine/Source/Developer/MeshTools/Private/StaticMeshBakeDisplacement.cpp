#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshBakeDisplacement.h>
#include <Object/ObjectRegistry.h>

#include "MeshCookCommon.h"
#include "MeshCookPolyte.h"
#include "MeshPolyteBuild.h"
#include "RecordingDependencyOpener.h"
#include "StaticMeshBakeDisplacementData.h"

// 미는 메시의 굽기 입력(Docs/Design/Ignis 14.8.10절).
namespace rocks {

namespace mesh_cook {

Result<void> AddBakeBulk(AssetId package, const BulkDataRef& ref,
                         Array<StaticMeshBakeBulk>& out) noexcept {
    for (const StaticMeshBakeBulk& bulk : out) {
        if (bulk.package == package && bulk.ref == ref) {
            return Result<void>::Success();
        }
    }

    return out.TryPushBack(StaticMeshBakeBulk{package, ref});
}

Result<void> AddBakeBulks(Span<const MeshDisplacementSource> sources,
                          Array<StaticMeshBakeBulk>& out) noexcept {
    for (const MeshDisplacementSource& source : sources) {
        if (auto added = AddBakeBulk(source.asset, source.source.bulk, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void WriteBakeDisplacementKey(NuggetKeyWriter& writer, const StaticMeshBakeDisplacementData& data,
                              bool withFallback) noexcept {
    const VirtualGeometrySettings& settings = data.settings;
    WriteMeshDisplacementKey(writer, data.sources.View(), settings);
    writer.WriteBool(settings.explicitTangents);
    writer.WriteBool(settings.lerpUvs);
    writer.WriteU32(static_cast<uint32>(settings.shapePreservation));
    writer.WriteF32(settings.keepPercentTriangles);
    writer.WriteF32(settings.trimRelativeError);
    writer.WriteF32(settings.maxEdgeLengthFactor);
    WriteVoxelKey(writer, settings);
    writer.WriteBool(withFallback);
    if (withFallback) {
        writer.WriteU32(static_cast<uint32>(settings.fallbackTarget));
        writer.WriteF32(settings.fallbackPercentTriangles);
        writer.WriteF32(settings.fallbackRelativeError);
    }
}

} // namespace mesh_cook

namespace StaticMeshBakeDisplacement_cpp {

namespace {

// 메시를 빌려 Polyte 설정을 옮긴다. 조립 메시는 InvalidArgument다.
Result<void> ReadSettings(const CookContext& context, ObjectHandle mesh,
                          VirtualGeometrySettings& out) noexcept {
    auto borrowed = context.registry->Resolve<StaticMesh>(context.access, mesh);
    auto value = borrowed ? borrowed.Value().Get() : Result<StaticMesh*>::Failure(borrowed.Error());
    if (!value) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, value.Error());
    }

    if (!value.Value()->assembly.IsEmpty()) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    out = value.Value()->virtualGeometry;
    return Result<void>::Success();
}

// 높이 그림의 경고는 메시를 쿠킹할 때 나오므로 여기서는 알리지 않는다.
Result<void> Collect(const CookContext& context, ObjectHandle mesh, Allocator& allocator,
                     const VirtualGeometrySettings& settings, Array<AssetId>& dependencies,
                     Array<mesh_cook::MeshDisplacementSource>& out) noexcept {
    CookContext reading = context;
    reading.allocator = &allocator;
    reading.warnings = nullptr;
    if (context.dependencies == nullptr) {
        return mesh_cook::CollectMeshDisplacement(reading, mesh, settings, out);
    }

    mesh_cook::RecordingDependencyOpener opener(*context.dependencies, dependencies);
    reading.dependencies = &opener;
    auto collected = mesh_cook::CollectMeshDisplacement(reading, mesh, settings, out);
    if (collected && opener.RecordError() != ErrorCode::None) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, opener.RecordError());
    }

    return collected;
}

} // namespace

} // namespace StaticMeshBakeDisplacement_cpp

StaticMeshBakeDisplacement::StaticMeshBakeDisplacement(Allocator& allocator) noexcept
    : allocator_(&allocator) {
}

StaticMeshBakeDisplacement::~StaticMeshBakeDisplacement() = default;
StaticMeshBakeDisplacement::StaticMeshBakeDisplacement(
    StaticMeshBakeDisplacement&& other) noexcept = default;
StaticMeshBakeDisplacement&
StaticMeshBakeDisplacement::operator=(StaticMeshBakeDisplacement&& other) noexcept = default;

bool StaticMeshBakeDisplacement::IsEmpty() const noexcept {
    return data_.Get() == nullptr;
}

Result<void> StaticMeshBakeDisplacement::ListBulks(Array<StaticMeshBakeBulk>& out) const noexcept {
    return IsEmpty() ? Result<void>::Success()
                     : mesh_cook::AddBakeBulks(data_->sources.View(), out);
}

Result<void> ReadStaticMeshBakeDisplacement(CookContext& context, ObjectHandle mesh,
                                            StaticMeshBakeDisplacement& out,
                                            Array<AssetId>& dependencies) noexcept {
    using namespace StaticMeshBakeDisplacement_cpp;
    if (mesh.IsNull()) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *out.allocator_;
    auto made = UniquePtr<mesh_cook::StaticMeshBakeDisplacementData>::TryMake(allocator, allocator);
    if (!made) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, made.Error());
    }

    mesh_cook::StaticMeshBakeDisplacementData& data = *made.Value();
    if (auto read = ReadSettings(context, mesh, data.settings); !read) {
        return read;
    }

    if (data.settings.enabled) {
        if (auto collected =
                Collect(context, mesh, allocator, data.settings, dependencies, data.sources);
            !collected) {
            return collected;
        }
    }

    if (data.sources.IsEmpty()) {
        out.data_.Reset();
        return Result<void>::Success();
    }

    if (auto checked = mesh_cook::CheckPolyteSettings(context, data.settings); !checked) {
        return checked;
    }

    // 읽기가 끝나면 패키지가 닫힐 수 있다. 빌드는 CookContext::bulkSource에서 읽는다.
    for (mesh_cook::MeshDisplacementSource& source : data.sources) {
        source.bulk = nullptr;
    }

    out.data_ = Move(made.Value());
    return Result<void>::Success();
}

} // namespace rocks
