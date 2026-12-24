#include <Mesh/SkeletalMesh/Clothing/SkeletalMeshClothingValidation.h>

#include <Base/Compiler.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>

#include "../../Common/MeshRenderLodChecks.h"
#include "SkeletalClothingRefs.h"

// 스킨 메시 천 데이터 로드 검증이다(Docs/Design/ClothSimulation 7.4절). 규칙 순서는 문서 표 순서다:
// 메시 단위(이름·공유 설정), 천 단위(LOD 표·본), LOD마다 구조(레이아웃·index·map·bone·tether·자기
// 충돌·전환), 마지막에 비유한 float(설정, LOD마다 값).
namespace rocks {
namespace {

// 진단 하나를 채운다(attribute = 천 LOD — 데이터 단위 규칙은 MeshNoAttribute).
Result<void> ClothCorrupt(MeshDiagnostic* failure, MeshIssue issue, uint32 dataIndex, uint32 lod,
                          uint64 count) noexcept {
    auto failed = mesh_render_checks::Corrupt(failure, issue, dataIndex, count);
    if (failure != nullptr) {
        failure->attribute = lod;
    }

    return failed;
}

bool IsClothFinite(float value) noexcept {
    return mesh_render_checks::RenderFiniteValue(value);
}

bool IsClothFinite(const Vec3& value) noexcept {
    return IsClothFinite(value.x) && IsClothFinite(value.y) && IsClothFinite(value.z);
}

bool IsClothFinite(const Vec4& value) noexcept {
    return IsClothFinite(value.x) && IsClothFinite(value.y) && IsClothFinite(value.z) &&
           IsClothFinite(value.w);
}

bool IsClothFinite(const ClothWeightedValue& value) noexcept {
    return IsClothFinite(value.low) && IsClothFinite(value.high);
}

bool IsClothFinite(const ClothRenderMapping& mapping) noexcept {
    return IsClothFinite(mapping.positionBaryCoordsAndDist) &&
           IsClothFinite(mapping.normalBaryCoordsAndDist) &&
           IsClothFinite(mapping.tangentBaryCoordsAndDist) && IsClothFinite(mapping.weight);
}

// 설정의 float 칸 전부(ClothConfig.h 선언 순서 — 스칼라 21·weighted 14·Vec3 4)다. ClothConfig에
// 칸을 더하면 여기도 더한다(시험 SkeletalMeshClothing_DefaultsMatchUe가 리플렉션 칸 수로 알린다).
bool IsClothFinite(const ClothConfig& config) noexcept {
    const float scalars[] = {
        config.uniformMass,
        config.totalMass,
        config.density,
        config.minPerParticleMass,
        config.bucklingRatio,
        config.volumeStiffness,
        config.shapeTargetStiffness,
        config.collisionThickness,
        config.frictionCoefficient,
        config.selfCollisionThickness,
        config.selfCollisionFriction,
        config.selfCollisionSphereRadius,
        config.selfCollisionSphereStiffness,
        config.selfCollisionSphereRadiusCullMultiplier,
        config.dampingCoefficient,
        config.localDampingCoefficient,
        config.gravityScale,
        config.angularVelocityScale,
        config.maxAngularVelocity,
        config.maxAngularAcceleration,
        config.fictitiousAngularScale,
    };
    for (float value : scalars) {
        if (!IsClothFinite(value)) {
            return false;
        }
    }

    const ClothWeightedValue* weighted[] = {
        &config.edgeStiffnessWeighted,
        &config.bendingStiffnessWeighted,
        &config.bucklingStiffnessWeighted,
        &config.flatnessRatio,
        &config.areaStiffnessWeighted,
        &config.tetherStiffness,
        &config.tetherScale,
        &config.drag,
        &config.outerDrag,
        &config.lift,
        &config.outerLift,
        &config.pressure,
        &config.animDriveStiffness,
        &config.animDriveDamping,
    };
    for (const ClothWeightedValue* value : weighted) {
        if (!IsClothFinite(*value)) {
            return false;
        }
    }

    return IsClothFinite(config.gravity) && IsClothFinite(config.linearVelocityScale) &&
           IsClothFinite(config.maxLinearVelocity) && IsClothFinite(config.maxLinearAcceleration);
}

bool IsClothFinite(const ClothTethers& tethers) noexcept {
    for (const ClothTether& tether : tethers.tethers) {
        if (!IsClothFinite(tether.referenceLength)) {
            return false;
        }
    }

    return true;
}

bool IsClothFinite(const Array<ClothRenderMapping>& mappings) noexcept {
    for (const ClothRenderMapping& mapping : mappings) {
        if (!IsClothFinite(mapping)) {
            return false;
        }
    }

    return true;
}

// LOD 하나의 float 값 전부다.
bool IsClothFinite(const ClothingLod& lod) noexcept {
    const ClothSimMesh& mesh = lod.simMesh;
    if (!IsClothFinite(lod.skinningKernelRadius)) {
        return false;
    }

    for (usize vertex = 0; vertex < mesh.positions.Size(); ++vertex) {
        if (!IsClothFinite(mesh.positions[vertex]) || !IsClothFinite(mesh.normals[vertex])) {
            return false;
        }
    }

    for (const ClothTargetWeights& map : mesh.weightMaps) {
        for (float value : map.values) {
            if (!IsClothFinite(value)) {
                return false;
            }
        }
    }

    for (const ClothVertexBones& bones : mesh.boneData) {
        for (float weight : bones.boneWeights) {
            if (!IsClothFinite(weight)) {
                return false;
            }
        }
    }

    return IsClothFinite(mesh.euclideanTethers) && IsClothFinite(mesh.geodesicTethers) &&
           IsClothFinite(lod.transitionUpSkinData) && IsClothFinite(lod.transitionDownSkinData);
}

} // namespace

Result<void> ValidateClothLodMap(const ClothingData& data, uint32 dataIndex, usize meshLodCount,
                                 MeshDiagnostic* failure) noexcept {
    const usize mapSize = data.lodMap.Size();
    if (data.lods.IsEmpty() || mapSize > SkeletalMeshMaxLods ||
        (meshLodCount != ClothUncheckedLodCount && mapSize != meshLodCount)) {
        return ClothCorrupt(failure, MeshIssue::ClothLodMap, dataIndex, MeshNoAttribute, 0);
    }

    for (usize position = 0; position < mapSize; ++position) {
        const int32 value = data.lodMap[position];
        if (value != ClothNoLod && (value < 0 || static_cast<usize>(value) >= data.lods.Size())) {
            return ClothCorrupt(failure, MeshIssue::ClothLodMap, dataIndex, MeshNoAttribute,
                                position);
        }

        // 천 LOD 하나를 메시 LOD 둘에 묶지 않는다(UE ClothingAsset.cpp:585–600 "already mapped").
        for (usize earlier = 0; value != ClothNoLod && earlier < position; ++earlier) {
            if (data.lodMap[earlier] == value) {
                return ClothCorrupt(failure, MeshIssue::ClothLodMap, dataIndex, MeshNoAttribute,
                                    position);
            }
        }
    }

    return Result<void>::Success();
}

namespace {

// 쓰는 본 목록과 기준 본이다(데이터 단위).
Result<void> ValidateClothBones(const ClothingData& data, uint32 dataIndex, usize boneCount,
                                MeshDiagnostic* failure) noexcept {
    if (data.usedBoneIndices.Size() != data.usedBoneNames.Size()) {
        return ClothCorrupt(failure, MeshIssue::ClothBones, dataIndex, MeshNoAttribute, 0);
    }

    for (usize position = 0; position < data.usedBoneIndices.Size(); ++position) {
        const int32 bone = data.usedBoneIndices[position];
        if (bone < 0 || static_cast<usize>(bone) >= boneCount) {
            return ClothCorrupt(failure, MeshIssue::ClothBones, dataIndex, MeshNoAttribute,
                                position);
        }
    }

    if (data.referenceBoneIndex < 0 || static_cast<usize>(data.referenceBoneIndex) >= boneCount) {
        return ClothCorrupt(failure, MeshIssue::ClothBones, dataIndex, MeshNoAttribute,
                            data.usedBoneIndices.Size());
    }

    return Result<void>::Success();
}

// 시뮬레이션 메시 길이·index 수·두 int 칸이다. 편집 데이터의 정점 색은 없거나 정점 수만큼이다.
bool IsValidClothLayout(const ClothSimMesh& mesh) noexcept {
    constexpr usize MinVertices = 3;
    constexpr usize TriangleCorners = 3;
    const usize vertices = mesh.positions.Size();
    const usize indices = mesh.indices.Size();
#if ROCKS_WITH_EDITOR_DATA
    if (!mesh.colors.IsEmpty() && mesh.colors.Size() != vertices) {
        return false;
    }
#endif

    return vertices >= MinVertices && vertices <= ClothMaxSimVertices &&
           mesh.normals.Size() == vertices && mesh.boneData.Size() == vertices && indices > 0 &&
           indices % TriangleCorners == 0 && mesh.maxBoneWeights >= 0 &&
           static_cast<uint32>(mesh.maxBoneWeights) <= ClothMaxBoneInfluences &&
           mesh.fixedVertexCount >= 0 && static_cast<usize>(mesh.fixedVertexCount) <= vertices;
}

bool IsClothVertex(int32 index, usize vertices) noexcept {
    return index >= 0 && static_cast<usize>(index) < vertices;
}

// tether 목록 하나다. offset은 진단 위치에 더할 값(geodesic은 Euclidean 수)이다.
Result<void> ValidateClothTethers(const ClothTethers& tethers, usize vertices, uint64 offset,
                                  uint32 dataIndex, uint32 lod, MeshDiagnostic* failure) noexcept {
    const usize count = tethers.tethers.Size();
    const Array<uint32>& starts = tethers.batchStarts;
    if (count == 0 && !starts.IsEmpty()) {
        return ClothCorrupt(failure, MeshIssue::ClothTether, dataIndex, lod, 0);
    }

    for (usize batch = 0; batch < starts.Size(); ++batch) {
        const bool ordered = batch == 0 ? starts[batch] == 0 : starts[batch] > starts[batch - 1];
        if (!ordered || starts[batch] >= count) {
            return ClothCorrupt(failure, MeshIssue::ClothTether, dataIndex, lod, batch);
        }
    }

    if (count > 0 && starts.IsEmpty()) {
        return ClothCorrupt(failure, MeshIssue::ClothTether, dataIndex, lod, 0);
    }

    for (usize position = 0; position < count; ++position) {
        const ClothTether& tether = tethers.tethers[position];
        // 음수 거리만 구조 위반이다(NaN은 뒤의 비유한 검사가 잡는다).
        if (!IsClothVertex(tether.kinematicIndex, vertices) ||
            !IsClothVertex(tether.dynamicIndex, vertices) ||
            tether.kinematicIndex == tether.dynamicIndex || tether.referenceLength < 0.0f) {
            return ClothCorrupt(failure, MeshIssue::ClothTether, dataIndex, lod, offset + position);
        }
    }

    return Result<void>::Success();
}

// 전환 자료 하나다. neighbor는 얹는 이웃 LOD(없으면 nullptr — 그때 자료가 비어야 한다)다.
Result<void> ValidateClothTransition(const Array<ClothRenderMapping>& mappings, usize vertices,
                                     const ClothingLod* neighbor, uint32 dataIndex, uint32 lod,
                                     MeshDiagnostic* failure) noexcept {
    if (mappings.IsEmpty()) {
        return Result<void>::Success();
    }

    if (neighbor == nullptr || mappings.Size() != vertices) {
        return ClothCorrupt(failure, MeshIssue::ClothTransition, dataIndex, lod, 0);
    }

    constexpr usize FlagSlot = ClothRenderMappingIndexSlots - 1;
    const usize neighborVertices = neighbor->simMesh.positions.Size();
    for (usize position = 0; position < mappings.Size(); ++position) {
        // 얹기(천 solver LOD 전환)는 flag와 관계없이 원천 번호 셋을 읽으므로 모든 항목을 본다
        // (ClothSimulation 10.5.5절).
        const ClothRenderMapping& mapping = mappings[position];
        for (usize corner = 0; corner < FlagSlot; ++corner) {
            if (mapping.sourceIndices[corner] >= neighborVertices) {
                return ClothCorrupt(failure, MeshIssue::ClothTransition, dataIndex, lod, position);
            }
        }
    }

    return Result<void>::Success();
}

// LOD 하나의 자기 구조 규칙이다(전환 자료와 비유한 값은 뒤에서 따로 본다).
Result<void> ValidateClothLod(const ClothingData& data, uint32 dataIndex, uint32 lodIndex,
                              MeshDiagnostic* failure) noexcept {
    const ClothingLod& lod = data.lods[lodIndex];
    const ClothSimMesh& mesh = lod.simMesh;
    if (!IsValidClothLayout(mesh)) {
        return ClothCorrupt(failure, MeshIssue::ClothSimMeshLayout, dataIndex, lodIndex, 0);
    }

    const usize vertices = mesh.positions.Size();
    for (usize position = 0; position < mesh.indices.Size(); ++position) {
        if (mesh.indices[position] >= vertices) {
            return ClothCorrupt(failure, MeshIssue::ClothSimMeshIndex, dataIndex, lodIndex,
                                position);
        }
    }

    for (usize position = 0; position < mesh.weightMaps.Size(); ++position) {
        const ClothTargetWeights& map = mesh.weightMaps[position];
        const bool ordered =
            position == 0 || static_cast<uint32>(map.target) >
                                 static_cast<uint32>(mesh.weightMaps[position - 1].target);
        if (map.target == ClothWeightTarget::None || !ordered || map.values.Size() != vertices) {
            return ClothCorrupt(failure, MeshIssue::ClothWeightMap, dataIndex, lodIndex, position);
        }
    }

    const usize usedBones = data.usedBoneIndices.Size();
    for (usize vertex = 0; vertex < vertices; ++vertex) {
        const ClothVertexBones& bones = mesh.boneData[vertex];
        bool valid = bones.influenceCount <= ClothMaxBoneInfluences;
        for (uint32 slot = 0; valid && slot < ClothMaxBoneInfluences; ++slot) {
            valid = slot < bones.influenceCount ? bones.boneIndices[slot] < usedBones
                                                : bones.boneIndices[slot] == ClothUnusedBoneSlot &&
                                                      bones.boneWeights[slot] == 0.0f;
        }

        if (!valid) {
            return ClothCorrupt(failure, MeshIssue::ClothBoneData, dataIndex, lodIndex, vertex);
        }
    }

    if (auto euclidean =
            ValidateClothTethers(mesh.euclideanTethers, vertices, 0, dataIndex, lodIndex, failure);
        !euclidean) {
        return euclidean;
    }

    if (auto geodesic = ValidateClothTethers(mesh.geodesicTethers, vertices,
                                             mesh.euclideanTethers.tethers.Size(), dataIndex,
                                             lodIndex, failure);
        !geodesic) {
        return geodesic;
    }

    const Array<int32>& self = mesh.selfCollisionVertices;
    for (usize position = 0; position < self.Size(); ++position) {
        if (!IsClothVertex(self[position], vertices) ||
            (position > 0 && self[position] <= self[position - 1])) {
            return ClothCorrupt(failure, MeshIssue::ClothSelfCollision, dataIndex, lodIndex,
                                position);
        }
    }

    return Result<void>::Success();
}

// LOD 하나의 전환 자료다. 이웃 LOD 정점 수를 보므로 모든 LOD 구조 규칙 뒤에 부른다(깨진 이웃
// 때문에 멀쩡한 LOD가 걸리지 않게).
Result<void> ValidateClothLodTransitions(const ClothingData& data, uint32 dataIndex,
                                         uint32 lodIndex, MeshDiagnostic* failure) noexcept {
    const ClothingLod& lod = data.lods[lodIndex];
    const usize vertices = lod.simMesh.positions.Size();
    const ClothingLod* previous = lodIndex > 0 ? &data.lods[lodIndex - 1] : nullptr;
    const ClothingLod* next = lodIndex + 1 < data.lods.Size() ? &data.lods[lodIndex + 1] : nullptr;
    if (auto up = ValidateClothTransition(lod.transitionUpSkinData, vertices, previous, dataIndex,
                                          lodIndex, failure);
        !up) {
        return up;
    }

    return ValidateClothTransition(lod.transitionDownSkinData, vertices, next, dataIndex, lodIndex,
                                   failure);
}

// 메시 단위 천 규칙(이름·공유 설정)이다.
Result<void> ValidateClothingSetRefs(const SkeletalClothingRefs& clothing,
                                     MeshDiagnostic* failure) noexcept {
    for (usize index = 0; index < clothing.Size(); ++index) {
        const ClothingData& data = clothing[index];
        const uint32 dataIndex = static_cast<uint32>(index);
        if (data.name.IsNone()) {
            return ClothCorrupt(failure, MeshIssue::ClothName, dataIndex, MeshNoAttribute, 0);
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (clothing[earlier].name == data.name) {
                return ClothCorrupt(failure, MeshIssue::ClothName, dataIndex, MeshNoAttribute,
                                    earlier);
            }
        }

        if (!(data.sharedConfig == clothing[0].sharedConfig)) {
            return ClothCorrupt(failure, MeshIssue::ClothSharedConfig, dataIndex, MeshNoAttribute,
                                0);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ValidateClothingData(const ClothingData& data, uint32 dataIndex, usize boneCount,
                                  usize meshLodCount, MeshDiagnostic* failure) noexcept {
    if (auto map = ValidateClothLodMap(data, dataIndex, meshLodCount, failure); !map) {
        return map;
    }

    if (auto bones = ValidateClothBones(data, dataIndex, boneCount, failure); !bones) {
        return bones;
    }

    for (usize lod = 0; lod < data.lods.Size(); ++lod) {
        if (auto valid = ValidateClothLod(data, dataIndex, static_cast<uint32>(lod), failure);
            !valid) {
            return valid;
        }
    }

    for (usize lod = 0; lod < data.lods.Size(); ++lod) {
        if (auto valid =
                ValidateClothLodTransitions(data, dataIndex, static_cast<uint32>(lod), failure);
            !valid) {
            return valid;
        }
    }

    if (!IsClothFinite(data.config)) {
        return ClothCorrupt(failure, MeshIssue::ClothNonFinite, dataIndex, MeshNoAttribute, 0);
    }

    for (usize lod = 0; lod < data.lods.Size(); ++lod) {
        if (!IsClothFinite(data.lods[lod])) {
            return ClothCorrupt(failure, MeshIssue::ClothNonFinite, dataIndex,
                                static_cast<uint32>(lod), 0);
        }
    }

    return Result<void>::Success();
}

Result<void> ValidateSkeletalMeshClothing(const SkeletalMesh& mesh,
                                          MeshDiagnostic* failure) noexcept {
    // lodMap 길이 기준이다. 쿠킹 LOD가 없는 것은 에디터 패키지(원본 LOD 수를 쓴다)이거나 쿠킹한 빈
    // 메시(원본 LOD도 0개)다. 렌더 LOD 수가 상한을 넘는 손상은 렌더 검증(RenderLodCount)에 맡기려고
    // 여기서는 길이를 보지 않는다.
    usize meshLodCount = mesh.renderData.lods.Size();
    if (meshLodCount > SkeletalMeshMaxLods) {
        meshLodCount = ClothUncheckedLodCount;
    } else if (meshLodCount == 0) {
#if ROCKS_WITH_EDITOR_DATA
        meshLodCount = mesh.sourceLods.Size();
#else
        meshLodCount = ClothUncheckedLodCount;
#endif
    }

    if (auto valid = ValidateClothingSet(mesh.clothing, failure); !valid) {
        return valid;
    }

    const usize boneCount = mesh.bones.bones.Size();
    for (usize index = 0; index < mesh.clothing.Size(); ++index) {
        const ClothingData& data = mesh.clothing[index];
        const uint32 dataIndex = static_cast<uint32>(index);
        if (auto valid = ValidateClothingData(data, dataIndex, boneCount, meshLodCount, failure);
            !valid) {
            return valid;
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    return ValidateSkeletalMeshClothBindings(mesh, failure);
#else
    return Result<void>::Success();
#endif
}

Result<void> ValidateClothingSet(const StructRefArray<ClothingData>& clothing,
                                 MeshDiagnostic* failure) noexcept {
    return ValidateClothingSetRefs(SkeletalClothingRefs(clothing), failure);
}

Result<void> ValidateClothingSet(Span<const ClothingData* const> clothing,
                                 MeshDiagnostic* failure) noexcept {
    return ValidateClothingSetRefs(SkeletalClothingRefs(clothing), failure);
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

// 원본 LOD 하나의 바인딩을 본다(진단 index = 원본 LOD, count = 바인딩 위치 — 7.7.6절).
Result<void> ValidateClothBindingRefs(Span<const SkeletalMeshClothBinding> bindings,
                                      uint32 sourceLod, const SkeletalClothingRefs& clothing,
                                      MeshDiagnostic* failure) noexcept {
    for (usize position = 0; position < bindings.Size(); ++position) {
        const SkeletalMeshClothBinding& binding = bindings[position];
        bool valid = (position == 0 || binding.section > bindings[position - 1].section) &&
                     binding.dataIndex < clothing.Size();
        for (usize earlier = 0; valid && earlier < position; ++earlier) {
            valid = bindings[earlier].dataIndex != binding.dataIndex;
        }

        if (valid) {
            const Array<int32>& lodMap = clothing[binding.dataIndex].lodMap;
            valid = sourceLod < lodMap.Size() && lodMap[sourceLod] >= 0 &&
                    static_cast<uint32>(lodMap[sourceLod]) == binding.clothLod;
        }

        if (!valid) {
            return mesh_render_checks::Corrupt(failure, MeshIssue::ClothSourceBinding, sourceLod,
                                               position);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ValidateClothBindings(Span<const SkeletalMeshClothBinding> bindings, uint32 sourceLod,
                                   Span<const ClothingData* const> clothing,
                                   MeshDiagnostic* failure) noexcept {
    return ValidateClothBindingRefs(bindings, sourceLod, SkeletalClothingRefs(clothing), failure);
}

Result<void> ValidateSkeletalMeshClothBindings(const SkeletalMesh& mesh,
                                               MeshDiagnostic* failure) noexcept {
    const SkeletalClothingRefs clothing(mesh.clothing);
    for (usize lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        if (auto valid = ValidateClothBindingRefs(mesh.sourceLods[lod].clothBindings.View(),
                                                  static_cast<uint32>(lod), clothing, failure);
            !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}
#endif

} // namespace rocks
