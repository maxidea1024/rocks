#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditLayerChoices.h"
#include "TerrainHeightRange.h"
#include "TerrainToolHit.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/World/TerrainAddCandidates.h>
#include <TerrainTools/World/TerrainEditLayerRefusal.h>

namespace rocks {

class TerrainEditorMerge;
class TerrainEditorSplineMeshUpdate;
class TerrainEditorWorldService;
class TerrainInfo;
class TerrainSelection;
class TerrainWorldDisplay;
class TerrainWorldSubsystem;
class World;
struct TerrainInfoLayer;

namespace editor {

class TransactionHistory;

} // namespace editor

// 도구가 일하는 지형 하나다(Docs/Design/Terrain 7.9.4절). 편집 World와 기록부를 빌리고, 대상 지형의
// 색인·선택·표시를 찾아 주고, 월드 ray를 지형 자리로 바꾼다. 대상이 없거나 사라졌으면 찾는 함수가
// null이나 빈 값을 돌려준다.
//
// 사용 예:
//   TerrainToolTarget target(world, service, history);
//   target.SetTerrain(terrainGuid);
//   if (const auto hit = target.HitSurface(ray)) { ... hit->position ... }
//
// 수명: 빌린 셋이 더 오래 산다. 게임 스레드 전용이다.
class TerrainToolTarget final {
public:
    TerrainToolTarget(World& world, TerrainEditorWorldService& service,
                      editor::TransactionHistory& history) noexcept;

    // 대상을 바꾼다. null GUID는 대상 없음이다. 다른 지형이면 고른 칠 layer를 잊는다. 고른 edit
    // layer는 지형마다 기억한다.
    void SetTerrain(const Guid& terrainGuid) noexcept;

    // 지형마다 고른 edit layer다. 지금 대상의 것까지 choices로 옮긴다. 편집 모드가 끝나면서 받아
    // 두었다가 다음 대상에 AdoptEditLayers로 준다.
    void ReleaseEditLayers(TerrainEditLayerChoices& choices) noexcept;
    // ReleaseEditLayers가 준 것을 받는다. 대상을 정하기 전에 부른다.
    void AdoptEditLayers(TerrainEditLayerChoices&& choices) noexcept;

    const Guid& TerrainGuid() const noexcept {
        return terrainGuid_;
    }

    World& GetWorld() const noexcept {
        return world_;
    }

    editor::TransactionHistory& History() const noexcept {
        return history_;
    }

    // 지형 색인 subsystem이다(없는 World면 null).
    TerrainWorldSubsystem* Subsystem() const noexcept;
    // 대상의 색인이다. 포인터는 그 지형이 색인에서 빠질 때까지 유효하다.
    const TerrainInfo* Info() const noexcept;
    TerrainSelection* Selection() const noexcept;
    TerrainWorldDisplay* Display() const noexcept;
    TerrainEditorMerge* Merge() const noexcept;
    TerrainEditorSplineMeshUpdate* SplineMeshes() const noexcept;

    // 대상의 주인 Terrain Actor가 열린 레벨에 있는지다. 주인이 없으면 component를 만들거나 지울 수
    // 없다.
    bool HasOwner() const noexcept;

    // component 한 변의 quad 수다. 대상이 없으면 0이다.
    int32 ComponentSizeQuads() const noexcept;
    // 대상의 region 격자다(TerrainRegionGrid의 크기, 0이면 region이 없다). 대상이나 주인이 없으면
    // 비어 있다.
    Optional<int32> RegionGridSize() const noexcept;
    // 지형 정점 좌표(높이는 cm)에서 World로 가는 변환이다. 대상이 없으면 비어 있다.
    Optional<Transform> Frame() const noexcept;
    // 높이맵이 담을 수 있는 World Z의 범위다. 대상이 없으면 비어 있다.
    Optional<TerrainHeightRange> HeightRange() const noexcept;
    // worldHeight를 높이맵이 담을 수 있는 가장 가까운 값의 World Z로 바꾼다. 대상이 없거나 Z
    // scale이 0이면 비어 있다.
    Optional<double> StoredHeight(double worldHeight) const noexcept;
    // 정점 사이의 World 길이(cm)다. 대상이 없으면 0이다. 붓 반경을 정점 단위로 바꿀 때 쓴다.
    double VertexSpacing() const noexcept;

    // 붓 도구가 고칠 edit layer의 GUID다. 고른 것이 지금 지형에 없으면 맨 아래 layer고, layer나
    // 주인이 없으면 null GUID다.
    Guid EditLayer() const noexcept;
    // EditLayer()의 객체(TerrainEditLayer)다. 없으면 null이다.
    ObjectHandle EditLayerObject() const noexcept;
    // 붓 도구가 고칠 edit layer를 고른다. 지금 없는 GUID도 기억한다: 지운 layer가 undo로 돌아오면
    // 다시 그 layer를 쓴다.
    void SetEditLayer(const Guid& layerGuid) noexcept {
        layerGuid_ = layerGuid;
    }
    // EditLayer()를 도구로 고칠 수 있는지다(CheckTerrainToolLayer). layer가 없으면 NotFound다.
    Result<TerrainEditLayerRefusal> CheckEditLayer() const noexcept;

    // 칠할 layer다(TerrainInfo::LayerAt). 고른 이름이 지형에 없으면 목록의 첫 layer다. 구멍 layer는
    // 세지 않는다. 칠할 layer가 없으면 null이다. layer info가 없는 이름도 준다. 포인터는
    // TerrainInfo의 것이라 바로 쓰고 버린다.
    const TerrainInfoLayer* PaintLayer() const noexcept;
    // 칠할 layer를 이름으로 고른다. 지금 없는 이름도 기억한다: 지운 layer가 undo로 돌아오면 다시 그
    // layer를 쓴다.
    void SetPaintLayer(Name layerName) noexcept {
        paintLayer_ = layerName;
    }

    // ray가 terrainGuid 지형의 표면을 만나는지다. 대상이 아닌 지형도 된다. 구멍도 표면이다.
    bool HitsTerrain(const Guid& terrainGuid, const Ray<double>& ray) noexcept;
    // ray가 처음 만나는 지형 표면의 자리다. 구멍도 표면이다.
    Optional<TerrainToolHit> HitSurface(const Ray<double>& ray) noexcept;
    // 지형 표면과 더할 수 있는 칸 가운데 가까운 쪽의 자리다. 앞에 있는 지형에 가린 칸은 맞지
    // 않는다.
    Optional<TerrainToolHit> HitAddable(const Ray<double>& ray) noexcept;

    // keys의 칸에 있는 component를 순서대로 out에 담는다(먼저 비운다). 빈 칸은 건너뛴다. 오류: 할당
    // 실패 OutOfMemory(out은 빈다).
    Result<void> ComponentsAt(Span<const IntVec2> keys, Array<ObjectHandle>& out) const noexcept;

    // 더할 수 있는 칸이다. component가 늘거나 줄었으면 다시 만든다. 만들지 못하면 Error를 남기고
    // 빈 목록이다.
    const TerrainAddCandidates& Candidates() noexcept;

    // 병합 높이가 바뀌었다. 다음 Candidates()가 다시 만든다.
    void InvalidateCandidates() noexcept {
        candidatesReady_ = false;
    }

private:
    World& world_;
    TerrainEditorWorldService& service_;
    editor::TransactionHistory& history_;
    Guid terrainGuid_{};
    // 고른 edit layer다. null이면 고르지 않았다.
    Guid layerGuid_{};
    // 다른 지형에서 고른 것이다. 지금 대상의 것은 layerGuid_가 새것이다.
    TerrainEditLayerChoices layerChoices_;
    // 고른 칠 layer의 이름이다. 비어 있으면 고르지 않았다.
    Name paintLayer_{};
    TerrainAddCandidates candidates_;
    // candidates_를 만든 색인의 번호다.
    uint64 candidatesSerial_ = 0;
    uint64 candidatesRevision_ = 0;
    bool candidatesReady_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
