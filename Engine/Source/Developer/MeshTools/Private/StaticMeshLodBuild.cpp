#include "StaticMeshLodBuild.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <MeshTools/StaticMeshReduction.h>

// 쿠킹 LOD 입력 하나의 빌드(Docs/Design/MeshAnimationAssets 5.7.2절).
namespace rocks::mesh_cook {

namespace {

namespace static_mesh_lod_build {

Result<void> Reduce(const LodBuildArgs& args, const StaticMeshBuildResult& base,
                    StaticMeshBuildResult& out, MeshDiagnostic* failure) noexcept {
    auto reduced = ReduceStaticMeshLod(base, args.input->reduction, out, args.scratch);
    if (!reduced && failure != nullptr) {
        // 빌드가 만든 base는 늘 맞으므로 남는 원인은 설정이다.
        *failure = MeshDiagnostic{};
        failure->error = reduced.Error();
        failure->code = reduced.Error() == ErrorCode::InvalidArgument
                            ? AssetDiagnosticCode::InvalidSetting
                            : AssetDiagnosticCode::None;
    }

    return reduced;
}

} // namespace static_mesh_lod_build

} // namespace

Result<void> BuildLodInput(const LodBuildArgs& args, StaticMeshBuildResult& out,
                           MeshDiagnostic* failure) noexcept {
    const LodInput& input = *args.input;
    if (input.empty) {
        out = StaticMeshBuildResult(out.positions.GetAllocator());
        return Result<void>::Success();
    }

    if (input.reduceFrom != MeshNoIndex) {
        if (args.base == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto reduced = static_mesh_lod_build::Reduce(args, *args.base, out, failure);
            !reduced) {
            return reduced;
        }

        for (usize index = 0; index < out.sections.Size() && index < args.sectionInfo.Size();
             ++index) {
            const MeshBuildSectionInfo& info = args.sectionInfo[index];
            MeshBuildSection& section = out.sections[index];
            section.castShadow = info.castShadow;
            if (info.materialIndex != MeshNoIndex) {
                section.materialIndex = info.materialIndex;
            }
        }

        return Result<void>::Success();
    }

    StaticMeshBuildInput build;
    build.source = args.source;
    build.settings = input.build;
    build.slotNames = args.slotNames;
    build.sectionInfo = args.sectionInfo;
    build.scratch = args.scratch;
    build.scheduler = args.scheduler;
    if (!input.reduces) {
        return BuildStaticMeshLod(build, out, failure);
    }

    StaticMeshBuildResult full(out.positions.GetAllocator());
    if (auto built = BuildStaticMeshLod(build, full, failure); !built) {
        return built;
    }

    if (auto reduced = static_mesh_lod_build::Reduce(args, full, out, failure); !reduced) {
        return reduced;
    }

    out.warnings = Move(full.warnings);
    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
