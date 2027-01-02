#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/ShadowCasterRules.h>
#include <Renderer/VisibleInstances.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::render {

class RenderScene;
class RowInstances;
class TerrainPolyteChoice;
class VirtualShadowSceneState;
struct RenderViewResult;
struct VirtualShadowMap;

// 구(중심과 반지름, cm)가 그림자를 드리우는 맵의 bit다(Docs/Design/VirtualShadows 5.2절). maps는
// 광원 하나의 맵(최대 32개)이고 bit 번호는 그 순번이다. 놓치지 않는 쪽으로만 틀린다. 방향광은 빛이
// 오는 쪽으로 끝이 없다.
ROCKS_RENDERER_API uint32 VirtualShadowMapsTouching(Span<const VirtualShadowMap> maps,
                                                    const Vec3d& center, double radius) noexcept;

// 인스턴스 하나의 행 | 플래그를 맵 하나에 맞게 고친 것이다(9.7절). 셰이더의 같은 이름 함수
// (VirtualShadowOverlap.rsh)의 기준 구현이고 시험이 쓴다. disableDistanceSquared는 GPU Scene
// 항목의 GpuSceneWorldOffsetFloat4.y다.
ROCKS_RENDERER_API uint32 VirtualShadowRowInMap(uint32 row, float disableDistanceSquared,
                                                const VirtualShadowMap& map) noexcept;

// 가상 그림자에 그리는 인스턴스 하나다.
struct VirtualShadowCaster {
    // GPU Scene 행 | culling 후보의 플래그(Shared/PolyteCullLayout.h)다.
    uint32 row = 0;
    // 그 광원의 맵 가운데 닿는 것의 bit다.
    uint32 maps = 0;
};

// Polyte로 그리는 인스턴스의 chunk 하나다(Docs/Design/VirtualShadows 14.9절). 그릴 자리가 하나는
// 있다. 낱개 물체는 자리가 하나인 chunk다.
struct VirtualShadowPolyteChunk {
    // 자리 0의 GPU Scene 행이다.
    uint32 firstGpuRow = 0;
    // 모든 자리가 함께 쓰는 culling 후보의 플래그(Shared/PolyteCullLayout.h)다.
    uint32 flags = 0;
    // 그 광원의 맵 가운데 닿는 것의 bit다.
    uint32 maps = 0;
    // 그리는 자리의 bit다.
    uint64 slots = 0;
};

// 보통 메시로 그리는 인스턴스의 chunk 하나다(Docs/Design/VirtualShadows 14.4절). 그릴 자리가 하나는
// 있다. 낱개 메시는 자리가 하나인 chunk다.
struct VirtualShadowMeshChunk {
    // 자리 0의 GPU Scene 행이다.
    uint32 firstGpuRow = 0;
    // 묶음 안 chunk 번호다.
    uint32 chunk = 0;
    // 그 광원의 맵 가운데 닿는 것의 bit다.
    uint32 maps = 0;
    // 행의 컬 방향 그대로 그리는 자리와, 뒤집어 그리는 자리(묶음에서 local 행렬식이 음수인 것)다.
    uint64 upright = 0;
    uint64 mirrored = 0;
};

// 보통 메시로 그리는 장면 행 하나다.
struct VirtualShadowMeshRow {
    uint32 row = 0;
    // 모든 인스턴스가 함께 쓰는 culling 후보의 플래그(Shared/PolyteCullLayout.h)다.
    uint32 flags = 0;
    // MeshChunks의 범위다.
    uint32 firstChunk = 0;
    uint32 chunkCount = 0;
};

// 그리는 인스턴스를 어느 층에 두는 까닭별로 센 것이다(Docs/Design/VirtualShadows 14.9절). 지형은
// 빠진다.
struct VirtualShadowCasterTally {
    // 정적 층에 그린다.
    uint64 still = 0;
    // 끄는 거리가 있는 WPO만으로 변한다. 맵에 따라 층이 다르다.
    uint64 offsetByDistance = 0;
    // 제자리에서 늘 변한다.
    uint64 deforming = 0;
    // 그 밖에 동적 층에 그리는 것이다. 움직이는 물체와 GPU 행을 일부만 받은 묶음이 여기에 든다.
    uint64 moving = 0;
};

// 그림자를 드리우는 지형 component 하나다. 늘 인스턴스 하나다.
struct VirtualShadowTerrainRow {
    // RenderTerrainTable의 행이다.
    uint32 row = 0;
    VirtualShadowCaster caster;
};

// 광원 하나에서 그림자를 드리우는 물체를 고르는 규칙이다. 뜻은 atlas
// 그림자(Renderer::BuildShadows)와 같다.
struct VirtualShadowCasterRules {
    // 이 가운데 하나라도 있는 물체(RenderInstanceFlagBits)는 뺀다.
    uint32 excludedFlags = 0;
    ShadowCasterSet casters = ShadowCasterSet::All;
    UnbuiltCasterRule unbuilt = UnbuiltCasterRule::Draw;
    // 물체의 그리기 거리를 재는 화면이다. 비었으면 거리로 빼지 않는다.
    Span<const RenderViewResult> distanceViews;
    // 지형도 고르는가(TerrainRenderSettings::allowShadows)다. 지형은 굽지 않은 정적 물체라
    // casters가 Baked이거나 unbuilt가 Draw가 아니면 빠진다.
    bool terrain = false;
    // Polyte의 메시가 지형을 대신하는 행을 뺀다. null이면 모두 지형으로 그린다.
    const TerrainPolyteChoice* terrainPolyte = nullptr;
};

// 광원 하나가 그릴 물체를 고른다. 광원마다 Collect를 부르고 결과를 쓴 뒤 다음 광원에 다시 쓴다.
//
// 사용 예(렌더 lane):
//   VirtualShadowCasters casters(allocator, scene, polyteRows, state);
//   for (광원마다) {
//       (void)casters.Collect(maps.Maps().Slice(first, count), rules, casterRows, scheduler);
//       ... casters.PolyteChunks()를 PolyteVirtualShadowBatch로, 보통 메시를
//       VirtualShadowMeshDraws로 옮긴다 ...
//   }
class VirtualShadowCasters {
public:
    // state는 이 프레임에 Update를 마친 것이고, 물체를 정적 층에 그리는지 답한다. scene, polyte,
    // state는 이 값보다 오래 살아야 한다.
    ROCKS_RENDERER_API VirtualShadowCasters(Allocator& allocator, const RenderScene& scene,
                                            const PolyteRowSource& polyte,
                                            const VirtualShadowSceneState& state) noexcept;

    // maps는 광원 하나의 맵이다. rows는 그림자를 드리우는 장면 행(오름차순)으로, 광원과 상관없는
    // 규칙(살아 있음, 그림자를 드리움, 인스턴스가 있음)을 이미 통과한 것이다. 지형을 대신하는
    // Polyte의 행(RenderInstancePolyteOnly)은 이번에 대신하지 못하면 넘기지 않는다
    // (TerrainPolyteChoice::FilterInstances). 넘기면 대체 메시가 지형과 함께 그림자를 드리운다.
    // 오류: 할당 실패(목록이 빈다).
    ROCKS_RENDERER_API Result<void> Collect(Span<const VirtualShadowMap> maps,
                                            const VirtualShadowCasterRules& rules,
                                            Span<const uint32> rows,
                                            WorkerScheduler& scheduler) noexcept;

    // Polyte로 그리는 인스턴스다. 장면 행, chunk 번호의 차례다.
    Span<const VirtualShadowPolyteChunk> PolyteChunks() const noexcept {
        return polyteChunks_.View();
    }

    // 그 인스턴스들의 장면 행이다(오름차순). 인스턴스가 하나도 닿지 않는 행은 없다.
    Span<const uint32> PolyteRows() const noexcept {
        return polyteRows_.View();
    }

    // 보통 메시로 그리는 장면 행이다(오름차순). 인스턴스가 하나도 닿지 않는 행은 없다.
    Span<const VirtualShadowMeshRow> MeshRows() const noexcept {
        return meshRows_.View();
    }

    // MeshRows의 인스턴스다.
    Span<const VirtualShadowMeshChunk> MeshChunks() const noexcept {
        return meshChunks_.View();
    }

    // 지형으로 그리는 component다(행의 오름차순). 머티리얼은 아직 보지 않았다.
    Span<const VirtualShadowTerrainRow> TerrainRows() const noexcept {
        return terrainRows_.View();
    }

    // 고른 인스턴스를 센다. chunk의 수만큼 돈다.
    ROCKS_RENDERER_API VirtualShadowCasterTally Tally() const noexcept;

    // 고른 것 가운데 제자리에서 늘 변하는 물체(VirtualShadowSceneState::Deforms)가 있는가다.
    bool HasDeforming() const noexcept {
        return hasDeforming_;
    }

private:
    struct Row {
        uint32 row = 0;
        uint32 maps = 0;
        bool polyte = false;
    };

    Result<void> SelectRows(Span<const VirtualShadowMap> maps,
                            const VirtualShadowCasterRules& rules,
                            Span<const uint32> rows) noexcept;
    Result<void> Append(const Row& entry) noexcept;
    // 행에서 그릴 chunk마다 body(chunk 번호, 첫 GPU 행, 닿는 맵의 bit, 바로 선 자리, 뒤집힌 자리)를
    // 부른다.
    template <typename Body>
    void ForEachChunk(const Row& entry, const RowInstances& drawn, Body&& body) const noexcept;
    Result<void> AppendPolyte(const Row& entry, const RowInstances& drawn, uint32 flags) noexcept;
    Result<void> AppendMesh(const Row& entry, const RowInstances& drawn, uint32 flags) noexcept;
    Result<void> SelectTerrain(Span<const VirtualShadowMap> maps,
                               const VirtualShadowCasterRules& rules) noexcept;

    Allocator* allocator_;
    const RenderScene* scene_;
    const PolyteRowSource* source_;
    const VirtualShadowSceneState* state_;
    // 닿는 행과 그 가운데 묶음의 행이다.
    Array<Row> rows_;
    Array<uint32> groupRows_;
    VisibleInstances chunks_;
    // chunks_.chunks와 나란한 맵의 bit다.
    Array<uint32> chunkMaps_;
    Array<uint32> polyteRows_;
    Array<VirtualShadowPolyteChunk> polyteChunks_;
    Array<VirtualShadowMeshRow> meshRows_;
    Array<VirtualShadowMeshChunk> meshChunks_;
    Array<VirtualShadowTerrainRow> terrainRows_;
    bool hasDeforming_ = false;
};

} // namespace rocks::render
