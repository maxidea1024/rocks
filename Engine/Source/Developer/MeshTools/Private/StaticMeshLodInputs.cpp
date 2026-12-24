#include "StaticMeshLodInputs.h"

#include <Mesh/StaticMesh/StaticMeshSourceLod.h>

// 정적 메시 쿠킹 LOD 입력 선택(Docs/Design/MeshAnimationAssets 5.5.2절 5).
namespace rocks::mesh_cook {

LodSource LodSourceOf(const StaticMeshSourceLod& lod) noexcept {
    if (lod.hasBakedSource && IsStaticMeshLodGenerated(lod)) {
        return LodSource::Baked;
    }

    return lod.hasSource ? LodSource::Source : LodSource::None;
}

Result<void> SelectLodInputs(const StaticMesh& mesh, Name profileName, Array<LodInput>& inputs,
                             Array<MeshCookWarning>* selection) noexcept {
    for (uint32 index = 0; index < mesh.sourceLods.Size(); ++index) {
        const StaticMeshSourceLod& lod = mesh.sourceLods[index];
        LodInput input;
        input.sourceLod = index;
        input.build = lod.build;
        input.screenSize = lod.screenSize.Resolve(profileName);
        const LodSource source = LodSourceOf(lod);
        if (source == LodSource::Baked) {
            // 교환 경로의 baked는 크기·법선·tangent와 UE가 만든 라이트맵 UV 채널이 이미 들어
            // 있다(5.5.2절 5, Docs/Design/Ignis 14.7.2절).
            input.baked = true;
            input.build.buildScale = Vec3d(1.0, 1.0, 1.0);
            input.build.recomputeNormals = false;
            input.build.recomputeTangents = false;
            input.build.generateLightmapUVs = false;
        } else if (source == LodSource::None || IsStaticMeshLodGenerated(lod)) {
            // 뺀 LOD·축소 없이 빌드한 LOD의 경고다(쿠킹 LOD 번호 — 뺀 LOD는 다음 쿠킹 LOD).
            if (selection != nullptr) {
                const MeshCookWarning warning{AssetDiagnosticCode::UnsupportedSetting,
                                              static_cast<uint32>(inputs.Size())};
                if (auto pushed = selection->TryPushBack(warning); !pushed) {
                    return pushed;
                }
            }

            if (source == LodSource::None) {
                continue;
            }
        }

        if (auto pushed = inputs.TryPushBack(input); !pushed) {
            return pushed;
        }
    }

    // 마지막 LOD를 뺀 경고는 마지막 쿠킹 LOD에 둔다.
    if (selection != nullptr && !inputs.IsEmpty()) {
        for (MeshCookWarning& warning : *selection) {
            if (warning.lod >= inputs.Size()) {
                warning.lod = static_cast<uint32>(inputs.Size() - 1);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
