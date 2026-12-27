#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 지형 하나의 편집 선택이다(Docs/Design/Terrain 7.8.2절 — UE ULandscapeInfo의 SelectedComponents와
// SelectedRegion). 고른 component와, 정점마다 0–1인 선택 영역 mask를 갖는다. mask는 붓 값에 곱해
// 칠할 곳을 좁힌다(8.1절). 저장하지 않는다.
//
// 자리는 TerrainInfo이고 TerrainWorldSubsystem::FindSelection으로 얻는다. component가 색인에서
// 빠지면 선택에서도 빠진다. undo 기록은 바꾸는 도구가 남긴다.
//
// 사용 예:
//   if (TerrainSelection* selection = subsystem->FindSelection(guid)) {
//       (void)selection->AddComponents(clicked);                       // component 고르기
//       (void)selection->WriteRegion(IntVec2(0, 0), IntVec2(1, 0), values);  // 정점 둘의 mask
//   }
//
// 실패한 호출은 아무것도 바꾸지 않는다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_TERRAIN_API TerrainSelection final {
public:
    explicit TerrainSelection(Allocator& allocator) noexcept;
    TerrainSelection(const TerrainSelection&) = delete;
    TerrainSelection& operator=(const TerrainSelection&) = delete;

    // component 한 변의 quad 수를 정하고 선택을 모두 비운다. 색인이 크기를 정할 때 한 번 부른다.
    // 1 이상이어야 한다(계약).
    void Reset(int32 componentSizeQuads) noexcept;

    // 고른 component를 바꾼다. 겹치는 handle은 한 번만 센다. 이 지형 색인의 component를 넘긴다.
    // 오류: null handle InvalidArgument, 할당 실패.
    Result<void> SetComponents(Span<const ObjectHandle> components) noexcept;
    Result<void> AddComponents(Span<const ObjectHandle> components) noexcept;
    void RemoveComponents(Span<const ObjectHandle> components) noexcept;
    void ClearComponents() noexcept;

    bool IsComponentSelected(ObjectHandle component) const noexcept {
        return components_.Contains(component);
    }

    usize ComponentCount() const noexcept {
        return components_.Count();
    }

    // 고른 component를 out에 담는다(먼저 비운다, slot 순). 오류: 할당 실패(out은 빈다).
    Result<void> SelectedComponents(Array<ObjectHandle>& out) const noexcept;

    // 정점 사각형 [min, max](양 끝 포함)의 mask를 읽고 쓴다. 값은 행 우선(y 바깥)이고 길이는
    // (max.x − min.x + 1) × (max.y − min.y + 1)이다. 쓴 적 없는 정점은 0이다. 오류: 뒤집힌 사각형,
    // 다른 길이, 0–1 밖의 값(NaN 포함) InvalidArgument, Reset 전 NotReady, 할당 실패.
    Result<void> ReadRegion(IntVec2 min, IntVec2 max, Span<float> out) const noexcept;
    Result<void> WriteRegion(IntVec2 min, IntVec2 max, Span<const float> values) noexcept;
    void ClearRegion() noexcept;

    // mask에 0이 아닌 정점이 하나라도 있는지다.
    bool HasAnyRegion() const noexcept;

    // 칸 key의 component가 그리는 정점((CSQ + 1)², 이웃과 겹치는 줄 포함)에 0이 아닌 mask가
    // 있는지다.
    bool HasRegion(IntVec2 key) const noexcept;

    // mask는 한 변이 ComponentSizeQuads()인 칸으로 나뉘고, 칸 key는 정점
    // [key · 크기, key · 크기 + 크기 − 1]을 갖는다. 아래는 칸을 통째로 다룬다(undo가 쓴다).

    // Reset이 정한 크기다. 그 전에는 0이다.
    int32 ComponentSizeQuads() const noexcept {
        return quads_;
    }

    // 정점 vertex를 가진 칸의 key다. Reset 뒤에 부른다(계약).
    IntVec2 TileAt(IntVec2 vertex) const noexcept;

    // 0이 아닌 정점이 있는 칸의 key를 행 우선 순서로 out에 담는다(먼저 비운다). 오류: 할당
    // 실패(out은 빈다).
    Result<void> RegionTiles(Array<IntVec2>& out) const noexcept;

    // 칸 key의 값을 행 우선으로 out에 담는다(먼저 비운다). 모두 0인 칸이면 out은 빈다. 오류: 할당
    // 실패(out은 빈다).
    Result<void> CopyTile(IntVec2 key, Array<float>& out) const noexcept;

    // 칸 key의 값을 values와 통째로 맞바꾼다. 빈 배열은 모두 0이라는 뜻이고, 바꾼 뒤에도 그렇다.
    // 오류(둘 다 그대로다): Reset 전 NotReady, 비어 있지도 크기 × 크기도 아닌 길이나 0–1 밖의 값
    // InvalidArgument, 할당 실패.
    //
    // 사용 예(선택 영역의 undo):
    //   Array<float> before(allocator);
    //   (void)selection.CopyTile(key, before);
    //   ... WriteRegion ...
    //   (void)selection.SwapTile(key, before);   // undo. before는 이제 redo 값이다
    Result<void> SwapTile(IntVec2 key, Array<float>& values) noexcept;

    // 선택이 바뀔 때마다 오르는 번호다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 칸 key의 component가 그리는 mask가 마지막으로 바뀐 번호다(바뀐 적이 없으면 0). 표시 텍스처를
    // 다시 만들지 정한다.
    uint64 RegionRevision(IntVec2 key) const noexcept;

private:
    // CSQ × CSQ 정점이다. 모두 0이면 values가 비고 번호만 남는다.
    struct Tile {
        Array<float> values;
        usize nonZero = 0;
        uint64 revision = 0;
    };

    // 사각형이 한 타일과 겹친 부분이다.
    struct TilePart;

    static uint64 PackKey(IntVec2 key) noexcept;
    static IntVec2 UnpackKey(uint64 packed) noexcept;
    Result<usize> CheckRect(IntVec2 min, IntVec2 max) const noexcept;
    TilePart PartOf(IntVec2 key, IntVec2 min, IntVec2 max) const noexcept;
    bool HasValues(IntVec2 key, IntVec2 localMax) const noexcept;
    void ReleaseEmptyTiles() noexcept;

    Allocator* allocator_;
    int32 quads_ = 0;
    uint64 revision_ = 0;
    HashSet<ObjectHandle> components_;
    HashMap<uint64, Tile> tiles_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
