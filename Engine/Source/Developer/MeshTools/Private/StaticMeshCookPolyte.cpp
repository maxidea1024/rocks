#include "StaticMeshCookPolyte.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshCook.h>
#include <MeshTools/StaticMeshVertexOrder.h>
#include <Platform/Clock.h>

#include "MeshCookCommon.h"
#include "StaticMeshCookReference.h"

namespace rocks::mesh_cook {

namespace {

namespace static_mesh_cook_polyte {

// 밀어야 할 메시의 Polyte를 만들지 못해 밀기 전 모양으로 남은 경고의 setting이다(앞 번호는
// MeshDisplacementInput.cpp와 MeshCookPolyte.cpp가 쓴다).
constexpr uint32 LostDisplacementWarning = 3;

Result<ContentHash> PolyteKey(const CookContext& context, const PolyteCookInput& input,
                              const ReferencedMeshInput& source) noexcept {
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

    WriteStaticMeshShapeKey(writer, input.settings, input.displacement, *input.assembly);
    return writer.Finish();
}

// LOD 0에서 계층과 대체 메시를 만든다.
class StaticPolyteSource final : public PolyteCookSource {
public:
    StaticPolyteSource(CookContext& context, NamePool& names, const PolyteCookInput& input,
                       const ReferencedMeshInput& source) noexcept
        : context_(context), names_(names), input_(input), source_(source) {
    }

    Result<void> Build(CookedPolyte& out) noexcept override;

private:
    Result<void> BuildShape(MeshPolyteBuild& out) noexcept;
    Result<void> BuildShapeOf(const StaticMeshBuildResult& mesh, MeshPolyteBuild& out) noexcept;

    CookContext& context_;
    NamePool& names_;
    const PolyteCookInput& input_;
    const ReferencedMeshInput& source_;
};

Result<void> StaticPolyteSource::BuildShapeOf(const StaticMeshBuildResult& mesh,
                                              MeshPolyteBuild& out) noexcept {
    if (input_.assembly->IsEmpty()) {
        return BuildStaticMeshShape(context_, mesh, input_.settings, input_.displacement, out);
    }

    // 펼친 메시는 메시 너겟에 이미 있다.
    StaticMeshBuildResult expanded(*context_.allocator);
    return BuildStaticMeshAssembly(context_, names_, mesh, input_.settings, input_.displacement,
                                   *input_.assembly, out, expanded);
}

Result<void> StaticPolyteSource::BuildShape(MeshPolyteBuild& out) noexcept {
    if (input_.built != nullptr) {
        return BuildShapeOf(*input_.built, out);
    }

    StaticMeshBuildResult mesh(*context_.allocator);
    Array<MeshSectionInfo> sections(*context_.allocator);
    if (auto done = BuildReferencedLod(context_, names_, source_, mesh, sections); !done) {
        return done;
    }

    return BuildShapeOf(mesh, out);
}

Result<void> StaticPolyteSource::Build(CookedPolyte& out) noexcept {
    CookContext& context = context_;
    const PolyteCookInput& input = input_;
    Allocator& allocator = *context.allocator;
    const uint64 started = platform::MonotonicNanoseconds();
    MeshPolyteBuild built(allocator);
    if (input.shape != nullptr) {
        built = Move(*input.shape);
    } else if (auto done = BuildShape(built); !done) {
        return done;
    }

    out.issue = built.issue;
    if (built.issue != PolyteCookIssue::None) {
        return Result<void>::Success();
    }

    if (auto taken = TakeEncodedPolyte(context, built, input.sectionCount, started, out); !taken) {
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

void WriteStaticMeshShapeKey(NuggetKeyWriter& writer, const VirtualGeometrySettings& settings,
                             Span<const MeshDisplacementSource> displacement,
                             const MeshAssemblyInput& assembly) noexcept {
    WritePolyteKey(writer, settings);
    writer.WriteU32(static_cast<uint32>(settings.fallbackTarget));
    writer.WriteF32(settings.fallbackPercentTriangles);
    writer.WriteF32(settings.fallbackRelativeError);
    WriteMeshDisplacementKey(writer, displacement, settings);
    WriteMeshAssemblyKey(writer, assembly);
}

Result<void> LoadBaseDisplacement(CookContext& context, const StaticMeshBuildResult& mesh,
                                  const VirtualGeometrySettings& settings,
                                  Span<const MeshDisplacementSource> displacement,
                                  MeshDisplacementMaps& out) noexcept {
    if (auto checked = CheckPolyteSettings(context, settings); !checked) {
        return checked;
    }

    const int32 channel = settings.displacementUvChannel;
    if (!displacement.IsEmpty() &&
        (channel < 0 || static_cast<uint32>(channel) >= mesh.texCoordChannels)) {
        return CookFail(context, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                        mesh.texCoordChannels);
    }

    return LoadMeshDisplacement(context, displacement, out);
}

Result<void> BuildStaticMeshShape(CookContext& context, const StaticMeshBuildResult& mesh,
                                  const VirtualGeometrySettings& settings,
                                  Span<const MeshDisplacementSource> displacement,
                                  MeshPolyteBuild& out, StaticMeshBuildResult* finest) noexcept {
    MeshDisplacementMaps maps(*context.allocator);
    if (auto loaded = LoadBaseDisplacement(context, mesh, settings, displacement, maps); !loaded) {
        return loaded;
    }

    const bool threaded = context.scheduler != nullptr && context.scratch != nullptr;
    auto built = BuildStaticMeshPolyte(mesh, settings, threaded ? context.scheduler : nullptr,
                                       threaded ? context.scratch : context.allocator, out,
                                       maps.slots.View(), finest);
    return built ? Result<void>::Success()
                 : CookFail(context, AssetDiagnosticCode::None, built.Error());
}

Result<void> CookStaticMeshPolyte(CookContext& context, NamePool& names,
                                  const PolyteCookInput& input, CookedPolyte& out,
                                  uint64& builds) noexcept {
    using namespace static_mesh_cook_polyte;
    const bool draws = CooksMeshPolyte(*context.profile, input.settings);
    if (!draws && input.displacement.IsEmpty() && input.assembly->IsEmpty()) {
        return Result<void>::Success();
    }

    ReferencedMeshInput source;
    if (auto resolved = ResolveReferencedMesh(context, names, input.profileName, input.mesh,
                                              input.mesh, ReferencedMeshLod::Own, source);
        !resolved) {
        return resolved;
    }

    PolyteCookQuery query;
    query.sectionCount = input.sectionCount;
    ContentHash key{};
    if (context.nuggets != nullptr) {
        auto made = PolyteKey(context, input, source);
        if (!made) {
            return CookFail(context, AssetDiagnosticCode::None, made.Error());
        }

        key = made.Value();
        query.key = &key;
    }

    StaticPolyteSource polyte(context, names, input, source);
    if (auto done = FindOrBuildPolyte(context, query, polyte, out, builds); !done) {
        return done;
    }

    if (!input.displacement.IsEmpty() && out.issue != PolyteCookIssue::None &&
        out.issue != PolyteCookIssue::Empty && input.assembly->IsEmpty()) {
        if (auto warned =
                CookWarn(context, AssetDiagnosticCode::PolyteDisplacement, LostDisplacementWarning);
            !warned) {
            return CookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    if (!draws) {
        out.pageBytes.Clear();
        out.tables.Clear();
        out.pageWords.Clear();
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
