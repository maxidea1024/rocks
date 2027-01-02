#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct FoliageNormalSampling;
class TerrainInfo;
class TerrainWorldSubsystem;
class World;

// 지형 하나의 땅을 물리 없이 묻는다(Docs/Design/Foliage 12.6절). 물리 광선은 편집기에서 숨긴 지형과
// 충돌을 끈 지형을 지나가고, 충돌은 보이는 땅보다 거칠 수 있다. "지형 공간"은 x와 y가 정점의
// 좌표이고 z가 높이(cm, 지형의 배율 앞)인 공간이다.
//
// 사용 예:
//   const Optional<FoliageTerrainGround> ground = FoliageTerrainGround::Find(world, terrain);
//   if (const Optional<Vec3d> local = ground->LocalOf(foot)) {
//       const Optional<Vec3d> surface = ground->SurfaceAt(*local); // 월드의 자리
//   }
//
// 수명: 지형을 고치기 전까지만 쓴다. 스레드: World의 게임 스레드 전용이다.
class FoliageTerrainGround {
public:
    // 지형이 없거나 배율이 0이면 비어 있다.
    static Optional<FoliageTerrainGround> Find(World& world, const Guid& terrain) noexcept;

    // 월드의 자리를 지형 공간으로 바꾼다. 유한하지 않으면 비어 있다.
    Optional<Vec3d> LocalOf(const Vec3d& position) const noexcept;

    // 지형 공간의 자리가 든 칸의 번호다.
    IntVec2 KeyAt(const Vec3d& local) const noexcept;

    // 자리의 충돌 컴포넌트다. 지형의 바깥 테두리에 선 자리는 안쪽 컴포넌트다. 없으면 null이다.
    ObjectHandle ComponentAt(const Vec3d& local) const noexcept;

    // 자리의 땅(월드)이다. 지형의 위쪽 축을 따라 찾는다. 구멍도 막힌 것처럼 답한다. 읽은 높이가
    // 없으면 비어 있다.
    Optional<Vec3d> SurfaceAt(const Vec3d& local) const noexcept;

    // SurfaceAt이 준 자리가 구멍인지다.
    bool IsHole(const Vec3d& surface) const noexcept;

    // SurfaceAt이 준 자리의 월드 법선이다. sampling이 있으면 둘레의 법선을 섞는다
    // (FoliageSurfaceTracer::AverageNormal과 같은 자리). 읽은 높이가 없으면 비어 있다.
    Optional<Vec3d> NormalAt(const Vec3d& surface,
                             const FoliageNormalSampling* sampling) const noexcept;

    int32 ComponentQuads() const noexcept;

private:
    FoliageTerrainGround(TerrainWorldSubsystem& terrains, const TerrainInfo& info,
                         const Transform& place) noexcept
        : terrains_(&terrains), info_(&info), place_(place) {
    }

    TerrainWorldSubsystem* terrains_;
    const TerrainInfo* info_;
    // 지형 공간에서 월드로 가는 변환이다.
    Transform place_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
