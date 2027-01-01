#include <AssetNugget/NuggetKey.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/StaticMeshBakeDisplacement.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Object/ObjectRegistry.h>

#include "MeshBuildSettingsKey.h"
#include "MeshCookCommon.h"
#include "MeshDisplacementInput.h"
#include "MeshSourceCopy.h"
#include "StaticMeshBakeDisplacementData.h"
#include "StaticMeshLodInputs.h"

// 정적 메시 굽기 모양 키(Docs/Design/Ignis 14.9.10절).
namespace rocks {

namespace StaticMeshBakeShapeKey_cpp {

namespace {

// 정점과 UV에 닿지 않는 설정을 기본값으로 바꾼다.
MeshBuildSettings KeepUvSettings(const MeshBuildSettings& settings) noexcept {
    constexpr MeshBuildSettings Defaults;
    MeshBuildSettings kept = settings;
    kept.buildReversedIndexBuffer = Defaults.buildReversedIndexBuffer;
    kept.useHighPrecisionTangentBasis = Defaults.useHighPrecisionTangentBasis;
    kept.generateDistanceFieldAsIfTwoSided = Defaults.generateDistanceFieldAsIfTwoSided;
    kept.distanceFieldResolutionScale = Defaults.distanceFieldResolutionScale;
    kept.maxRadiaMeshCards = Defaults.maxRadiaMeshCards;
    kept.supportFaceRemap = Defaults.supportFaceRemap;
    return kept;
}

// 굽기 LOD마다 원본 정체성과 유효 빌드 설정을 적는다. isForUvs면 UV에 닿지 않는 설정을 뺀다.
Result<void> WriteLods(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const StaticMesh& mesh, const StaticMeshLodAdjustment& adjustment,
                       bool isForUvs, NuggetKeyWriter& writer) noexcept {
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = mesh.sourceLods.GetAllocator();
    Array<mesh_cook::LodInput> inputs(allocator);
    if (auto selected = mesh_cook::SelectLodInputs(mesh, Name(), adjustment, inputs, nullptr);
        !selected) {
        return Result<void>::Failure(selected.Error());
    }

    writer.WriteList(inputs.Size());
    for (const mesh_cook::LodInput& input : inputs) {
        writer.WriteBool(input.baked);
        if (!input.empty) {
            if (auto written =
                    mesh_cook::WriteSourceKey(writer, *names, mesh_cook::InputData(mesh, input));
                !written) {
                return written;
            }
        }

        const MeshBuildSettings build = isForUvs ? KeepUvSettings(input.build) : input.build;
        if (auto written =
                mesh_cook::WriteBuildSettingsKey(registry, access, allocator, writer, build);
            !written) {
            return Result<void>::Failure(written.Error());
        }

        // 축소하는 LOD만 쓴다. 축소가 없는 메시의 키는 축소기가 생기기 전과 같아 이미 구운 결과를
        // 버리지 않는다.
        if (input.reduces) {
            mesh_cook::WriteReductionKey(writer, input);
        }
    }

    return Result<void>::Success();
}

// 미는 메시의 LOD 0이 달라지게 하는 값을 적는다(14.8.10절). 슬롯이 높이 그림을 고르므로 섹션의
// 슬롯도 든다. 섹션 정보에 없는 섹션은 슬롯을 이름으로 찾으므로 모든 이름을 순서대로 적는다.
Result<void> WriteDisplacement(NamePool& names, const StaticMesh& mesh,
                               const StaticMeshLodAdjustment& adjustment,
                               const mesh_cook::StaticMeshBakeDisplacementData& displacement,
                               NuggetKeyWriter& writer) noexcept {
    Allocator& allocator = mesh.sourceLods.GetAllocator();
    Array<mesh_cook::LodInput> inputs(allocator);
    if (auto selected = mesh_cook::SelectLodInputs(mesh, Name(), adjustment, inputs, nullptr);
        !selected || inputs.IsEmpty()) {
        return selected;
    }

    Array<MeshBuildSectionInfo> sections(allocator);
    Array<MeshSectionInfo> pack(allocator);
    if (auto chosen =
            mesh_cook::ChooseSections(mesh.sectionInfo.View(), inputs[0].sectionLod,
                                      mesh_cook::InputGroupCount(mesh, inputs[0]), sections, pack);
        !chosen) {
        return chosen;
    }

    writer.WriteList(sections.Size());
    for (const MeshBuildSectionInfo& section : sections) {
        writer.WriteU32(section.materialIndex);
    }

    Array<String> slotNames(allocator);
    if (auto copied = mesh_cook::CopySlotNames(mesh, names, slotNames); !copied) {
        return copied;
    }

    writer.WriteList(slotNames.Size());
    for (const String& name : slotNames) {
        writer.WriteString(name.View());
    }

    mesh_cook::WriteBakeDisplacementKey(writer, displacement,
                                        mesh_cook::IsReductionBase(inputs.View(), 0));
    return Result<void>::Success();
}

} // namespace

} // namespace StaticMeshBakeShapeKey_cpp

Result<ContentHash>
ComputeStaticMeshBakeShapeKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                              const StaticMesh& mesh, const StaticMeshLodAdjustment& adjustment,
                              const StaticMeshBakeDisplacement* displacement) noexcept {
    // 부품의 LOD 그룹과 높이 그림을 모르므로 맞는 키를 만들 수 없다.
    if (!mesh.assembly.IsEmpty()) {
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    const bool pushes = !mesh.sourceLods.IsEmpty() && mesh_cook::MayDisplace(mesh);
    if (pushes && (displacement == nullptr || displacement->IsEmpty())) {
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    NuggetKeyWriter writer;
    writer.WriteI64(mesh.lightMapResolution);
    writer.WriteI64(mesh.lightMapCoordinateIndex);
    auto written =
        StaticMeshBakeShapeKey_cpp::WriteLods(registry, access, mesh, adjustment, false, writer);
    if (written && pushes) {
        // WriteLods가 Name pool이 있는지 보았다.
        written = StaticMeshBakeShapeKey_cpp::WriteDisplacement(*registry.Names(), mesh, adjustment,
                                                                *displacement->Data(), writer);
    }

    return written ? writer.Finish() : Result<ContentHash>::Failure(written.Error());
}

Result<ContentHash>
ComputeStaticMeshLightmapUvKey(ObjectRegistry& registry, const ObjectAccessContext& access,
                               const StaticMesh& mesh,
                               const StaticMeshLodAdjustment& adjustment) noexcept {
    NuggetKeyWriter writer;
    auto written =
        StaticMeshBakeShapeKey_cpp::WriteLods(registry, access, mesh, adjustment, true, writer);
    // 조립 메시에는 라이트맵이 없다. 붙임이 없는 메시의 키는 전과 같다.
    if (!mesh.assembly.IsEmpty()) {
        writer.WriteBool(true);
    }

    return written ? writer.Finish() : Result<ContentHash>::Failure(written.Error());
}

} // namespace rocks
