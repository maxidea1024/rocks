#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshTools/SkinnedMeshBuilder.h>
#include <Platform/Memory.h>

// 스킨 메시 축소·본 제거 시험이 쓰는 격자 빌드 결과와
// 견주기다(Docs/Design/MeshAnimationAssets 6.8.5절).
namespace rocks::skin_grid_test {

inline constexpr float CellSize = 10.0f;

// 만들 격자다.
struct SkinGrid {
    uint32 cells = 16;
    // 아래에서 위로 차례로 나누는 섹션 수다(cells를 나눈다). 섹션마다 정점을 따로 둔다.
    uint32 sections = 1;
    // 물결 높이다(0이면 평면).
    float wave = 1.7f;
    // 왼쪽에서 오른쪽으로 놓인 본 수와 정점마다의 영향 수다.
    uint32 bones = 4;
    uint32 influences = 2;
    // 섹션 k는 본 번호에 k × sectionBoneStep을 더한다.
    uint32 sectionBoneStep = 0;
    bool high = false;
};

inline uint32 BoneOfColumn(const SkinGrid& grid, uint32 x) noexcept {
    return math::Min(x * grid.bones / grid.cells, grid.bones - 1);
}

// 열 x의 영향이다. 첫 영향이 가장 크고, 나머지는 이어지는 본에 고르게 나눈다.
inline bool AppendInfluences(const SkinGrid& grid, uint32 firstBone, uint32 slots, uint16 total,
                             Array<BoneInfluence>& out) noexcept {
    const uint32 share = total / (grid.influences + 1);
    for (uint32 slot = 0; slot < slots; ++slot) {
        BoneInfluence influence;
        if (slot < grid.influences) {
            influence.boneIndex = static_cast<uint16>(firstBone + slot);
            influence.weight =
                static_cast<uint16>(slot == 0 ? total - share * (grid.influences - 1) : share);
        }

        if (!out.TryPushBack(influence)) {
            return false;
        }
    }

    return true;
}

// 격자를 만든다. morph target 0은 모든 정점에 있고 위치 변화량의 x가 정점 번호다(어느 정점에서
// 왔는지 찾는 데 쓴다). morph target 1은 오른쪽 반에만 있다. 프로필 0은 본 순서가 거꾸로다.
inline bool MakeSkinGrid(const SkinGrid& grid, SkinnedMeshBuildResult& out) noexcept {
    StaticMeshBuildResult& mesh = out.mesh;
    Allocator& allocator = out.influences.GetAllocator();
    const uint32 side = grid.cells + 1;
    const uint32 rows = grid.cells / grid.sections;
    const uint32 boneCount =
        grid.bones + grid.influences - 1 + grid.sectionBoneStep * (grid.sections - 1);
    out.influencesPerVertex = grid.influences <= MeshCookedInfluencesLow ? MeshCookedInfluencesLow
                                                                         : MeshCookedInfluencesHigh;
    out.weightTotal = grid.high ? BoneWeightTotal : SkinWeightTotal8;
    mesh.texCoordChannels = 1;
    SkinWeightProfileBuild profile(allocator);
    profile.sourceAttribute = 7;
    MorphTargetBuild everywhere(allocator);
    everywhere.positionAttribute = 11;
    MorphTargetBuild half(allocator);
    half.positionAttribute = 12;
    half.normalAttribute = 13;
    for (uint32 section = 0; section < grid.sections; ++section) {
        const uint32 firstVertex = mesh.VertexCount();
        const uint32 boneBase = section * grid.sectionBoneStep;
        MeshBuildSection range;
        range.materialIndex = section + 3;
        range.castShadow = section != 1;
        range.firstIndex = static_cast<uint32>(mesh.indices.Size());
        for (uint32 y = section * rows; y <= (section + 1) * rows; ++y) {
            for (uint32 x = 0; x < side; ++x) {
                const uint32 vertex = mesh.VertexCount();
                const float height = grid.wave * static_cast<float>((x * 7 + y * 13) % 5);
                const uint32 bone = BoneOfColumn(grid, x);
                MorphTargetDelta delta;
                delta.vertex = vertex;
                delta.positionDelta = Vec3(static_cast<float>(vertex), 0.0f, 0.0f);
                delta.normalDelta = Vec3(0.0f, static_cast<float>(x), 0.0f);
                if (!mesh.positions.TryPushBack(Vec3(static_cast<float>(x) * CellSize,
                                                     static_cast<float>(y) * CellSize, height)) ||
                    !mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)) ||
                    !mesh.tangents.TryPushBack(Vec3(1.0f, 0.0f, 0.0f)) ||
                    !mesh.binormalSigns.TryPushBack(1.0f) ||
                    !mesh.texCoords.TryPushBack(
                        Vec2(static_cast<float>(x) / static_cast<float>(grid.cells),
                             static_cast<float>(y) / static_cast<float>(grid.cells))) ||
                    !mesh.colors.TryPushBack(Vec4(0.5f, 0.25f, 0.5f, 1.0f)) ||
                    !AppendInfluences(grid, boneBase + bone, out.influencesPerVertex,
                                      out.weightTotal, out.influences) ||
                    !AppendInfluences(grid, boneBase + grid.bones - 1 - bone,
                                      out.influencesPerVertex, out.weightTotal,
                                      profile.influences) ||
                    !everywhere.deltas.TryPushBack(delta) ||
                    (x * 2 > grid.cells && !half.deltas.TryPushBack(delta))) {
                    return false;
                }
            }
        }

        for (uint32 y = 0; y < rows; ++y) {
            for (uint32 x = 0; x < grid.cells; ++x) {
                const uint32 corner = firstVertex + y * side + x;
                const uint32 quad[6] = {corner,     corner + 1,        corner + side,
                                        corner + 1, corner + side + 1, corner + side};
                for (const uint32 index : quad) {
                    if (!mesh.indices.TryPushBack(index)) {
                        return false;
                    }
                }
            }
        }

        range.triangleCount = (static_cast<uint32>(mesh.indices.Size()) - range.firstIndex) / 3;
        range.minVertex = firstVertex;
        range.maxVertex = mesh.VertexCount() - 1;
        if (!mesh.sections.TryPushBack(range)) {
            return false;
        }
    }

    for (uint32 bone = 0; bone < boneCount; ++bone) {
        if (!out.boneMap.TryPushBack(static_cast<uint16>(bone)) ||
            !out.requiredBones.TryPushBack(static_cast<uint16>(bone)) ||
            !out.inverseBindMatrices.TryPushBack(Mat4d::Identity())) {
            return false;
        }
    }

    return out.profiles.TryPushBack(Move(profile)).IsOk() &&
           out.morphTargets.TryPushBack(Move(everywhere)).IsOk() &&
           out.morphTargets.TryPushBack(Move(half)).IsOk();
}

inline uint32 Triangles(const SkinnedMeshBuildResult& skin) noexcept {
    return static_cast<uint32>(skin.mesh.indices.Size() / 3);
}

// 정점의 영향 k다(본은 메시 본 번호).
inline BoneInfluence InfluenceAt(const SkinnedMeshBuildResult& skin,
                                 const Array<BoneInfluence>& all, uint32 vertex,
                                 uint32 slot) noexcept {
    BoneInfluence influence = all[static_cast<usize>(vertex) * skin.influencesPerVertex + slot];
    if (influence.weight != 0) {
        influence.boneIndex = skin.boneMap[influence.boneIndex];
    }

    return influence;
}

// 두 정점의 영향이 같은지다(칸 수가 달라도 견준다).
inline bool SameVertexSkin(const SkinnedMeshBuildResult& a, const Array<BoneInfluence>& allA,
                           uint32 vertexA, const SkinnedMeshBuildResult& b,
                           const Array<BoneInfluence>& allB, uint32 vertexB) noexcept {
    for (uint32 slot = 0; slot < MeshCookedInfluencesHigh; ++slot) {
        const BoneInfluence left =
            slot < a.influencesPerVertex ? InfluenceAt(a, allA, vertexA, slot) : BoneInfluence{};
        const BoneInfluence right =
            slot < b.influencesPerVertex ? InfluenceAt(b, allB, vertexB, slot) : BoneInfluence{};
        if (left.weight != right.weight ||
            (left.weight != 0 && left.boneIndex != right.boneIndex)) {
            return false;
        }
    }

    return true;
}

// 영향 배열이 바른지다: 합, 내림차순, bone map 안, 빈 칸.
inline bool ValidSkinArray(const SkinnedMeshBuildResult& skin, const Array<BoneInfluence>& all,
                           Array<uint8>& used) noexcept {
    if (all.Size() != skin.mesh.positions.Size() * skin.influencesPerVertex) {
        return false;
    }

    for (usize first = 0; first < all.Size(); first += skin.influencesPerVertex) {
        uint32 total = 0;
        for (uint32 slot = 0; slot < skin.influencesPerVertex; ++slot) {
            const BoneInfluence& influence = all[first + slot];
            if (influence.boneIndex >= skin.boneMap.Size() ||
                (slot != 0 && influence.weight > all[first + slot - 1].weight)) {
                return false;
            }

            if (influence.weight != 0) {
                used[influence.boneIndex] = 1;
            }

            total += influence.weight;
        }

        if (total != skin.weightTotal) {
            return false;
        }
    }

    return true;
}

// 스킨 결과의 배열이 서로 맞는지다. 섹션은 정점을 이어서 따로 쓰고(6.5절 18), bone map은 쓰는 본만
// 오름차순이고, morph는 정점 차례다.
inline bool IsConsistent(const SkinnedMeshBuildResult& skin) noexcept {
    const StaticMeshBuildResult& mesh = skin.mesh;
    const usize vertices = mesh.positions.Size();
    if (mesh.normals.Size() != vertices || mesh.tangents.Size() != vertices ||
        mesh.binormalSigns.Size() != vertices ||
        mesh.texCoords.Size() != vertices * mesh.texCoordChannels ||
        (!mesh.colors.IsEmpty() && mesh.colors.Size() != vertices)) {
        return false;
    }

    uint32 nextIndex = 0;
    uint32 nextVertex = 0;
    for (const MeshBuildSection& section : mesh.sections) {
        if (section.triangleCount == 0) {
            if (section.firstIndex != 0 || section.minVertex != 0 || section.maxVertex != 0) {
                return false;
            }

            continue;
        }

        if (section.firstIndex != nextIndex || section.minVertex != nextVertex) {
            return false;
        }

        nextIndex += section.triangleCount * 3;
        nextVertex = section.maxVertex + 1;
        for (uint32 index = section.firstIndex; index < nextIndex; ++index) {
            if (mesh.indices[index] < section.minVertex ||
                mesh.indices[index] > section.maxVertex) {
                return false;
            }
        }
    }

    if (nextIndex != mesh.indices.Size() || nextVertex != vertices) {
        return false;
    }

    Array<uint8> used(skin.boneMap.GetAllocator());
    if (!used.TryResize(skin.boneMap.Size()) || !ValidSkinArray(skin, skin.influences, used)) {
        return false;
    }

    for (const SkinWeightProfileBuild& profile : skin.profiles) {
        if (!ValidSkinArray(skin, profile.influences, used)) {
            return false;
        }
    }

    for (usize bone = 0; bone < used.Size(); ++bone) {
        if (used[bone] == 0 || (bone != 0 && skin.boneMap[bone] <= skin.boneMap[bone - 1])) {
            return false;
        }
    }

    for (const MorphTargetBuild& morph : skin.morphTargets) {
        for (usize index = 0; index < morph.deltas.Size(); ++index) {
            if (morph.deltas[index].vertex >= vertices ||
                (index != 0 && morph.deltas[index].vertex <= morph.deltas[index - 1].vertex)) {
                return false;
            }
        }
    }

    return true;
}

template <class T>
bool SameArray(const Array<T>& a, const Array<T>& b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size() * sizeof(T));
}

inline bool SameShape(const StaticMeshBuildResult& a, const StaticMeshBuildResult& b) noexcept {
    return SameArray(a.positions, b.positions) && SameArray(a.normals, b.normals) &&
           SameArray(a.tangents, b.tangents) && SameArray(a.binormalSigns, b.binormalSigns) &&
           SameArray(a.texCoords, b.texCoords) && SameArray(a.colors, b.colors) &&
           SameArray(a.indices, b.indices) && a.sections.Size() == b.sections.Size() &&
           a.maxDeviation == b.maxDeviation;
}

inline bool SameSkins(const SkinnedMeshBuildResult& a, const SkinnedMeshBuildResult& b) noexcept {
    if (!SameArray(a.influences, b.influences) || !SameArray(a.boneMap, b.boneMap) ||
        !SameArray(a.requiredBones, b.requiredBones) || a.weightTotal != b.weightTotal ||
        a.influencesPerVertex != b.influencesPerVertex || a.profiles.Size() != b.profiles.Size() ||
        a.morphTargets.Size() != b.morphTargets.Size()) {
        return false;
    }

    for (usize index = 0; index < a.profiles.Size(); ++index) {
        if (!SameArray(a.profiles[index].influences, b.profiles[index].influences)) {
            return false;
        }
    }

    for (usize index = 0; index < a.morphTargets.Size(); ++index) {
        if (!SameArray(a.morphTargets[index].deltas, b.morphTargets[index].deltas)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::skin_grid_test
