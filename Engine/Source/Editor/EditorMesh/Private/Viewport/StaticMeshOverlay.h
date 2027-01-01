#pragma once

#include "MeshDrawSource.h"
#include "StaticMeshUvBox.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <SkeletonView/ViewportNameLabels.h>
#include <UiCore/Element.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 선의 상한에 걸려 그리지 않을 수 있는 것들이다. 그리는 차례다.
enum class StaticMeshLayer : uint8 {
    Sockets,
    SimpleCollision,
    ComplexCollision,
    SelectedEdges,
    Normals,
    Tangents,
    Binormals,
    Vertices,
    UvEdges
};
inline constexpr uint32 StaticMeshLayerCount = 9;

// 화면 글의 값이다. 같으면 글을 다시 짓지 않는다.
struct StaticMeshStats {
    uint32 lod = 0;
    // 고른 LOD가 최소 LOD보다 낮을 때의 최소 LOD다.
    Optional<int32> violatedMinimumLod{};
    double screenSize = 0.0;
    uint32 triangleCount = 0;
    uint32 vertexCount = 0;
    uint32 uvChannels = 0;
    // 경계 상자의 변(cm)이다.
    IntVec3 size{};
    uint32 collisionPrimitives = 0;
    // 격리로 숨은 섹션이 있다.
    bool sectionsHidden = false;
    // 너무 많아 그리지 않은 것들이다(1 << StaticMeshLayer).
    uint32 skippedLayers = 0;
    // 펼친 UV 채널이다.
    Optional<uint32> uvChannel{};
    // 그 채널의 잘못된 라이트맵 texel 수와 라이트맵의 한 변이다(0이면 줄이 없다).
    uint32 lightmapResolution = 0;
    uint32 overlappingTexels = 0;
    uint32 crowdedTexels = 0;
    // 있으면 LOD 줄 대신 Polyte 줄을 보이고, 위의 삼각형과 정점 수는 대체 메시의 것이다.
    Optional<MeshDrawPolyte> polyte{};

    friend bool operator==(const StaticMeshStats&, const StaticMeshStats&) noexcept = default;
};

// 정적 메시 viewport 위의 글과 UV 상자다(Docs/Design/MeshEditor 16.6절 7·8). viewport 그림과 같은
// 자리에 놓고, 마우스는 지나간다. 값은 도구가 그릴 때마다 준다. 글을 만들지 못하면 Warning을 남기고
// 그 글을 감춘다. UI 스레드 전용이다.
//
// 사용 예:
//   auto overlay = SharedPtr<StaticMeshOverlay>::TryMake(allocator, allocator, shaper);
//   (void)viewport->SetOverlay(overlay.Value());
//   overlay.Value()->SetStats(stats);
class StaticMeshOverlay final : public ui::Element {
    ROCKS_UI_ELEMENT(StaticMeshOverlay, Element)

public:
    StaticMeshOverlay(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // 왼쪽 위 글을 바꾼다. 빈 값이면 지운다.
    void SetStats(const Optional<StaticMeshStats>& stats) noexcept;
    // 소켓 이름을 바꾼다. dpiScale은 논리 픽셀당 물리 픽셀이다.
    void SetSockets(Span<const ViewportNameLabel> sockets, NamePool& names,
                    float dpiScale) noexcept;
    // UV 상자의 변이다. shown이 거짓이면 상자가 없다. selected는 edges 위에 노랗게 그린다. 상자가
    // 보이면 참이다(만들지 못하면 거짓).
    bool SetUvEdges(Array<StaticMeshUvEdge>&& edges, Array<StaticMeshUvEdge>&& selected,
                    bool shown) noexcept;
    // 상자의 고른 변만 바꾼다. 상자가 없으면 아무 일도 없다.
    void SetSelectedUvEdges(Array<StaticMeshUvEdge>&& selected) noexcept;
    // 상자에 빨갛게 칠할 자리다. 변과 따로 남는다. 상자가 없어 받지 못하면 거짓이다.
    bool SetUvMarks(Array<LightmapUvMark>&& marks) noexcept;
    // 칠한 자리를 보이거나 감춘다. 감춰도 남는다.
    void ShowUvMarks(bool shown) noexcept;
    // 모두 지운다.
    void ClearAll() noexcept;

    // 보이는 글들이다(위부터 — 시험·self-test).
    Span<const Text> Lines() const noexcept {
        return lineTexts_.View();
    }

    Span<const ViewportNameLabel> Sockets() const noexcept {
        return sockets_ ? sockets_->Labels() : Span<const ViewportNameLabel>();
    }

    // 상자에 그리는 변이다(시험).
    Span<const StaticMeshUvEdge> UvEdges() const noexcept {
        return uvBox_ ? uvBox_->Edges() : Span<const StaticMeshUvEdge>();
    }

    Span<const StaticMeshUvEdge> SelectedUvEdges() const noexcept {
        return uvBox_ ? uvBox_->Selected() : Span<const StaticMeshUvEdge>();
    }

    Span<const LightmapUvMark> UvMarks() const noexcept {
        return uvBox_ ? uvBox_->Marks() : Span<const LightmapUvMark>();
    }

    // UV 상자의 요소다. 처음 보일 때 만든다(시험).
    const SharedPtr<StaticMeshUvBox>& UvBox() const noexcept {
        return uvBox_;
    }

    // UV 상자의 자리다(이 요소의 좌표). 없거나 놓을 자리가 없으면 크기가 0이다(시험).
    Vec2 UvBoxOrigin() const noexcept {
        return uvOrigin_;
    }

    float UvBoxSize() const noexcept {
        return uvSize_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildLines(const StaticMeshStats& stats) noexcept;
    // LOD 줄이나 Polyte 줄이다.
    Result<void> BuildDetailLines(const StaticMeshStats& stats) noexcept;
    // 삼각형과 정점 수의 줄이다.
    Result<void> BuildCountLines(const StaticMeshStats& stats) noexcept;
    // UV 채널과 라이트맵 texel의 줄이다.
    Result<void> BuildUvLines(const StaticMeshStats& stats) noexcept;
    Result<void> AddLine(Text&& text, bool warning) noexcept;
    // index번째 줄의 레이블을 text로 만들거나 바꾼다.
    Result<ui::TextLabel*> BindLabel(usize index, const Text& text) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    Optional<StaticMeshStats> stats_{};
    Array<Text> lineTexts_;
    // 레이블은 줄어도 남겨 감춘다.
    Array<SharedPtr<ui::TextLabel>> lineLabels_;
    // 처음 보일 때 만든다.
    SharedPtr<ViewportNameLabels> sockets_;
    bool socketsFailed_ = false;
    SharedPtr<StaticMeshUvBox> uvBox_;
    bool uvShown_ = false;
    Vec2 uvOrigin_{};
    float uvSize_ = 0.0f;
};

} // namespace rocks::editor
