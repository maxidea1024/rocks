#include "StaticMeshLodInputs.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <MeshTools/StaticMeshLodGroup.h>
#include <MeshTools/StaticMeshReduction.h>

// 정적 메시 쿠킹 LOD 입력 선택(Docs/Design/MeshAnimationAssets 5.5.2절 5·5.7.2절).
namespace rocks::mesh_cook {

namespace {

namespace static_mesh_lod_inputs {

// 원본 LOD 번호가 lod인 입력의 번호다. 없으면 MeshNoIndex다.
uint32 FindInput(Span<const LodInput> inputs, uint32 lod) noexcept {
    for (usize index = 0; index < inputs.Size(); ++index) {
        if (inputs[index].sourceLod == lod) {
            return static_cast<uint32>(index);
        }
    }

    return MeshNoIndex;
}

// 생성 LOD input이 무엇을 줄일지 정한다. 줄일 기준이 없으면 거짓이다.
bool ChooseReductionBase(const StaticMesh& mesh, Span<const LodInput> inputs,
                         LodInput& input) noexcept {
    const StaticMeshSourceLod& lod = mesh.sourceLods[input.sourceLod];
    const uint32 wanted = FindReductionBase(mesh, input.sourceLod);
    if (wanted == MeshNoIndex) {
        return false;
    }

    input.reduces = true;
    if (wanted == input.sourceLod) {
        return true;
    }

    input.reduceFrom = FindInput(inputs, wanted);
    if (input.reduceFrom == MeshNoIndex) {
        return false;
    }

    const LodInput& base = inputs[input.reduceFrom];
    input.dataLod = base.dataLod;
    input.baked = base.baked;
    if (!lod.hasSource) {
        input.build = base.build;
    }

    input.sectionLod = FindSectionLod(mesh, input.sourceLod);
    return true;
}

// 그룹의 보정을 input에 적용한다(5.8.3절 1–3).
void ApplyLodGroup(const StaticMesh& mesh, const MeshLodGroup& group, LodInput& input) noexcept {
    MeshReductionSettings settings = input.reduction;
    if (input.baked && input.reduceFrom == MeshNoIndex) {
        // baked 원본은 메시의 비율과 최대 수를 이미 지킨 결과다. 배수만 남긴다.
        settings.percentTriangles = 1.0f;
        settings.percentVertices = 1.0f;
        settings.maxTriangles = NumericLimits<uint32>::Max();
        settings.maxVertices = NumericLimits<uint32>::Max();
    }

    input.reduction = AdjustMeshReduction(group, settings, input.sourceLod);
    if (!input.reduces) {
        const MeshSourceData& data = InputData(mesh, input);
        input.reduces =
            IsMeshReductionActive(input.reduction, data.vertexCount, data.triangleCount);
    }
}

} // namespace static_mesh_lod_inputs

} // namespace

bool HasAllSections(Span<const MeshSectionInfoEntry> table, uint32 lod, uint32 groups) noexcept {
    uint32 found = 0;
    for (const MeshSectionInfoEntry& entry : table) {
        const bool listed = entry.lod == static_cast<int32>(lod) && entry.section >= 0 &&
                            static_cast<uint32>(entry.section) < groups;
        found += listed ? 1 : 0;
    }

    return found == groups;
}

uint32 FindReductionBase(const StaticMesh& mesh, uint32 lod) noexcept {
    const StaticMeshSourceLod& source = mesh.sourceLods[lod];
    if (!source.hasSource && lod == 0) {
        return MeshNoIndex;
    }

    // UE FStaticMeshBuilder::Build — 원본이 없으면 제 LOD를 기준으로 할 수 없다.
    const uint32 last = source.hasSource ? lod : lod - 1;
    return static_cast<uint32>(
        math::Clamp(source.reduction.baseLod, int32{0}, static_cast<int32>(last)));
}

bool FollowsLod(const StaticMesh& mesh, uint32 other, uint32 lod) noexcept {
    uint32 at = other;
    while (at > lod) {
        const StaticMeshSourceLod& source = mesh.sourceLods[at];
        if (!IsStaticMeshLodGenerated(source) || source.hasBakedSource) {
            return false;
        }

        // 기준이 있으면 at보다 뒤가 아니다.
        const uint32 base = FindReductionBase(mesh, at);
        if (base == MeshNoIndex || base == at) {
            return false;
        }

        at = base;
    }

    return other != lod && at == lod;
}

uint32 FindSectionLod(const StaticMesh& mesh, uint32 lod) noexcept {
    const StaticMeshSourceLod& source = mesh.sourceLods[lod];
    if (!IsStaticMeshLodGenerated(source) || source.hasBakedSource) {
        return lod;
    }

    const uint32 base = FindReductionBase(mesh, lod);
    if (base == MeshNoIndex || base == lod) {
        return lod;
    }

    const LodData data = FindLodData(mesh, base);
    if (!data.IsCooked() ||
        HasAllSections(mesh.sectionInfo.View(), lod, LodDataSource(mesh, data).polygonGroupCount)) {
        return lod;
    }

    return FindSectionLod(mesh, base);
}

bool IsReductionBase(Span<const LodInput> inputs, usize index) noexcept {
    for (usize later = index + 1; later < inputs.Size(); ++later) {
        if (inputs[later].reduceFrom == index) {
            return true;
        }
    }

    return false;
}

LodData FindLodData(const StaticMesh& mesh, uint32 lod) noexcept {
    const StaticMeshSourceLod& source = mesh.sourceLods[lod];
    if (!IsStaticMeshLodGenerated(source)) {
        return LodData{lod, false};
    }

    if (source.hasBakedSource) {
        return LodData{lod, true};
    }

    // 기준은 자기 자신이거나 앞 LOD라 끝난다.
    const uint32 base = FindReductionBase(mesh, lod);
    if (base == MeshNoIndex) {
        return LodData{};
    }

    return base == lod ? LodData{lod, false} : FindLodData(mesh, base);
}

Result<void> SelectLodInputs(const StaticMesh& mesh, Name profileName,
                             const StaticMeshLodAdjustment& adjustment, Array<LodInput>& inputs,
                             Array<MeshCookWarning>* selection) noexcept {
    for (uint32 index = 0; index < mesh.sourceLods.Size(); ++index) {
        const StaticMeshSourceLod& lod = mesh.sourceLods[index];
        LodInput input;
        input.sourceLod = index;
        input.dataLod = index;
        input.sectionLod = index;
        input.build = lod.build;
        input.reduction = lod.reduction;
        input.screenSize = lod.screenSize.Resolve(profileName);
        const bool generated = IsStaticMeshLodGenerated(lod);
        if (generated && lod.hasBakedSource) {
            // 교환 경로의 baked는 크기·법선·tangent와 UE가 만든 라이트맵 UV 채널이 이미 들어
            // 있다(5.5.2절 5, Docs/Design/Ignis 14.7.2절).
            input.baked = true;
            input.build.buildScale = Vec3d(1.0, 1.0, 1.0);
            input.build.recomputeNormals = false;
            input.build.recomputeTangents = false;
            input.build.generateLightmapUVs = false;
        } else if (generated &&
                   !static_mesh_lod_inputs::ChooseReductionBase(mesh, inputs.View(), input)) {
            // 뺀 LOD의 경고다(쿠킹 LOD 번호 — 뺀 LOD는 다음 쿠킹 LOD).
            if (selection != nullptr) {
                const MeshCookWarning warning{AssetDiagnosticCode::UnsupportedSetting,
                                              static_cast<uint32>(inputs.Size())};
                if (auto pushed = selection->TryPushBack(warning); !pushed) {
                    return pushed;
                }
            }

            continue;
        }

        if (const MeshLodGroup* group = adjustment.GroupFor(index)) {
            static_mesh_lod_inputs::ApplyLodGroup(mesh, *group, input);
        }

        if (auto pushed = inputs.TryPushBack(input); !pushed) {
            return pushed;
        }
    }

    if (!mesh.assembly.IsEmpty()) {
        if (inputs.IsEmpty()) {
            LodInput input;
            input.empty = true;
            input.screenSize = 1.0f;
            if (!mesh.sourceLods.IsEmpty()) {
                input.build = mesh.sourceLods[0].build;
            }

            if (auto pushed = inputs.TryPushBack(input); !pushed) {
                return pushed;
            }
        }

        for (LodInput& input : inputs) {
            input.build.generateLightmapUVs = false;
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

void WriteReductionKey(NuggetKeyWriter& writer, const LodInput& input) noexcept {
    writer.WriteBool(input.reduces);
    if (!input.reduces) {
        return;
    }

    const MeshReductionSettings& reduction = input.reduction;
    writer.WriteU32(input.reduceFrom);
    writer.WriteU32(StaticMeshReductionVersion);
    writer.WriteU32(static_cast<uint32>(reduction.terminationCriterion));
    writer.WriteF32(reduction.percentTriangles);
    writer.WriteU32(reduction.maxTriangles);
    writer.WriteF32(reduction.percentVertices);
    writer.WriteU32(reduction.maxVertices);
    writer.WriteF32(reduction.weldingThreshold);
}

} // namespace rocks::mesh_cook
