#pragma once

#include "ClothPaintMesh.h"
#include "ClothPaintTool.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>

namespace rocks::editor {

class ClothingState;
struct ClothPaintSettings;

// 정점 하나의 Gradient 점 표시다. 한 정점은 한쪽에만 든다.
enum class ClothGradientPoint : uint8 {
    None,
    Start,
    End
};

// 포인터 하나의 자리다. 컴포넌트 공간이다.
struct ClothPaintPointer {
    Vec3d origin{};
    Vec3d direction = Vec3d(1.0, 0.0, 0.0);
    // 시점이다(Ignore Back-Facing이 쓴다). 원근 view에서는 origin과 같다.
    Vec3d viewPosition{};
    // Shift다: Gradient가 고른 점을 뺀다. 다른 도구에는 뜻이 없다.
    bool erase = false;
    // Ctrl이다: Gradient가 끝 점을 고른다.
    bool endPoints = false;
};

// 고른 마스크를 칠하는 일이다(Docs/Design/MeshEditor 14.8절 — UE FClothPainter와 네 도구). 화면도
// 입력도 모른다. 획 하나는 BeginStroke부터 EndStroke까지이고, 그동안의 값은 사본에만 있다.
// EndStroke가 문서에 한 번 쓴다(실행 취소 하나).
//
// 사용 예:
//   painter.Start(*state);
//   painter.Sync(mode.Tool());                         // 그리기 전과 입력 전마다
//   if (painter.BeginStroke(settings, pointer)) {      // 천을 맞혔다
//       painter.ContinueStroke(settings, moved);       // 흐름이 켜져 있으면 그릴 때마다
//       painter.EndStroke();
//   }
//
// 수명: state는 Stop까지 산다. 소유 스레드 전용이다.
class ClothPainter final {
public:
    // Fill, Gradient의 한 점, 값 글이 정점을 찾는 반지름이다(cm — UE QueryRadius·
    // HoverQueryRadius).
    static constexpr float FillQueryRadius = 20.0f;
    static constexpr float PointQueryRadius = 2.0f;
    static constexpr float ValueQueryRadius = 50.0f;

    explicit ClothPainter(Allocator& allocator) noexcept;

    ClothPainter(const ClothPainter&) = delete;
    ClothPainter& operator=(const ClothPainter&) = delete;

    void Start(ClothingState& state) noexcept;
    // 획을 버리고 state를 놓는다.
    void Stop() noexcept;

    // 고른 마스크와 도구를 맞춘다. 문서나 고르기가 바뀌었으면 메시를 다시 읽고 진행 중인 획을
    // 버린다. 천·LOD·마스크·도구·정점 수가 바뀌면 고른 Gradient 점도 비운다.
    void Sync(ClothPaintTool tool) noexcept;

    // 칠할 마스크가 있는가다.
    bool IsReady() const noexcept {
        return ready_;
    }

    bool IsPainting() const noexcept {
        return painting_;
    }

    ClothPaintTool Tool() const noexcept {
        return tool_;
    }

    const ClothPaintMesh& Mesh() const noexcept {
        return mesh_;
    }

    // 보일 값이다. 획 중에는 아직 쓰지 않은 값이다.
    Span<const float> Values() const noexcept {
        return painting_ ? working_.View() : mesh_.Values();
    }

    // 포인터가 맞힌 자리다(없으면 빈 값).
    Optional<ClothPaintHit> Trace(const ClothPaintPointer& pointer) const noexcept;
    // 포인터에 가장 가까운 정점의 값이다("Cloth Value" 글 — 반지름 안에 정점이 없으면 빈 값).
    Optional<float> ValueAt(const ClothPaintSettings& settings,
                            const ClothPaintPointer& pointer) const noexcept;

    // 획을 시작하고 한 번 칠한다. 천을 맞히지 못했거나 고칠 수 없으면 거짓이고 아무 일도 없다.
    // 할당 실패로 곧바로 버린 획도 참이다(그 누름은 칠하기의 것이다 — EndStroke가 거짓을 준다).
    bool BeginStroke(const ClothPaintSettings& settings, const ClothPaintPointer& pointer) noexcept;
    // 획을 이어 칠한다. Fill은 시작할 때만 채운다. 천을 벗어나면 아무 일도 없다.
    void ContinueStroke(const ClothPaintSettings& settings,
                        const ClothPaintPointer& pointer) noexcept;
    // 획을 문서에 쓴다. 바뀐 값이 없으면 기록하지 않는다. 그 사이 문서가 바뀌어 획을
    // 버렸거나 쓰지 못했으면 거짓이다(쓰기 실패의 알림은 편집 명령이 낸다). 획이 없으면 참이다.
    bool EndStroke() noexcept;
    // 획의 값만 버린다. 그 획에서 고른 Gradient 점은 남는다(UE — 고르는 즉시 목록에 든다).
    void CancelStroke() noexcept;

    // 정점마다 Gradient가 고른 쪽이다. 고른 점이 하나도 없었으면 비어 있다.
    Span<const ClothGradientPoint> GradientPoints() const noexcept {
        return points_.View();
    }

    // Gradient 도구이고 두 쪽 모두 고른 점이 있는가다.
    bool CanApplyGradient() const noexcept;
    // 마스크 전체에 기울기를 쓴다(실행 취소 하나). 쓴 뒤 고른 점을 비운다(UE). 쓰지
    // 못했으면 거짓이고 고른 점이 남는다.
    bool ApplyGradient(const ClothPaintSettings& settings) noexcept;

    // 맞힌 자리의 브러시다. 그리기와 칠하기가 같은 정점을 고르게 함께 쓴다.
    ClothPaintBrush BrushAt(const ClothPaintSettings& settings, const ClothPaintHit& hit,
                            const ClothPaintPointer& pointer, float radius) const noexcept;

private:
    // Sync가 마지막으로 읽은 것이다.
    struct Source {
        uint64 generation = 0;
        uint32 cloth = 0;
        uint32 lod = 0;
        uint32 mask = 0;

        bool operator==(const Source&) const noexcept = default;
    };

    void ReadMesh(const Source& next) noexcept;
    Result<void> Apply(const ClothPaintSettings& settings, const ClothPaintHit& hit,
                       const ClothPaintPointer& pointer) noexcept;
    Result<void> PickGradient(const ClothPaintSettings& settings, const ClothPaintBrush& brush,
                              const ClothPaintPointer& pointer) noexcept;
    // 칠하기 함수의 실패를 남기고 알리고 획을 버린다.
    void DropStroke(ErrorCode error) noexcept;
    void ClearGradient() noexcept;
    uint32 CountGradient(ClothGradientPoint side) const noexcept;

    ClothingState* state_ = nullptr;
    ClothPaintTool tool_ = ClothPaintTool::Brush;
    Optional<Source> source_{};
    ClothPaintMesh mesh_;
    Array<float> working_;
    Array<uint32> found_;
    Array<ClothGradientPoint> points_;
    bool ready_ = false;
    bool painting_ = false;
    // 진행 중이던 획을 버렸다(EndStroke가 한 번 거짓을 준다).
    bool dropped_ = false;
};

} // namespace rocks::editor
