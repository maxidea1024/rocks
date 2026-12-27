#include "StaticMeshCookPolyte.h"

#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshCook.h>
#include <MeshTools/StaticMeshVertexOrder.h>
#include <Platform/Clock.h>

#include "MeshCookCommon.h"
#include "MeshDisplacementInput.h"
#include "StaticMeshCookReference.h"

namespace rocks::mesh_cook {

namespace {

namespace static_mesh_cook_polyte {

Result<ContentHash> PolyteKey(const CookContext& context, const PolyteCookInput& input,
                              const ReferencedMeshInput& source,
                              Span<const MeshDisplacementSource> displacement) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, StaticMeshPolyteNuggetProcessorId,
                         context.nuggets->ProjectGeneration());
    writer.WriteU32(StaticMeshBuildVersion);
    writer.WriteU32(MeshMikkTSpacePatchVersion);
    writer.WriteU32(MeshBuildThresholdVersion);
    writer.WriteU32(MeshLightmapUvLayoutVersion);
    writer.WriteU32(StaticMeshVertexOrderVersion);
    writer.WriteU32(static_cast<uint32>(input.color));
    writer.WriteDigest(source.key);
    writer.WriteList(input.slotNames.Size());
    for (const StringView slot : input.slotNames) {
        writer.WriteString(slot);
    }

    const VirtualGeometrySettings& settings = input.settings;
    WritePolyteKey(writer, settings);
    writer.WriteU32(static_cast<uint32>(settings.fallbackTarget));
    writer.WriteF32(settings.fallbackPercentTriangles);
    writer.WriteF32(settings.fallbackRelativeError);
    WriteMeshDisplacementKey(writer, displacement, settings);
    return writer.Finish();
}

// LOD 0에서 계층과 대체 메시를 만든다.
class StaticPolyteSource final : public PolyteCookSource {
public:
    StaticPolyteSource(CookContext& context, NamePool& names, const PolyteCookInput& input,
                       const ReferencedMeshInput& source,
                       Span<const MeshDisplacementSource> displacement) noexcept
        : context_(context), names_(names), input_(input), source_(source),
          displacement_(displacement) {
    }

    Result<void> Build(CookedPolyte& out) noexcept override;

private:
    CookContext& context_;
    NamePool& names_;
    const PolyteCookInput& input_;
    const ReferencedMeshInput& source_;
    Span<const MeshDisplacementSource> displacement_;
};

Result<void> StaticPolyteSource::Build(CookedPolyte& out) noexcept {
    CookContext& context = context_;
    const PolyteCookInput& input = input_;
    Allocator& allocator = *context.allocator;
    const uint64 started = platform::MonotonicNanoseconds();
    StaticMeshBuildResult rebuilt(allocator);
    const StaticMeshBuildResult* mesh = input.built;
    if (mesh == nullptr) {
        Array<MeshSectionInfo> sections(allocator);
        if (auto done = BuildReferencedLod(context, names_, source_, rebuilt, sections); !done) {
            return done;
        }

        mesh = &rebuilt;
    }

    const int32 channel = input.settings.displacementUvChannel;
    if (!displacement_.IsEmpty() &&
        (channel < 0 || static_cast<uint32>(channel) >= mesh->texCoordChannels)) {
        return CookFail(context, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                        mesh->texCoordChannels);
    }

    MeshDisplacementMaps maps(allocator);
    if (auto loaded = LoadMeshDisplacement(context, displacement_, maps); !loaded) {
        return loaded;
    }

    const bool threaded = context.scheduler != nullptr && context.scratch != nullptr;
    MeshPolyteBuild built(allocator);
    if (auto done = BuildStaticMeshPolyte(
            *mesh, input.settings, threaded ? context.scheduler : nullptr,
            threaded ? context.scratch : &allocator, built, maps.slots.View());
        !done) {
        return CookFail(context, AssetDiagnosticCode::None, done.Error());
    }

    out.issue = built.issue;
    if (built.issue != PolyteCookIssue::None) {
        return Result<void>::Success();
    }

    if (auto taken = TakeEncodedPolyte(context, built, static_cast<uint32>(mesh->sections.Size()),
                                       started, out);
        !taken) {
        return CookFail(context, AssetDiagnosticCode::None, taken.Error());
    }

    if (built.hasFallback) {
        if (auto ordered = OptimizeStaticMeshOrder(built.fallback, allocator); !ordered) {
            return CookFail(context, AssetDiagnosticCode::None, ordered.Error());
        }

        if (auto packed = PackStaticMeshLod(built.fallback, *input.build, input.sections,
                                            input.color, out.fallbackBytes, out.fallback);
            !packed) {
            return CookFail(context, AssetDiagnosticCode::None, packed.Error());
        }

        out.fallback.data.rawBytes = out.fallbackBytes.Size();
        out.fallback.data.bulkId = PendingBulkId;
        out.hasFallback = true;
    }

    return Result<void>::Success();
}

} // namespace static_mesh_cook_polyte

} // namespace

Result<void> CookStaticMeshPolyte(CookContext& context, NamePool& names,
                                  const PolyteCookInput& input, CookedPolyte& out,
                                  uint64& builds) noexcept {
    using namespace static_mesh_cook_polyte;
    if (!CooksMeshPolyte(*context.profile, input.settings)) {
        return Result<void>::Success();
    }

    ReportPolyteSettings(context, input.settings);
    ReferencedMeshInput source;
    if (auto resolved = ResolveReferencedMesh(context, names, input.profileName, input.mesh,
                                              input.mesh, ReferencedMeshLod::Own, source);
        !resolved) {
        return resolved;
    }

    Array<MeshDisplacementSource> displacement(*context.allocator);
    if (auto collected = CollectMeshDisplacement(context, input.mesh, input.settings, displacement);
        !collected) {
        return collected;
    }

    PolyteCookQuery query;
    query.sectionCount = static_cast<uint32>(input.sections.Size());
    ContentHash key{};
    if (context.nuggets != nullptr) {
        auto made = PolyteKey(context, input, source, displacement.View());
        if (!made) {
            return CookFail(context, AssetDiagnosticCode::None, made.Error());
        }

        key = made.Value();
        query.key = &key;
    }

    StaticPolyteSource polyte(context, names, input, source, displacement.View());
    return FindOrBuildPolyte(context, query, polyte, out, builds);
}

} // namespace rocks::mesh_cook
