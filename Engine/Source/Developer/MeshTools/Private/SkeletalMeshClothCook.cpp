#include "SkeletalMeshClothCook.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Mesh/SkeletalMesh/Clothing/ClothUnsupportedSettings.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Mesh/SkeletalMesh/Clothing/SkeletalMeshClothingValidation.h>
#include <Mesh/SkeletalMesh/SkinnedClothSection.h>
#include <MeshTools/Clothing/ClothBoneCook.h>
#include <MeshTools/Clothing/ClothCookedValuesCodec.h>
#include <MeshTools/Clothing/ClothMappingInput.h>
#include <MeshTools/Clothing/ClothMeshToMeshMapping.h>
#include <MeshTools/Clothing/ClothSelfCollisionCook.h>
#include <MeshTools/Clothing/ClothTetherCook.h>
#include <MeshTools/Clothing/ClothWeightMapPush.h>

#include "MeshCookCommon.h"

namespace rocks {
namespace skeletal_mesh_cloth_cook {
namespace {

// 계산 함수의 InvalidArgument는 code로, 할당 실패 등은 진단 None으로 알린다.
Result<void> ClothStageFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                            uint64 detail) noexcept {
    return mesh_cook::CookFail(
        context, error == ErrorCode::InvalidArgument ? code : AssetDiagnosticCode::None, error,
        detail);
}

template <typename T>
void ClothSwapField(T& left, T& right) noexcept {
    T held(Move(left));
    left = Move(right);
    right = Move(held);
}

// 원본 천 LOD의 sim 메시·LOD 값을 복사하고 map 밀어 넣기·bone 정규화·고정 정점 수를 계산한다
// (8.3절 1·2·5). 오류는 PushClothWeightMaps(InvalidArgument = 값 수)·NormalizeClothBoneData·할당.
Result<void> ClothCopyLod(const ClothingLod& source, ClothingLod& out,
                          bool& weightMapFailure) noexcept {
    weightMapFailure = false;
    const ClothSimMesh& sim = source.simMesh;
    if (auto copied = out.simMesh.positions.TryAppend(sim.positions.View()); !copied) {
        return copied;
    }

    if (auto copied = out.simMesh.normals.TryAppend(sim.normals.View()); !copied) {
        return copied;
    }

    if (auto copied = out.simMesh.indices.TryAppend(sim.indices.View()); !copied) {
        return copied;
    }

    if (auto copied = out.simMesh.boneData.TryAppend(sim.boneData.View()); !copied) {
        return copied;
    }

    out.simMesh.maxBoneWeights = sim.maxBoneWeights;
    out.useMultipleInfluences = source.useMultipleInfluences;
    out.skinningKernelRadius = source.skinningKernelRadius;
    out.smoothTransition = source.smoothTransition;
    if (auto pushed =
            PushClothWeightMaps(source.weightMaps.View(), static_cast<uint32>(sim.positions.Size()),
                                out.simMesh.weightMaps);
        !pushed) {
        weightMapFailure = pushed.Error() == ErrorCode::InvalidArgument;
        return pushed;
    }

    if (auto normalized = NormalizeClothBoneData(out.simMesh.boneData.View()); !normalized) {
        return normalized;
    }

    out.simMesh.fixedVertexCount = CountClothFixedVertices(out.simMesh.weightMaps.View());
    return Result<void>::Success();
}

// 천 하나의 쿠킹 값이다(8.9절 1 — 경고는 warnings에 천 번호로 붙인다).
Result<void> ClothPrepareOne(const CookContext& context, const SkeletalMesh& mesh, uint32 index,
                             Span<const uint32> sourceLods, ClothingData& cloth,
                             Array<MeshCookWarning>& warnings) noexcept {
    const ClothingData& source = mesh.clothing[index];
    cloth.name = source.name;
    cloth.config = source.config;
    cloth.sharedConfig = source.sharedConfig;
    if (auto reserved = cloth.lodMap.TryReserve(sourceLods.Size()); !reserved) {
        return ClothStageFail(context, AssetDiagnosticCode::None, reserved.Error(), index);
    }

    // 쿠킹 LOD k의 값 = 원본 lodMap[원본 LOD 번호](뺀 원본 LOD는 빠진다).
    for (const uint32 sourceLod : sourceLods) {
        if (sourceLod >= source.lodMap.Size()) {
            return ClothStageFail(context, AssetDiagnosticCode::InvalidSource,
                                  ErrorCode::InvalidArgument, index);
        }

        (void)cloth.lodMap.TryPushBack(source.lodMap[sourceLod]);
    }

    if (auto copied = cloth.usedBoneNames.TryAppend(source.usedBoneNames.View()); !copied) {
        return ClothStageFail(context, AssetDiagnosticCode::None, copied.Error(), index);
    }

    if (auto reserved = cloth.lods.TryReserve(source.lods.Size()); !reserved) {
        return ClothStageFail(context, AssetDiagnosticCode::None, reserved.Error(), index);
    }

    for (const ClothingLod& sourceLod : source.lods) {
        ClothingLod lod(*context.allocator);
        bool weightMapFailure = false;
        if (auto copied = ClothCopyLod(sourceLod, lod, weightMapFailure); !copied) {
            return ClothStageFail(context,
                                  weightMapFailure ? AssetDiagnosticCode::InvalidSetting
                                                   : AssetDiagnosticCode::InvalidSource,
                                  copied.Error(), index);
        }

        (void)cloth.lods.TryPushBack(Move(lod));
    }

    auto missing =
        ResolveClothUsedBones(cloth.usedBoneNames.View(), mesh.bones, cloth.usedBoneIndices);
    if (!missing) {
        return ClothStageFail(context, AssetDiagnosticCode::None, missing.Error(), index);
    }

    if (missing.Value() > 0) {
        if (auto pushed =
                warnings.TryPushBack(MeshCookWarning{AssetDiagnosticCode::ClothBoneMissing, index});
            !pushed) {
            return ClothStageFail(context, AssetDiagnosticCode::None, pushed.Error(), index);
        }
    }

    auto reference = ClothReferenceBone(cloth.lods.View(), cloth.usedBoneIndices.View(), mesh.bones,
                                        *context.allocator);
    if (!reference) {
        return ClothStageFail(context, AssetDiagnosticCode::InvalidSource, reference.Error(),
                              index);
    }

    cloth.referenceBoneIndex = reference.Value();
    if (FindUnsupportedClothSettings(cloth.config, cloth.sharedConfig) != 0) {
        if (auto pushed = warnings.TryPushBack(
                MeshCookWarning{AssetDiagnosticCode::ClothFeatureUnsupported, index});
            !pushed) {
            return ClothStageFail(context, AssetDiagnosticCode::None, pushed.Error(), index);
        }
    }

    return Result<void>::Success();
}

void ClothKeyVectors(NuggetKeyWriter& writer, Span<const Vec3> values) noexcept {
    writer.WriteList(values.Size());
    for (const Vec3& value : values) {
        writer.WriteF32(value.x);
        writer.WriteF32(value.y);
        writer.WriteF32(value.z);
    }
}

// 전환 자료 하나다(8.7절 — 대상 이 LOD의 위치·저장된 법선·삼각형, tangent·MaxDistance 없음,
// smoothTransition 거짓, 영향 하나, 반경 0).
Result<ClothMappingOutcome> ClothTransition(const ClothSimMesh& target, const ClothSimMesh& source,
                                            Allocator& scratch,
                                            Array<ClothRenderMapping>& out) noexcept {
    ClothMappingInput input;
    input.targetPositions = target.positions.View();
    input.targetNormals = target.normals.View();
    input.targetIndices = target.indices.View();
    input.sourcePositions = source.positions.View();
    input.sourceIndices = source.indices.View();
    return GenerateClothMeshToMeshMappings(input, scratch, out);
}

} // namespace

Result<void> PrepareClothValues(const CookContext& context, const SkeletalMesh& mesh,
                                Span<const uint32> sourceLods, ClothCookValues& out) noexcept {
    // 원본 검사다(8.9절 1 — 로드 검증 ValidateSkeletalMesh는 쿠킹 경로에서 불리지 않는다). 천 단위
    // 규칙은 아래 루프 끝에서 쿠킹 값으로 본다(쿠킹은 usedBoneIndices·기준 본을 이름에서 다시
    // 찾는다 — 원본 값은 편집·임포트가 채웠어도 쓰지 않는다).
    MeshDiagnostic invalid;
    if (auto valid = ValidateClothingSet(mesh.clothing, &invalid); !valid) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::InvalidSource,
                                   ErrorCode::InvalidArgument, invalid.index);
    }

    if (auto valid = ValidateSkeletalMeshClothBindings(mesh, &invalid); !valid) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::InvalidSource,
                                   ErrorCode::InvalidArgument, invalid.index);
    }

    // 원본 lodMap 전체(길이 = 원본 LOD 수·범위·중복)를 LOD를 빼기 전에 본다 — 뺀 LOD에만 있는
    // 위반이 쿠킹 값에서 사라지지 않게(8.9절 1).
    for (uint32 index = 0; index < mesh.clothing.Size(); ++index) {
        if (auto valid =
                ValidateClothLodMap(mesh.clothing[index], index, mesh.sourceLods.Size(), &invalid);
            !valid) {
            return mesh_cook::CookFail(context, AssetDiagnosticCode::InvalidSource,
                                       ErrorCode::InvalidArgument, invalid.index);
        }
    }

    const usize count = mesh.clothing.Size();
    if (!out.cloths.TryReserve(count) || !out.views.TryReserve(count) ||
        !out.targets.TryReserve(count) || !out.mappingDegenerate.TryReserve(count)) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < count; ++index) {
        auto made = UniquePtr<ClothingData>::TryMake(*context.allocator, *context.allocator);
        if (!made) {
            return mesh_cook::CookFail(context, AssetDiagnosticCode::None, made.Error(), index);
        }

        ClothingData* cloth = made.Value().Get();
        if (auto prepared = ClothPrepareOne(context, mesh, index, sourceLods, *cloth, out.warnings);
            !prepared) {
            return prepared;
        }

        (void)out.cloths.TryPushBack(Move(made.Value()));
        (void)out.views.TryPushBack(cloth);
        (void)out.targets.TryPushBack(cloth);
        (void)out.mappingDegenerate.TryPushBack(false);
    }

    // 천 단위 원본 검사다(8.9절 1): lodMap 옮김·본 번호·기준 본·map 밀어 넣기·정규화가 끝난 값을
    // 본다. 비싼 칸(tether·자기 충돌 정점·전환)은 아직 비어 있고 빈 칸은 유효하므로 여기서 걸리는
    // 위반은 모두 원본 탓이다 — 5의 저장 전 검증은 쿠킹 버그 확인으로 남는다. 검증 오류
    // (CorruptData)는 위의 원본 검사처럼 InvalidArgument로 낸다.
    if (auto valid = ValidateClothValues(out, mesh.bones.bones.Size(), sourceLods.Size(), &invalid);
        !valid) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::InvalidSource,
                                   ErrorCode::InvalidArgument, invalid.index);
    }

    return Result<void>::Success();
}

void WriteClothKey(NuggetKeyWriter& writer, const SkeletalMesh& mesh,
                   Span<const uint32> sourceLods) noexcept {
    writer.WriteU32(ClothCookVersion);
    writer.WriteList(mesh.clothing.Size());
    for (usize index = 0; index < mesh.clothing.Size(); ++index) {
        const ClothingData& cloth = mesh.clothing[index];
        writer.WriteList(cloth.lods.Size());
        for (const ClothingLod& lod : cloth.lods) {
            ClothKeyVectors(writer, lod.simMesh.positions.View());
            ClothKeyVectors(writer, lod.simMesh.normals.View());
            writer.WriteList(lod.simMesh.indices.Size());
            for (const uint32 value : lod.simMesh.indices) {
                writer.WriteU32(value);
            }

            usize enabled = 0;
            for (const ClothWeightMap& map : lod.weightMaps) {
                enabled += map.enabled ? 1 : 0;
            }

            writer.WriteList(enabled);
            for (const ClothWeightMap& map : lod.weightMaps) {
                if (!map.enabled) {
                    continue;
                }

                writer.WriteU32(static_cast<uint32>(map.target));
                writer.WriteList(map.values.Size());
                for (const float value : map.values) {
                    writer.WriteF32(value);
                }
            }

            writer.WriteBool(lod.useMultipleInfluences);
            writer.WriteF32(lod.skinningKernelRadius);
            writer.WriteBool(lod.smoothTransition);
        }

        const ClothConfig& config = cloth.config;
        writer.WriteBool(config.useGeodesicDistance);
        writer.WriteF32(config.tetherStiffness.low);
        writer.WriteF32(config.tetherStiffness.high);
        writer.WriteBool(config.useSelfCollisionSpheres);
        writer.WriteF32(config.selfCollisionSphereRadius);
        writer.WriteF32(config.selfCollisionSphereRadiusCullMultiplier);
    }

    writer.WriteList(sourceLods.Size());
    for (const uint32 sourceLod : sourceLods) {
        // 원본 LOD가 하나도 없는 조립 메시도 LOD 0을 쿠킹한다.
        const Span<const SkeletalMeshClothBinding> bindings =
            sourceLod < mesh.sourceLods.Size() ? mesh.sourceLods[sourceLod].clothBindings.View()
                                               : Span<const SkeletalMeshClothBinding>{};
        writer.WriteList(bindings.Size());
        for (const SkeletalMeshClothBinding& binding : bindings) {
            writer.WriteU32(binding.section);
            writer.WriteU32(binding.dataIndex);
            writer.WriteU32(binding.clothLod);
        }
    }
}

Result<void> ComputeClothExpensive(const CookContext& context, ClothCookValues& values) noexcept {
    Allocator& scratch = *context.allocator;
    // 적중 판정의 part 2 읽기가 실패하면 퇴화 목록이 비거나 짧을 수 있다(codec이 먼저 비운다).
    values.mappingDegenerate.Clear();
    if (auto reserved = values.mappingDegenerate.TryReserve(values.cloths.Size()); !reserved) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    for (uint32 index = 0; index < values.cloths.Size(); ++index) {
        (void)values.mappingDegenerate.TryPushBack(false);
    }

    for (uint32 index = 0; index < values.cloths.Size(); ++index) {
        ClothingData& cloth = *values.cloths[index];
        for (usize lodIndex = 0; lodIndex < cloth.lods.Size(); ++lodIndex) {
            ClothingLod& lod = cloth.lods[lodIndex];
            ClothSimMesh& sim = lod.simMesh;
            lod.transitionUpSkinData.Clear();
            lod.transitionDownSkinData.Clear();
            if (auto built = BuildClothTethers(sim.positions.View(), sim.indices.View(),
                                               sim.weightMaps.View(), cloth.config, scratch,
                                               sim.euclideanTethers, sim.geodesicTethers);
                !built) {
                return ClothStageFail(context, AssetDiagnosticCode::InvalidSource, built.Error(),
                                      index);
            }

            if (auto built =
                    BuildClothSelfCollisionVertices(sim.positions.View(), sim.weightMaps.View(),
                                                    cloth.config, sim.selfCollisionVertices);
                !built) {
                return ClothStageFail(context, AssetDiagnosticCode::InvalidSource, built.Error(),
                                      index);
            }

            if (lodIndex > 0) {
                auto mapped = ClothTransition(sim, cloth.lods[lodIndex - 1].simMesh, scratch,
                                              lod.transitionUpSkinData);
                if (!mapped) {
                    return ClothStageFail(context, AssetDiagnosticCode::InvalidSource,
                                          mapped.Error(), index);
                }

                values.mappingDegenerate[index] =
                    values.mappingDegenerate[index] || mapped.Value().degenerate;
            }

            if (lodIndex + 1 < cloth.lods.Size()) {
                auto mapped = ClothTransition(sim, cloth.lods[lodIndex + 1].simMesh, scratch,
                                              lod.transitionDownSkinData);
                if (!mapped) {
                    return ClothStageFail(context, AssetDiagnosticCode::InvalidSource,
                                          mapped.Error(), index);
                }

                values.mappingDegenerate[index] =
                    values.mappingDegenerate[index] || mapped.Value().degenerate;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ReadClothPart(Span<const uint8> bytes, ClothCookValues& values) noexcept {
    if (values.cloths.IsEmpty()) {
        return bytes.IsEmpty() ? Result<void>::Success()
                               : Result<void>::Failure(ErrorCode::CorruptData);
    }

    return ReadClothCookedValues(bytes, values.targets.View(), values.mappingDegenerate);
}

Result<void> WriteClothPart(const ClothCookValues& values, Array<uint8>& out) noexcept {
    out.Clear();
    if (values.cloths.IsEmpty()) {
        return Result<void>::Success();
    }

    return WriteClothCookedValues(values.views.View(), values.mappingDegenerate.View(), out);
}

Result<void> BindClothSections(const CookContext& context,
                               Span<const SkeletalMeshClothBinding> bindings, uint32 cookedLod,
                               const StaticMeshBuildResult& built, ClothCookValues& values,
                               Array<Array<ClothRenderMapping>>& mappings,
                               Array<SkinnedClothSectionPack>& packs) noexcept {
    Allocator& scratch = *context.allocator;
    mappings.Clear();
    packs.Clear();
    if (!mappings.TryReserve(bindings.Size()) || !packs.TryReserve(bindings.Size())) {
        return mesh_cook::CookFail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
    }

    Array<uint32> sectionIndices(scratch);
    for (const SkeletalMeshClothBinding& binding : bindings) {
        if (binding.section >= built.sections.Size() ||
            built.sections[binding.section].triangleCount == 0) {
            return mesh_cook::CookFail(context, AssetDiagnosticCode::InvalidSetting,
                                       ErrorCode::InvalidArgument, cookedLod);
        }

        if (binding.dataIndex >= values.cloths.Size() ||
            binding.clothLod >= values.cloths[binding.dataIndex]->lods.Size()) {
            return mesh_cook::CookFail(context, AssetDiagnosticCode::InvalidSource,
                                       ErrorCode::InvalidArgument, cookedLod);
        }

        const ClothingLod& lod = values.cloths[binding.dataIndex]->lods[binding.clothLod];
        const MeshBuildSection& section = built.sections[binding.section];
        const usize first = section.minVertex;
        const usize count = usize{section.maxVertex} - section.minVertex + 1;
        // 섹션 index를 섹션 첫 정점 기준으로 옮긴다(CX1c가 섹션 정점의 연속·전용을 보장한다).
        sectionIndices.Clear();
        const usize indexCount = usize{section.triangleCount} * 3;
        if (auto reserved = sectionIndices.TryReserve(indexCount); !reserved) {
            return mesh_cook::CookFail(context, AssetDiagnosticCode::None, reserved.Error());
        }

        for (usize corner = 0; corner < indexCount; ++corner) {
            (void)sectionIndices.TryPushBack(built.indices[section.firstIndex + corner] -
                                             section.minVertex);
        }

        ClothMappingInput input;
        input.targetPositions = Span<const Vec3>(built.positions.Data() + first, count);
        input.targetNormals = Span<const Vec3>(built.normals.Data() + first, count);
        input.targetTangents = Span<const Vec3>(built.tangents.Data() + first, count);
        input.targetIndices = sectionIndices.View();
        input.sourcePositions = lod.simMesh.positions.View();
        input.sourceIndices = lod.simMesh.indices.View();
        if (const ClothTargetWeights* map =
                FindClothWeightMap(lod.simMesh.weightMaps.View(), ClothWeightTarget::MaxDistance)) {
            input.maxDistances = map->values.View();
        }

        input.smoothTransition = lod.smoothTransition;
        input.multipleInfluences = lod.useMultipleInfluences;
        input.kernelRadius = lod.skinningKernelRadius;
        // 입력 위반을 먼저 가른다. 그 뒤 매핑 함수의 InvalidArgument는 영향 다섯의 퇴화 원천
        // 삼각형뿐이다(8.9절 3).
        if (auto valid = ValidateClothMappingInput(input); !valid) {
            return mesh_cook::CookFail(context, AssetDiagnosticCode::InvalidSource, valid.Error(),
                                       binding.dataIndex);
        }

        Array<ClothRenderMapping> mapped(scratch);
        auto outcome = GenerateClothMeshToMeshMappings(input, scratch, mapped);
        if (!outcome) {
            return ClothStageFail(context, AssetDiagnosticCode::InvalidSetting, outcome.Error(),
                                  binding.dataIndex);
        }

        if (outcome.Value().degenerate) {
            values.mappingDegenerate[binding.dataIndex] = true;
        }

        (void)mappings.TryPushBack(Move(mapped));
    }

    // 바깥 배열이 다 자란 뒤 Span을 만든다(안쪽 배열의 저장소는 옮겨도 그대로다).
    for (usize index = 0; index < bindings.Size(); ++index) {
        const SkeletalMeshClothBinding& binding = bindings[index];
        SkinnedClothSectionPack pack;
        pack.section.sectionIndex = binding.section;
        pack.section.dataIndex = binding.dataIndex;
        pack.section.clothLod = binding.clothLod;
        pack.section.influenceCount =
            values.cloths[binding.dataIndex]->lods[binding.clothLod].useMultipleInfluences
                ? ClothRenderInfluencesMultiple
                : ClothRenderInfluencesSingle;
        pack.mappings = mappings[index].View();
        (void)packs.TryPushBack(pack);
    }

    return Result<void>::Success();
}

Result<void> ValidateClothValues(const ClothCookValues& values, usize boneCount, usize lodCount,
                                 MeshDiagnostic* failure) noexcept {
    if (auto valid = ValidateClothingSet(values.views.View(), failure); !valid) {
        return valid;
    }

    for (uint32 index = 0; index < values.cloths.Size(); ++index) {
        if (auto valid =
                ValidateClothingData(*values.cloths[index], index, boneCount, lodCount, failure);
            !valid) {
            return valid;
        }
    }

    return Result<void>::Success();
}

Result<void> SwapClothValues(SkeletalMesh& mesh, ClothCookValues& values) noexcept {
    // 크기가 다르면 아무 칸도 바꾸지 않는다(8.9절 6).
    if (mesh.clothing.Size() != values.cloths.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < values.cloths.Size(); ++index) {
        if (mesh.clothing[index].lods.Size() != values.cloths[index]->lods.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (usize index = 0; index < values.cloths.Size(); ++index) {
        ClothingData& object = mesh.clothing[index];
        ClothingData& cooked = *values.cloths[index];
        ClothSwapField(object.lodMap, cooked.lodMap);
        ClothSwapField(object.usedBoneIndices, cooked.usedBoneIndices);
        ClothSwapField(object.referenceBoneIndex, cooked.referenceBoneIndex);
        for (usize lodIndex = 0; lodIndex < cooked.lods.Size(); ++lodIndex) {
            ClothingLod& left = object.lods[lodIndex];
            ClothingLod& right = cooked.lods[lodIndex];
            ClothSwapField(left.simMesh.weightMaps, right.simMesh.weightMaps);
            ClothSwapField(left.simMesh.boneData, right.simMesh.boneData);
            ClothSwapField(left.simMesh.selfCollisionVertices, right.simMesh.selfCollisionVertices);
            ClothSwapField(left.simMesh.euclideanTethers.tethers,
                           right.simMesh.euclideanTethers.tethers);
            ClothSwapField(left.simMesh.euclideanTethers.batchStarts,
                           right.simMesh.euclideanTethers.batchStarts);
            ClothSwapField(left.simMesh.geodesicTethers.tethers,
                           right.simMesh.geodesicTethers.tethers);
            ClothSwapField(left.simMesh.geodesicTethers.batchStarts,
                           right.simMesh.geodesicTethers.batchStarts);
            ClothSwapField(left.simMesh.fixedVertexCount, right.simMesh.fixedVertexCount);
            ClothSwapField(left.transitionUpSkinData, right.transitionUpSkinData);
            ClothSwapField(left.transitionDownSkinData, right.transitionDownSkinData);
        }
    }

    return Result<void>::Success();
}

Result<void> ReportClothWarnings(const CookContext& context,
                                 const ClothCookValues& values) noexcept {
    for (uint32 index = 0; index < values.cloths.Size(); ++index) {
        for (const MeshCookWarning& warning : values.warnings) {
            if (warning.lod != index) {
                continue;
            }

            if (auto warned = mesh_cook::CookWarn(context, warning.code, index); !warned) {
                return warned;
            }
        }

        if (values.mappingDegenerate[index]) {
            if (auto warned = mesh_cook::CookWarn(
                    context, AssetDiagnosticCode::ClothMappingDegenerate, index);
                !warned) {
                return warned;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace skeletal_mesh_cloth_cook
} // namespace rocks
