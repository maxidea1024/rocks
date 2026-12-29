#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>

namespace rocks::render {

class RenderHandleTable;
class RenderTerrainTable;
struct TerrainRenderDesc;

// 전역 거리장이나 Radia 카드에 쓰는 지형 component 하나의 값이다. 거리와 객체 격자에 드는 값만
// 담는다: 같으면 다시 만들지 않는다.
struct ROCKS_RENDERER_API TerrainFieldEntry {
    // RenderTerrainTable의 행과 GPU Scene의 행이다.
    uint32 row = 0;
    uint32 gpuRow = 0;
    // 거리장에 거리를 쓰는가와, Radia 카드를 두는가다. 적어도 하나는 참이다(37.5s절 RDD168).
    bool inDistanceField = true;
    bool hasCard = true;
    // world 상자다.
    Box<double> bounds;
    Mat4d localToWorld = Mat4d::Identity();
    Mat4d worldToLocal = Mat4d::Identity();
    uint32 subsectionQuads = 0;
    uint32 subsections = 1;
    RenderTextureRef heightmap;
    uint32 heightmapRevision = 0;
    Vec4 heightmapScaleBias;
    IntVec2 heightmapSize;
    int32 lodBias = 0;
    // 구멍의 weightmap이다(null이면 구멍이 없고 아래 값은 0이다).
    RenderTextureRef holes;
    uint32 holeChannel = 0;
    uint32 holeRevision = 0;
    Vec4 holeScaleBias;
    Vec2 holeOffset;

    bool operator==(const TerrainFieldEntry& other) const noexcept;
};

// 갱신 하나의 설정이다.
struct TerrainFieldInput {
    // 거짓이면 지형을 모두 뺀다.
    bool enabled = true;
    // 껍질의 두께(voxel)다. 바뀌면 모든 지형을 다시 만든다.
    float thickness = 4.0f;
};

// 장면 하나에서 전역 거리장과 Radia 카드에 쓰는 지형 목록이다(Docs/Design/Renderer 37.5s절 3.1).
// 텍스처가 준비됐는지는 GPU 쪽만 알므로 GPU 준비 단계가 적어 두고, 다음 갱신이 넣는다(RDD159).
//
// 사용 예:
//   (void)terrains.Update(scene.Terrains(), {settings.terrain, settings.terrainThickness});
//   changes.staticBounds = terrains.ModifiedBounds();      // 다시 만들 자리
//   ...
//   terrains.UpdateReadiness(handles);                     // GPU 준비 단계(같은 프레임)
//   for (const TerrainFieldEntry& entry : terrains.Entries()) { ... }
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API TerrainFieldScene {
public:
    explicit TerrainFieldScene(Allocator& allocator) noexcept;
    TerrainFieldScene(const TerrainFieldScene&) = delete;
    TerrainFieldScene& operator=(const TerrainFieldScene&) = delete;

    // 지형 표를 훑어 목록과 바뀐 상자를 만든다. 바뀐 행이 없으면 행마다 revision만 견준다. 오류:
    // 할당 실패(EverythingChanged가 참이고, 다음 갱신이 처음부터 다시 만든다).
    Result<void> Update(const RenderTerrainTable& table, const TerrainFieldInput& input) noexcept;

    // 기다리는 지형의 텍스처가 준비됐는지 적는다. 다음 Update가 목록에 넣는다.
    void UpdateReadiness(const RenderHandleTable& handles) noexcept;

    // 지금 합칠 수 있는 지형이다. heightmap, 구멍 텍스처, 행의 순서로 놓여 같은 텍스처가 이어진다.
    Span<const TerrainFieldEntry> Entries() const noexcept {
        return entries_.View();
    }

    // 마지막 Update가 바꾼 자리다(앞 상자와 새 상자). 준비를 기다리는 동안의 변경은 준비된 뒤에
    // 낸다. EverythingChanged가 참이면 모자랄 수 있다.
    Span<const Box<double>> ModifiedBounds() const noexcept {
        return modified_.View();
    }

    bool EverythingChanged() const noexcept {
        return everything_;
    }

    // 넣어야 하지만 텍스처를 기다리는 지형 수다.
    uint32 WaitingCount() const noexcept {
        return waitingCount_;
    }

private:
    struct Row {
        TerrainFieldEntry entry;
        // entry를 만든 표 행의 revision이다.
        uint64 revision = 0;
        // 넣어야 하는가와, 텍스처가 준비됐는가다.
        bool wanted = false;
        bool ready = false;
        // builtBounds에 이 지형이 들어 있다(또는 이번 갱신이 넣는다).
        bool built = false;
        // built 뒤에 바뀌었거나, 목록에서 빠진 동안 다시 만들었을 수 있다.
        bool stale = false;
        Box<double> builtBounds;
    };

    static bool MakeEntry(const RenderTerrainTable& table, uint32 row,
                          TerrainFieldEntry& out) noexcept;
    Result<void> UpdateRows(const RenderTerrainTable& table,
                            const TerrainFieldInput& input) noexcept;
    Result<void> RebuildEntries() noexcept;

    Array<Row> rows_;
    Array<TerrainFieldEntry> entries_;
    Array<Box<double>> modified_;
    float thickness_ = 0.0f;
    uint32 waitingCount_ = 0;
    bool listDirty_ = false;
    bool everything_ = false;
};

} // namespace rocks::render
