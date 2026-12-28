#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefArray.h>
#include <Terrain/Splines/TerrainSplineIconStyle.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/Splines/TerrainSplinePoint.h>
#include <Terrain/Splines/TerrainSplineSegment.h>
#include <Terrain/Splines/TerrainSplineShape.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Primitives/RenderVisualizerSlot.h>

namespace rocks {

class World;

// 한 지형의 spline 모두를 갖는 component다(Docs/Design/Terrain 8.12.2절 — UE
// ULandscapeSplinesComponent). 지형의 주인(Terrain) root에 하나 붙는다. 점과 segment는 이 객체의
// 하위 객체고, spline edit layer의 갱신(8.12.3절)이 그 모양대로 지형을 깎고 칠한다. 게임은 병합한
// 결과만 쓰므로 EditorOnly다: 쿠킹이 빼고 게임과 Tryout World에는 만들어지지 않는다.
//
// 에디터 화면에는 늘 가운데, 좌우 선과 점의 자리를 그린다. Splines 도구가 켜진 동안(ShowForTool)은
// 면, 감쇠 선, 점의 그림을 더하고 고른 것을 선택색으로 그린다. 만들기와 고치기는 TerrainTools의
// TerrainSplineEdit이다.
//
// 사용 예:
//   const ObjectHandle splines = TerrainSplinesComponent::Find(world, terrain);
//   if (!splines.IsNull()) { ... }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(EditorOnly, DisplayName = "Terrain Splines", HiddenInPicker)
class ROCKS_TERRAIN_API TerrainSplinesComponent final : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainSplinesComponent(Allocator& allocator) noexcept;
    ~TerrainSplinesComponent() noexcept override;

    // 주인 Actor terrain의 spline component다(목록의 첫째). 없으면 null이다.
    static ObjectHandle Find(World& world, ObjectHandle terrain) noexcept;

    // 점들이다. 번호는 아무 뜻이 없다.
    ROCKS_PROPERTY()
    ObjectRefArray<TerrainSplinePoint> points;

    // segment들이다. 순서가 래스터의 순서다.
    ROCKS_PROPERTY()
    ObjectRefArray<TerrainSplineSegment> segments;

    // 점과 segment의 값을 out에 담는다. 번호는 points, segments와 같다. 비었거나 없어진 점의 자리는
    // isMissing이고, 비었거나 없어진 segment와 목록에 없는 점을 가리키는 끝은 점 번호가 NoPoint다.
    // 오류: 할당 실패, 객체를 빌리지 못함(Busy 등).
    Result<void> CopyNetwork(TerrainSplineNetwork& out) const noexcept;

    // 지금 값의 모양이다. 값이 바뀌었을 때만 다시 계산하고, 그때 component의 상자(Bounds)도 다시
    // 재게 한다. 점은 이 component를 모르므로 점의 값만 바꾸면 상자는 다음 Shape 호출까지 옛
    // 것이다. 에디터는 프레임마다 그리면서 부른다. 다음 Shape 호출까지만 유효하다. 오류:
    // CopyNetwork와 TerrainSplineShape::Build의 오류.
    Result<const TerrainSplineShape*> Shape() const noexcept;

    // 모양을 다시 만든 횟수다. 같으면 모양이 그대로다.
    uint64 ShapeRevision() const noexcept {
        return shapeRevision_;
    }

    // Splines 도구가 켜졌다. 도구의 그림을 더하고 selected에 있는 점과 segment를 선택색으로 그린다
    // (UE SetSelected, ShowSplineEditorMesh). 저장하지 않고 undo에도 남지 않는다. 다시 부르면
    // 바꾼다. 오류: 할당 실패(앞의 상태 그대로).
    Result<void> ShowForTool(Span<const ObjectHandle> selected,
                             const TerrainSplineIconStyle& icon) noexcept;

    // 도구가 꺼졌다. 선과 점의 자리만 그린다. 미리보기도 끝난다.
    void HideForTool() noexcept;

    // 도구가 끄는 동안의 값이다. 끝낼 때까지 지금 값 대신 이것을 그린다. World의 값과 Shape()는
    // 그대로라 지형도 바뀌지 않는다. selectedPoints와 selectedSegments는 선택색으로 그릴 network의
    // 번호다(ShowForTool의 목록 대신 쓴다. 범위 밖은 건너뛴다). 다시 부르면 바꾼다. 오류: 할당
    // 실패(미리보기가 끝난다).
    //
    // 사용 예:
    //   component.PreviewForTool(edit.Network(), points, segments);   // 움직일 때마다
    //   component.EndToolPreview();                                   // 놓거나 취소할 때
    Result<void> PreviewForTool(const TerrainSplineNetwork& network,
                                Span<const uint32> selectedPoints,
                                Span<const uint32> selectedSegments) noexcept;

    // 미리보기를 끝낸다. 없으면 할 일이 없다.
    void EndToolPreview() noexcept;

    bool HasToolPreview() const noexcept {
        return hasPreview_;
    }

    bool IsShownForTool() const noexcept {
        return isShownForTool_;
    }

    // 도구가 켜졌고 이 점이나 segment를 골랐는지다.
    bool IsSelectedForTool(ObjectHandle object) const noexcept;

    Result<void> CollectVisualizerLines(RenderVisualizerLines& out) const noexcept override;

    // 점의 그림이다. 도구가 꺼져 있으면 null이다.
    AssetId VisualizerSprite() const noexcept override;

protected:
    // 클래스 기본 충돌 profile이다(UE — 충돌이 없다).
    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView("NoCollision");
    }

    // 생기거나 없어지면 그 지형의 spline layer를 다시 만들게 한다(8.12.3절).
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;

    bool TryLocalBounds(ComponentBounds& local) const noexcept override;
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;

private:
    // 그릴 모양의 번호가 고른 점이나 segment인지다. 미리보기면 그 목록을 본다.
    bool IsPointHighlighted(usize point) const noexcept;
    bool IsSegmentHighlighted(usize segment) const noexcept;

    // 주인의 지형에 spline layer 갱신을 표시한다. 지형이 색인에 없으면 할 일이 없다.
    void RequestLayerUpdate() noexcept;

    ROCKS_NATIVE() RenderVisualizerSlot visualizer_;
    // 마지막으로 계산한 값과 모양이다.
    ROCKS_NATIVE() mutable TerrainSplineNetwork shapeNetwork_;
    ROCKS_NATIVE() mutable TerrainSplineShape shape_;
    ROCKS_NATIVE() mutable bool hasShape_ = false;
    ROCKS_NATIVE() mutable uint64 shapeRevision_ = 0;
    // 마지막 모양이 건너뛴 점과 segment의 수다. 같은 경고를 되풀이하지 않는다.
    ROCKS_NATIVE() mutable usize skippedReported_ = 0;
    // Splines 도구의 표시다.
    ROCKS_NATIVE() bool isShownForTool_ = false;
    ROCKS_NATIVE() TerrainSplineIconStyle icon_;
    // 고른 점과 segment다(ObjectHandleLess 순).
    ROCKS_NATIVE() Array<ObjectHandle> selected_;
    // 도구가 끄는 동안의 모양과, 번호마다 고른 것인지다.
    ROCKS_NATIVE() TerrainSplineShape previewShape_;
    ROCKS_NATIVE() Array<bool> previewPoints_;
    ROCKS_NATIVE() Array<bool> previewSegments_;
    ROCKS_NATIVE() bool hasPreview_ = false;
};

} // namespace rocks
