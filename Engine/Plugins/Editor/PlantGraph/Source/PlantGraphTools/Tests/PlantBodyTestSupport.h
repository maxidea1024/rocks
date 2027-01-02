// 줄기 메시 시험이 함께 쓰는 것이다(Docs/Design/Foliage 17.10절).
#pragma once

#include "PlantSkeletonTestSupport.h"

#include <PlantGraphTools/Body/PlantBodyBuilding.h>

namespace rocks::test::plant_body {

using namespace rocks::plant;
using namespace plant_skeleton;

// 곧은 줄기다: 높이 100cm마다 점이 있고 굵기는 고르다.
inline void BuildPole(PlantSkeleton& skeleton, uint32 count, float radius = 2.0f) noexcept {
    Array<uint32> points(TestAllocator());
    for (uint32 at = 0; at < count; ++at) {
        const float height = 100.0f * static_cast<float>(at);
        (void)points.TryPushBack(AddPoint(skeleton, Vec3(0.0f, 0.0f, height), radius, height));
    }

    AddBranch(skeleton, 1, 0, 1, 1, points.View());
}

// 굵기가 없는 아주 긴 줄기를 더한다. 마디의 간격은 가장 긴 가지에서 나오므로 나머지 가지의 마디가
// 나뉘지 않는다. 메시에는 나오지 않는다.
inline void KeepSectionsWhole(PlantSkeleton& skeleton) noexcept {
    const uint32 points[] = {AddPoint(skeleton, Vec3(), 0.0f, 0.0f),
                             AddPoint(skeleton, Vec3(), 0.0f, 1.0e6f)};
    AddBranch(skeleton, 99, 0, 99, 1, points);
}

// 모든 점에 성장 자료를 준다. 세대와 나이는 가지의 것이다.
inline void AddGrowth(PlantSkeleton& skeleton) noexcept {
    (void)skeleton.growth.TryResize(skeleton.points.Size());
    for (const PlantBranch& branch : skeleton.branches) {
        const Span<const uint32> points = skeleton.PointsOf(branch);
        for (usize at = branch.IsTrunk() ? 0 : 1; at < points.Size(); ++at) {
            PlantBudDevelopment& development = skeleton.growth[points[at]].development;
            development.generation = static_cast<int32>(branch.generation);
            development.branchAge = 10 - static_cast<int32>(branch.generation);
        }
    }
}

// 점을 가장 적게 더하는 설정이다.
inline PlantMeshBuilderSettings PlainSettings() noexcept {
    PlantMeshBuilderSettings settings(TestAllocator());
    settings.details.skeletonResolution = 1;
    return settings;
}

inline bool IsValidSkeleton(const PlantSkeleton& skeleton) noexcept {
    PlantSkeletonTree tree(TestAllocator());
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    return static_cast<bool>(tree.Build(skeleton, fault));
}

inline bool IsSameMesh(const PlantTrunkMesh& left, const PlantTrunkMesh& right) noexcept {
    return left.vertices == right.vertices && left.indices == right.indices &&
           left.parts == right.parts;
}

// 삼각형의 색인이 그 가지의 정점 안에 있고, 겹치지 않고, 넓이가 있는지다.
inline bool HasGoodTriangles(const PlantTrunkMesh& mesh) noexcept {
    for (const PlantTrunkPart& part : mesh.parts) {
        for (usize at = part.firstIndex; at < part.firstIndex + part.indexCount; at += 3) {
            Vec3 corners[3];
            for (usize corner = 0; corner < 3; ++corner) {
                const uint32 vertex = mesh.indices[at + corner];
                if (vertex < part.firstVertex || vertex >= part.firstVertex + part.vertexCount) {
                    return false;
                }

                corners[corner] = mesh.vertices[vertex].position;
            }

            if (Cross(corners[1] - corners[0], corners[2] - corners[0]).Length() <= 0.0f) {
                return false;
            }
        }
    }

    return true;
}

// 가지의 마지막 고리의 첫 정점이다. 끝을 막지 않은 메시에 쓴다.
inline const PlantTrunkVertex& FirstVertexOfPoint(const PlantBody& body, usize branch,
                                                  uint32 point) noexcept {
    const PlantTrunkPart& part = body.mesh.parts[branch];
    usize at = part.firstVertex;
    while (at + 1 < part.firstVertex + part.vertexCount && body.mesh.vertices[at].point != point) {
        ++at;
    }

    return body.mesh.vertices[at];
}

} // namespace rocks::test::plant_body
