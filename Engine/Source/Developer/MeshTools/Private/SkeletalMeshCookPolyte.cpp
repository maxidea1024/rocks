#include "SkeletalMeshCookPolyte.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <MeshSource/MeshSource.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>

#include "MeshCookCommon.h"

namespace rocks::mesh_cook {

namespace {

namespace skeletal_mesh_cook_polyte {

constexpr LogCategory LogSkinnedPolyte{"SkeletalMeshCook"};

// 쿠킹 LOD 0을 다시 빌드한다. LOD 너겟이 적중해 빌드 결과가 없을 때다.
Result<void> RebuildLod(CookContext& context, NamePool& names, const SkinnedPolyteCookInput& input,
                        SkinnedMeshBuildResult& out) noexcept {
    MeshSource source(*context.allocator);
    MeshDiagnostic failure;
    {
        auto borrowed = context.registry->Resolve<SkeletalMesh>(context.access, input.mesh);
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        const SkeletalLodBuildChoice choice =
            ChooseSkeletalLodBuild(*value.Value(), input.sourceLod);
        if (choice.data == nullptr) {
            return CookFail(context, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument,
                            input.sourceLod);
        }

        if (auto loaded = source.Load(*choice.data, *context.bulkSource, names, &failure);
            !loaded) {
            return CookFail(context, AssetDiagnosticCode::InvalidSource, loaded.Error(),
                            input.sourceLod);
        }
    }

    SkeletalLodBuildArgs build;
    build.plan = input.plan;
    build.bones = input.bones;
    build.source = &source;
    build.slotNames = input.slotNames;
    build.sectionInfo = input.sections;
    build.scratch = context.allocator;
    auto done = BuildSkeletalLod(build, out, &failure);
    return done ? Result<void>::Success() : CookFail(context, failure.code, done.Error(), 0);
}

// LOD 0에서 계층을 만든다. 대체 메시는 없다.
class SkinnedPolyteSource final : public PolyteCookSource {
public:
    SkinnedPolyteSource(CookContext& context, NamePool& names,
                        const SkinnedPolyteCookInput& input) noexcept
        : context_(context), names_(names), input_(input) {
    }

    Result<void> Build(CookedPolyte& out) noexcept override;

private:
    CookContext& context_;
    NamePool& names_;
    const SkinnedPolyteCookInput& input_;
};

Result<void> SkinnedPolyteSource::Build(CookedPolyte& out) noexcept {
    Allocator& allocator = *context_.allocator;
    const uint64 started = platform::MonotonicNanoseconds();
    SkinnedMeshBuildResult rebuilt(allocator);
    const SkinnedMeshBuildResult* mesh = input_.built;
    if (mesh == nullptr) {
        if (auto done = RebuildLod(context_, names_, input_, rebuilt); !done) {
            return done;
        }

        mesh = &rebuilt;
    }

    const bool threaded = context_.scheduler != nullptr && context_.scratch != nullptr;
    MeshPolyteBuild built(allocator);
    if (auto done =
            BuildSkinnedMeshPolyte(*mesh, input_.settings, threaded ? context_.scheduler : nullptr,
                                   threaded ? context_.scratch : &allocator, built);
        !done) {
        return CookFail(context_, AssetDiagnosticCode::None, done.Error());
    }

    out.issue = built.issue;
    if (built.issue != PolyteCookIssue::None) {
        return Result<void>::Success();
    }

    auto taken = TakeEncodedPolyte(context_, built, static_cast<uint32>(mesh->mesh.sections.Size()),
                                   started, out);
    return taken ? Result<void>::Success()
                 : CookFail(context_, AssetDiagnosticCode::None, taken.Error());
}

} // namespace skeletal_mesh_cook_polyte

} // namespace

bool CanCookSkinnedMeshPolyte(const CookContext& context, const SkinnedRenderLod& lod) noexcept {
    using namespace skeletal_mesh_cook_polyte;
    if (!lod.morphTargets.IsEmpty()) {
        Log::Info(LogSkinnedPolyte,
                  "{Path} has {Count} morph targets, so it is drawn without Polyte",
                  context.entry->path.View(), lod.morphTargets.Size());
        return false;
    }

    if (!lod.clothSections.IsEmpty()) {
        Log::Info(LogSkinnedPolyte,
                  "{Path} has {Count} cloth sections, so it is drawn without Polyte",
                  context.entry->path.View(), lod.clothSections.Size());
        return false;
    }

    return true;
}

Result<void> CookSkinnedMeshPolyte(CookContext& context, NamePool& names,
                                   const SkinnedPolyteCookInput& input, CookedPolyte& out,
                                   uint64& builds) noexcept {
    using namespace skeletal_mesh_cook_polyte;
    if (!CooksMeshPolyte(*context.profile, input.settings) ||
        !CanCookSkinnedMeshPolyte(context, *input.lod)) {
        return Result<void>::Success();
    }

    if (auto checked = CheckPolyteSettings(context, input.settings); !checked) {
        return checked;
    }

    PolyteCookQuery query;
    query.key = input.key;
    query.sectionCount = static_cast<uint32>(input.lod->sections.Size());
    query.boneCount = static_cast<uint32>(input.lod->boneMap.Size());
    SkinnedPolyteSource source(context, names, input);
    return FindOrBuildPolyte(context, query, source, out, builds);
}

} // namespace rocks::mesh_cook
