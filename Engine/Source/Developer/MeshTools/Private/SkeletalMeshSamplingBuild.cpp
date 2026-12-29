#include <MeshTools/SkeletalMeshSamplingBuild.h>

#include <Animation/BoneHierarchy.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/WeightedAliasTable.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>

#include "MeshAliasTableCopy.h"
#include "MeshCookCommon.h"

// 스킨 메시 표본 표·영역 만들기다(Docs/Design/Plume/09-DataPorts/09.21.7-Pu8g4Foundation.ko.md).
namespace rocks {

namespace {

// 삼각형 하나의 넓이다(bind 위치 — 정적 메시 표와 같은 식).
float SkinnedTriangleArea(const SkinnedMeshLodVertices& lod, usize triangle) noexcept {
    const usize first = triangle * 3;
    const Vec3 p0 = lod.Position(lod.Index(first));
    const Vec3 p1 = lod.Position(lod.Index(first + 1));
    const Vec3 p2 = lod.Position(lod.Index(first + 2));
    return Cross(p1 - p0, p2 - p0).Length() * 0.5f;
}

// weights로 표를 만들어 out에 옮긴다(넘치면 Build가 InvalidArgument).
Result<void> BuildTable(Span<const float> weights, Allocator& scratch,
                        MeshAliasTableData& out) noexcept {
    math::WeightedAliasTable table(scratch);
    if (auto built = table.Build(weights); !built) {
        return built;
    }

    return mesh_alias_table::CopyTable(table, out);
}

// 뼈 필터 판정 집합이다(UE GetFilteredBones — 필터가 없으면 모두 포함).
struct SkinnedBoneSets {
    explicit SkinnedBoneSets(Allocator& allocator) noexcept
        : included(allocator), excluded(allocator) {
    }

    Array<bool> included;
    Array<bool> excluded;
};

// bone이 ancestor이거나 그 자손인지다(UE GetDepthBetweenBones != INDEX_NONE).
bool IsSelfOrDescendant(const BoneHierarchy& bones, int32 bone, int32 ancestor) noexcept {
    // 검증한 계층은 부모가 앞이라 길이는 뼈 수를 넘지 않는다.
    for (usize steps = 0; bone >= 0 && steps <= bones.bones.Size(); ++steps) {
        if (bone == ancestor) {
            return true;
        }

        bone = bones.bones[static_cast<usize>(bone)].parentIndex;
    }

    return false;
}

Result<void> BuildBoneSets(const SkeletalMesh& mesh, const SkeletalMeshSamplingRegion& region,
                           SkinnedBoneSets& sets, bool& missingFilter) noexcept {
    const BoneHierarchy& bones = mesh.bones;
    const usize boneCount = bones.bones.Size();
    if (auto sized = sets.included.TryResize(boneCount); !sized) {
        return sized;
    }

    if (auto sized = sets.excluded.TryResize(boneCount); !sized) {
        return sized;
    }

    if (region.boneFilters.IsEmpty()) {
        for (bool& included : sets.included) {
            included = true;
        }
    }

    for (const SkeletalMeshSamplingBoneFilter& filter : region.boneFilters) {
        const int32 found = FindBoneIndex(bones, filter.boneName);
        if (found < 0) {
            missingFilter = true;
            continue;
        }

        Array<bool>& target = filter.includeOrExclude ? sets.included : sets.excluded;
        if (!filter.applyToChildren) {
            target[static_cast<usize>(found)] = true;
            continue;
        }

        for (usize bone = 0; bone < boneCount; ++bone) {
            if (IsSelfOrDescendant(bones, static_cast<int32>(bone), found)) {
                target[bone] = true;
            }
        }
    }

    return Result<void>::Success();
}

// 정점 유효다(UE VertIsValid — 무게가 0보다 큰 칸만 본다, PUD368 (a)).
bool IsRegionVertex(const SkinnedMeshLodVertices& lod, const SkinnedBoneSets& sets,
                    uint32 vertex) noexcept {
    const Span<const uint16> boneMap = lod.BoneMap();
    for (uint32 slot = 0; slot < lod.InfluenceSlots(); ++slot) {
        const SkinInfluence influence = lod.Influence(vertex, slot);
        if (!(influence.weight > 0.0f)) {
            continue;
        }

        const usize bone = boneMap[influence.boneMapIndex];
        if (sets.included[bone] && !sets.excluded[bone]) {
            return true;
        }
    }

    return false;
}

// 섹션 머티리얼이 필터를 지나는지다(UE IsMaterialAllowed — 필터가 없으면 모두).
bool IsRegionMaterial(const SkeletalMesh& mesh, const SkeletalMeshSamplingRegion& region,
                      uint32 materialIndex) noexcept {
    if (region.materialFilters.IsEmpty()) {
        return true;
    }

    const Name slot = materialIndex < mesh.materialSlots.Size()
                          ? mesh.materialSlots[materialIndex].slotName
                          : Name{};
    for (const SkeletalMeshSamplingMaterialFilter& filter : region.materialFilters) {
        if (filter.materialName == slot) {
            return true;
        }
    }

    return false;
}

// 영역 하나의 삼각형·정점을 모으고 표를 만든다(UE GetRegionValidData·BuildRegions).
Result<void> BuildRegion(const SkeletalMesh& mesh, const SkeletalMeshSamplingRegion& region,
                         const SkinnedMeshLodVertices& lod, Allocator& scratch,
                         SkeletalMeshRegionSampling& out, bool& missingFilter) noexcept {
    SkinnedBoneSets sets(scratch);
    if (auto built = BuildBoneSets(mesh, region, sets, missingFilter); !built) {
        return built;
    }

    // 정점 유효를 한 번씩만 센다(섹션 정점 범위와 삼각형이 같은 정점을 여러 번 본다).
    Array<uint8> validity(scratch);
    if (auto sized = validity.TryResize(lod.VertexCount()); !sized) {
        return sized;
    }

    const auto isValid = [&](uint32 vertex) noexcept {
        if (validity[vertex] == 0) {
            validity[vertex] = IsRegionVertex(lod, sets, vertex) ? 1 : 2;
        }

        return validity[vertex] == 1;
    };

    Array<bool> addedVertex(scratch);
    if (auto sized = addedVertex.TryResize(lod.VertexCount()); !sized) {
        return sized;
    }

    for (const MeshRenderSection& section : lod.Sections()) {
        if (section.triangleCount == 0 || !IsRegionMaterial(mesh, region, section.materialIndex)) {
            continue;
        }

        const usize firstTriangle = section.firstIndex / 3;
        for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
            const usize index = firstTriangle + triangle;
            const usize first = index * 3;
            if (isValid(lod.Index(first)) || isValid(lod.Index(first + 1)) ||
                isValid(lod.Index(first + 2))) {
                if (auto pushed = out.triangles.TryPushBack(static_cast<int32>(index)); !pushed) {
                    return pushed;
                }
            }
        }

        for (uint32 vertex = section.minVertex; vertex <= section.maxVertex; ++vertex) {
            if (isValid(vertex)) {
                addedVertex[vertex] = true;
            }
        }
    }

    // 정점은 섹션 범위가 겹쳐도 한 번만, 오름차순이다(UE는 섹션 범위가 겹치지 않아 같은 값).
    for (uint32 vertex = 0; vertex < lod.VertexCount(); ++vertex) {
        if (addedVertex[vertex]) {
            if (auto pushed = out.vertices.TryPushBack(static_cast<int32>(vertex)); !pushed) {
                return pushed;
            }
        }
    }

    if (!region.supportUniformlyDistributedSampling || out.triangles.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<float> weights(scratch);
    if (auto reserved = weights.TryReserve(out.triangles.Size()); !reserved) {
        return reserved;
    }

    for (const int32 triangle : out.triangles) {
        (void)weights.TryPushBack(SkinnedTriangleArea(lod, static_cast<usize>(triangle)));
    }

    return BuildTable(weights.View(), scratch, out.areaWeighted);
}

Result<void> BuildSampling(const SkeletalMesh& mesh, Span<const uint32> sourceLods,
                           Span<const Span<const uint8>> lodBytes,
                           Span<const ClothingData* const> clothing, Allocator& scratch,
                           SkeletalMeshRenderData& renderData,
                           Array<uint32>& warnedRegions) noexcept {
    const usize lodCount = renderData.lods.Size();
    const usize boneCount = mesh.bones.bones.Size();

    // 1. LOD 전체 표(원본 LOD flag가 참인 LOD만 — UE BuildWholeMesh).
    for (usize index = 0; index < lodCount; ++index) {
        const uint32 source = sourceLods[index];
        if (source >= mesh.sourceLods.Size() ||
            !mesh.sourceLods[source].supportUniformlyDistributedSampling) {
            continue;
        }

        auto lod = SkinnedMeshLodVertices::Open(renderData, boneCount, clothing,
                                                static_cast<uint32>(index), lodBytes[index]);
        if (!lod) {
            // 정점·index가 없는 LOD는 표가 없다.
            if (lod.Error() == ErrorCode::Unsupported) {
                continue;
            }

            return Result<void>::Failure(lod.Error());
        }

        const usize triangles = lod.Value().IndexCount() / 3;
        Array<float> weights(scratch);
        if (auto reserved = weights.TryReserve(triangles); !reserved) {
            return reserved;
        }

        for (usize triangle = 0; triangle < triangles; ++triangle) {
            (void)weights.TryPushBack(SkinnedTriangleArea(lod.Value(), triangle));
        }

        if (auto built =
                BuildTable(weights.View(), scratch, renderData.lods[index].areaWeightedSampling);
            !built) {
            return built;
        }
    }

    // 2. 영역(메시 영역 차례 — UE BuildRegions).
    Allocator& allocator = renderData.samplingRegions.GetAllocator();
    if (auto reserved = renderData.samplingRegions.TryReserve(mesh.samplingRegions.Size());
        !reserved) {
        return reserved;
    }

    for (usize regionIndex = 0; regionIndex < mesh.samplingRegions.Size(); ++regionIndex) {
        const SkeletalMeshSamplingRegion& region = mesh.samplingRegions[regionIndex];
        SkeletalMeshRegionSampling out(allocator);
        const auto warn = [&]() noexcept {
            return warnedRegions.TryPushBack(static_cast<uint32>(regionIndex));
        };

        // 렌더 LOD: −1은 마지막, 그 밖은 원본 번호를 옮긴다(빠진 원본은 그 뒤 첫 렌더 LOD).
        int32 render = -1;
        if (lodCount != 0) {
            if (region.lodIndex == -1) {
                render = static_cast<int32>(lodCount - 1);
            } else if (region.lodIndex >= 0 &&
                       static_cast<usize>(region.lodIndex) < mesh.sourceLods.Size()) {
                render = mesh_cook::MapLod(sourceLods, region.lodIndex);
            } else if (auto warned = warn(); !warned) {
                return warned;
            }
        }

        // byte 없는 LOD(정점 없이 쿠킹)는 고를 삼각형이 없다 — 빈 영역(LOD −1)으로 둔다(검증은
        // data 없는 LOD를 가리키는 영역을 거절한다).
        if (render >= 0 && renderData.lods[static_cast<usize>(render)].data.IsEmpty()) {
            render = -1;
        }

        if (render >= 0) {
            auto lod = SkinnedMeshLodVertices::Open(renderData, boneCount, clothing,
                                                    static_cast<uint32>(render),
                                                    lodBytes[static_cast<usize>(render)]);
            if (!lod && lod.Error() != ErrorCode::Unsupported) {
                return Result<void>::Failure(lod.Error());
            }

            out.lod = render;
            if (lod) {
                out.lodTriangleCount = static_cast<uint32>(lod.Value().IndexCount() / 3);
                bool missingFilter = false;
                if (auto built =
                        BuildRegion(mesh, region, lod.Value(), scratch, out, missingFilter);
                    !built) {
                    return built;
                }

                if (missingFilter) {
                    if (auto warned = warn(); !warned) {
                        return warned;
                    }
                }
            }
        }

        (void)renderData.samplingRegions.TryPushBack(Move(out));
    }

    return Result<void>::Success();
}

// 표와 영역을 비운다(실패 뒤).
void ClearSampling(SkeletalMeshRenderData& renderData) noexcept {
    for (SkinnedRenderLod& lod : renderData.lods) {
        mesh_alias_table::ClearTable(lod.areaWeightedSampling);
    }

    renderData.samplingRegions.Clear();
}

} // namespace

Result<void> BuildSkeletalMeshSampling(const SkeletalMesh& mesh, Span<const uint32> sourceLods,
                                       Span<const Span<const uint8>> lodBytes,
                                       Span<const ClothingData* const> clothing, Allocator& scratch,
                                       SkeletalMeshRenderData& renderData,
                                       Array<uint32>& warnedRegions) noexcept {
    ClearSampling(renderData);
    if (sourceLods.Size() != renderData.lods.Size() || lodBytes.Size() != renderData.lods.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> built =
        BuildSampling(mesh, sourceLods, lodBytes, clothing, scratch, renderData, warnedRegions);
    if (!built) {
        ClearSampling(renderData);
    }

    return built;
}

} // namespace rocks
