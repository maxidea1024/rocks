#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/StaticMeshBakeOccluder.h>
#include <Object/ObjectRegistry.h>

#include "MeshAssemblyHierarchy.h"
#include "MeshCookCommon.h"
#include "MeshCookPolyte.h"
#include "RecordingDependencyOpener.h"
#include "ReferencedMeshBuild.h"
#include "RoundTexCoordsToHalf.h"
#include "StaticMeshCookReference.h"

// 조립 메시의 굽기 모양(Docs/Design/Ignis 14.8.9절).
namespace rocks {

namespace mesh_cook {

struct StaticMeshBakeOccluderData {
    explicit StaticMeshBakeOccluderData(Allocator& allocator) noexcept : entry(allocator) {
    }

    ReferencedMeshInput mesh;
    ContentHash shapeKey{};
    // 빌드의 로그가 쓰는 id와 경로만 있다.
    AssetIndexEntry entry;
};

} // namespace mesh_cook

namespace {

namespace static_mesh_bake_occluder {

using mesh_cook::MeshAssemblyPartInput;
using mesh_cook::MeshDisplacementSource;
using mesh_cook::ReferencedMeshBuild;
using mesh_cook::ReferencedMeshInput;

// 높이 그림과 그것으로 나누고 미는 설정이다. 없으면 표지만 적는다.
void WriteDisplacement(NuggetKeyWriter& writer, const Array<MeshDisplacementSource>& displacement,
                       const VirtualGeometrySettings& settings) noexcept {
    writer.WriteBool(!displacement.IsEmpty());
    if (!displacement.IsEmpty()) {
        writer.WriteF32(settings.trimRelativeError);
        mesh_cook::WriteMeshDisplacementKey(writer, displacement.View(), settings);
    }
}

// 펼친 모양을 정하는 값만 적는다(14.8.9절 5항). 정밀도와 대체 메시, voxel 설정은 모양을 바꾸지
// 않는다.
Result<ContentHash> MakeShapeKey(const ReferencedMeshBuild& build) noexcept {
    const VirtualGeometrySettings settings = mesh_cook::WithoutVoxels(build.settings);
    NuggetKeyWriter writer;
    writer.WriteBool(settings.explicitTangents);
    writer.WriteBool(settings.lerpUvs);
    writer.WriteU32(static_cast<uint32>(settings.shapePreservation));
    writer.WriteF32(settings.keepPercentTriangles);
    writer.WriteF32(settings.trimRelativeError);
    writer.WriteF32(settings.maxEdgeLengthFactor);
    writer.WriteDigest(build.modelKey);
    WriteDisplacement(writer, build.displacement, build.settings);
    writer.WriteList(build.assembly.parts.Size());
    for (const MeshAssemblyPartInput& part : build.assembly.parts) {
        writer.WriteDigest(part.staticMesh.build->modelKey);
        writer.WriteList(part.slots.Size());
        for (const uint32 slot : part.slots) {
            writer.WriteU32(slot);
        }

        WriteDisplacement(writer, part.displacement, part.settings);
    }

    writer.WriteList(build.assembly.attachments.Size());
    for (const PolyteAttachment& attachment : build.assembly.attachments) {
        writer.WriteU32(attachment.part);
        const PolyteAttachmentTransform& transform = attachment.transform;
        for (const Vec3& value :
             {transform.axisX, transform.axisY, transform.axisZ, transform.origin}) {
            writer.WriteF32(value.x);
            writer.WriteF32(value.y);
            writer.WriteF32(value.z);
        }
    }

    return writer.Finish();
}

Result<void> AddBulk(AssetId package, const BulkDataRef& ref,
                     Array<StaticMeshBakeBulk>& out) noexcept {
    for (const StaticMeshBakeBulk& bulk : out) {
        if (bulk.package == package && bulk.ref == ref) {
            return Result<void>::Success();
        }
    }

    return out.TryPushBack(StaticMeshBakeBulk{package, ref});
}

Result<void> AddDisplacement(const Array<MeshDisplacementSource>& displacement,
                             Array<StaticMeshBakeBulk>& out) noexcept {
    for (const MeshDisplacementSource& source : displacement) {
        if (auto added = AddBulk(source.asset, source.source.bulk, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddMesh(const ReferencedMeshInput& mesh, Array<StaticMeshBakeBulk>& out) noexcept {
    if (mesh.chain[0].empty) {
        return Result<void>::Success();
    }

    const MeshSourceData& source = mesh.build->source;
    if (auto added = AddBulk(mesh.asset, source.topology, out); !added) {
        return added;
    }

    for (const MeshAttributeRecord& record : source.attributes) {
        if (auto added = AddBulk(mesh.asset, record.data, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 붙임이 있는 StaticMesh인지 본다.
Result<void> CheckAssembly(const CookContext& context, ObjectHandle mesh) noexcept {
    auto borrowed = context.registry->Resolve<StaticMesh>(context.access, mesh);
    auto value = borrowed ? borrowed.Value().Get() : Result<StaticMesh*>::Failure(borrowed.Error());
    if (!value) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, value.Error());
    }

    return value.Value()->assembly.IsEmpty()
               ? mesh_cook::CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument)
               : Result<void>::Success();
}

// 로그가 쓸 경로를 옮긴다. 아직 색인에 없는 새 메시는 패키지의 id로 적는다.
Result<void> CopyEntry(const CookContext& context, AssetId asset, AssetIndexEntry& out) noexcept {
    out.id = asset;
    if (context.entry != nullptr) {
        return out.path.TryAppend(context.entry->path.View());
    }

    auto id = TryFormat(out.path.GetAllocator(), "{}", asset.value);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    out.path = Move(id.Value());
    return Result<void>::Success();
}

} // namespace static_mesh_bake_occluder

} // namespace

StaticMeshBakeOccluderInput::StaticMeshBakeOccluderInput(Allocator& allocator) noexcept
    : allocator_(&allocator) {
}

StaticMeshBakeOccluderInput::~StaticMeshBakeOccluderInput() = default;
StaticMeshBakeOccluderInput::StaticMeshBakeOccluderInput(
    StaticMeshBakeOccluderInput&& other) noexcept = default;
StaticMeshBakeOccluderInput&
StaticMeshBakeOccluderInput::operator=(StaticMeshBakeOccluderInput&& other) noexcept = default;

ContentHash StaticMeshBakeOccluderInput::ShapeKey() const noexcept {
    return IsRead() ? data_->shapeKey : ContentHash{};
}

bool StaticMeshBakeOccluderInput::UsesLodGroup() const noexcept {
    if (!IsRead()) {
        return false;
    }

    const mesh_cook::ReferencedMeshBuild& build = *data_->mesh.build;
    bool uses = build.usesLodGroup;
    for (const mesh_cook::MeshAssemblyPartInput& part : build.assembly.parts) {
        uses = uses || part.staticMesh.build->usesLodGroup;
    }

    return uses;
}

Result<void> StaticMeshBakeOccluderInput::ListBulks(Array<StaticMeshBakeBulk>& out) const noexcept {
    namespace occluder = static_mesh_bake_occluder;
    if (!IsRead()) {
        return Result<void>::Success();
    }

    const mesh_cook::ReferencedMeshBuild& build = *data_->mesh.build;
    if (auto added = occluder::AddMesh(data_->mesh, out); !added) {
        return added;
    }

    if (auto added = occluder::AddDisplacement(build.displacement, out); !added) {
        return added;
    }

    for (const mesh_cook::MeshAssemblyPartInput& part : build.assembly.parts) {
        if (auto added = occluder::AddMesh(part.staticMesh, out); !added) {
            return added;
        }

        if (auto added = occluder::AddDisplacement(part.displacement, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadStaticMeshBakeOccluder(CookContext& context, ObjectHandle mesh,
                                        StaticMeshBakeOccluderInput& out,
                                        Array<AssetId>& dependencies) noexcept {
    namespace occluder = static_mesh_bake_occluder;
    NamePool* names = context.registry->Names();
    if (names == nullptr || mesh.IsNull() || context.profile == nullptr) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    if (auto checked = occluder::CheckAssembly(context, mesh); !checked) {
        return checked;
    }

    auto made =
        UniquePtr<mesh_cook::StaticMeshBakeOccluderData>::TryMake(*out.allocator_, *out.allocator_);
    if (!made) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, made.Error());
    }

    mesh_cook::StaticMeshBakeOccluderData& data = *made.Value();
    // 빌드가 쓸 값이라 out의 할당기에 담는다.
    CookContext reading = context;
    reading.allocator = out.allocator_;
    const auto resolve = [&]() noexcept {
        return mesh_cook::ResolveReferencedMesh(reading, *names, Name(), ObjectHandle{}, mesh,
                                                mesh_cook::ReferencedMeshLod::First, data.mesh);
    };
    Result<void> resolved = Result<void>::Success();
    if (context.dependencies == nullptr) {
        resolved = resolve();
    } else {
        mesh_cook::RecordingDependencyOpener opener(*context.dependencies, dependencies);
        reading.dependencies = &opener;
        resolved = resolve();
        if (resolved && opener.RecordError() != ErrorCode::None) {
            return mesh_cook::CookFail(context, AssetDiagnosticCode::None, opener.RecordError());
        }
    }

    if (!resolved) {
        return resolved;
    }

    const mesh_cook::ReferencedMeshBuild& build = *data.mesh.build;
    if (auto checked = mesh_cook::CheckPolyteSettings(context, build.settings); !checked) {
        return checked;
    }

    auto key = occluder::MakeShapeKey(build);
    if (!key) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, key.Error());
    }

    data.shapeKey = key.Value();
    if (auto copied = occluder::CopyEntry(context, data.mesh.asset, data.entry); !copied) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, copied.Error());
    }

    mesh_cook::DetachBulk(data.mesh);
    out.data_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void> BuildStaticMeshBakeOccluder(const StaticMeshBakeOccluderInput& input,
                                         PackageBulkSource& bulk, NamePool& names,
                                         WorkerScheduler* scheduler, Allocator* scratch,
                                         StaticMeshBuildResult& out,
                                         AssetDiagnostic* failure) noexcept {
    if (!input.IsRead()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const mesh_cook::StaticMeshBakeOccluderData& data = *input.data_;
    Allocator& allocator = out.positions.GetAllocator();
    CookContext context;
    context.allocator = &allocator;
    context.entry = &data.entry;
    context.bulkSource = &bulk;
    context.scheduler = scheduler;
    context.scratch = scratch;
    context.failure = failure;
    StaticMeshBuildResult built(allocator);
    Array<MeshSectionInfo> sections(allocator);
    if (auto done = mesh_cook::BuildReferencedLod(context, names, data.mesh, built, sections);
        !done) {
        return done;
    }

    if (!data.mesh.chain[0].build.useFullPrecisionUVs) {
        mesh_cook::RoundTexCoordsToHalf(built);
    }

    out = Move(built);
    return Result<void>::Success();
}

} // namespace rocks
