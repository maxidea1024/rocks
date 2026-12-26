#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainAddCandidate.h>
#include <TerrainTools/World/TerrainAddCandidateHit.h>

namespace rocks {

class World;

// 지형에 component를 더할 수 있는 칸의 목록이다(Docs/Design/Terrain 7.9.3절 — UE
// ULandscapeInfo::UpdateAllAddCollisions와 Add 도구의 HitTrace). 어느 component의 여덟 이웃이면서
// 비어 있는 칸이고, 모서리 높이는 이웃의 병합 높이에서 얻는다.
//
// 사용 예:
//   TerrainAddCandidates candidates;
//   if (auto built = candidates.Rebuild(world, terrainGuid); !built) { ... }
//   if (const auto hit = candidates.RayCast(localOrigin, localDirection)) {
//       const TerrainAddCandidate& cell = candidates.At(hit->index);
//   }
//
// 수명: Rebuild 때의 값을 복사해 갖는다. component를 더하거나 지우거나 병합 높이가 바뀌면 다시
// 만든다(TerrainInfo::ComponentsRevision). 게임 스레드 전용이다.
class ROCKS_TERRAINTOOLS_API TerrainAddCandidates final {
public:
    // 목록을 지금의 지형으로 다시 만든다(행 우선 순서). 편집 소스가 없는 component는 모서리 높이를
    // 주지 못하고, 높이를 하나도 얻지 못한 칸은 넣지 않는다. 오류: 지형이 색인에 없으면 NotFound,
    // 할당 실패는 OutOfMemory이고 목록은 빈다.
    Result<void> Rebuild(World& world, const Guid& terrainGuid) noexcept;

    void Clear() noexcept;

    usize Count() const noexcept {
        return candidates_.Size();
    }

    // index는 Count()보다 작아야 한다(계약). 참조는 다음 Rebuild나 Clear까지 유효하다.
    const TerrainAddCandidate& At(usize index) const noexcept {
        return candidates_[index];
    }

    // 칸 키의 항목이다. 더할 수 있는 칸이 아니면 null이다.
    const TerrainAddCandidate* Find(IntVec2 key) const noexcept;

    // ray가 맞힌 가장 가까운 칸이다. 칸마다 모서리를 잇는 삼각형 둘을 앞뒤 구분 없이 본다.
    // origin과 direction은 지형 좌표이고 direction의 길이는 상관없다. 맞힌 칸이 없으면 비어 있다.
    Optional<TerrainAddCandidateHit> RayCast(const Vec3d& origin,
                                             const Vec3d& direction) const noexcept;

private:
    Array<TerrainAddCandidate> candidates_{TerrainAllocator()};
    HashMap<uint64, usize> indices_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
