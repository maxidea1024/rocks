#pragma once

#include "PlantBoxTree.h"

#include <PlantGraphTools/Growth/PlantLightField.h>

namespace rocks::plant {

// 빛을 가리는 것들이다(Docs/Design/Foliage 16.4절). 마디가 먼저이고 메시가 그다음이다.
class PlantLightField::Scene {
public:
    explicit Scene(Allocator& allocator) noexcept
        : segments_(allocator), meshes_(allocator), tree_(allocator), allocator_(allocator) {
    }

    Result<void> Build(Span<const PlantShadowSegment> segments,
                       Span<const PlantShadowMesh> meshes) noexcept;

    struct Hit {
        bool found = false;
        Vec3d position;
        // 광선이 온 쪽을 보는 단위 벡터다.
        Vec3d normal;
    };

    // origin에서 단위 벡터 direction 쪽으로 처음 맞는 것이다. branch의 것은 지나친다. 거리가 같으면
    // 먼저 넣은 것이다. 메시의 면이 origin에서 resting(cm) 안에 있으면 origin은 그 면의 앞쪽에 놓인
    // 것이다: 앞쪽으로 나가는 광선은 그 면을 맞지 않는다.
    Hit Cast(const Vec3d& origin, const Vec3d& direction, uint32 branch,
             double resting) const noexcept;

private:
    struct Segment {
        Vec3d start;
        Vec3d axis;
        double length = 0.0;
        double radius = 0.0;
        uint32 branch = 0;
    };

    // 월드의 점 p는 메시에서 (Dot(rows[i], p − origin))이다.
    struct Mesh {
        const PlantMesh* mesh = nullptr;
        Vec3d rows[3];
        Vec3d origin;
        uint32 branch = 0;
    };

    Result<void> AddSegments(Span<const PlantShadowSegment> segments,
                             Array<PlantBox>& boxes) noexcept;
    Result<void> AddMeshes(Span<const PlantShadowMesh> meshes, Array<PlantBox>& boxes) noexcept;

    Array<Segment> segments_;
    Array<Mesh> meshes_;
    PlantBoxTree tree_;
    Allocator& allocator_;
};

} // namespace rocks::plant
