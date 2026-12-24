#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoTarget.h>
#include <TerrainEditor/Tools/TerrainNewPlacement.h>

namespace rocks {

class TerrainToolDocument;

namespace editor {

class EditorViewportProjection;
class SceneViewElements;
class TransactionScope;

} // namespace editor

// 새 지형을 놓을 자리를 viewport에서 정하는 도구다(Docs/Design/Terrain 7.9.4절 — UE
// FLandscapeToolNewLandscape). 미리보기 평면을 그리고, 테두리를 끌면 component 수를, gizmo를 끌면
// 자리·yaw·크기를 바꾼다. 값은 도구 문서(TerrainToolDocument)에 쓰므로 패널이 함께 바뀌고, 끌기
// 하나가 그 문서의 undo 하나다. 레벨은 바꾸지 않는다.
//
// 테두리: 변에서 바깥 칸의 1/3 안(변 밖은 몇 픽셀까지)을 잡는다. 모서리는 두 변을 함께 잡는다.
// 반대쪽 변은 제자리다.
//
// 사용 예:
//   if (tool.Press(projection, pixel)) {
//       tool.Drag(projection, pixel);   // 움직일 때마다
//       tool.Release();                 // 되돌리려면 Cancel()
//   }
//
// 수명: document를 빌린다. 게임 스레드 전용이다.
class TerrainNewTool final : public editor::EditorViewportGizmoTarget {
public:
    // 변 밖에서도 잡히는 거리다(물리 픽셀).
    static constexpr double GrabPixels = 8.0;

    // 잡은 변이다. 축마다 −1은 작은 쪽, 1은 큰 쪽, 0은 잡지 않음이다.
    struct Grab {
        int32 x = 0;
        int32 y = 0;

        bool IsNone() const noexcept {
            return x == 0 && y == 0;
        }
    };

    explicit TerrainNewTool(TerrainToolDocument& document) noexcept;
    ~TerrainNewTool();

    TerrainNewTool(const TerrainNewTool&) = delete;
    TerrainNewTool& operator=(const TerrainNewTool&) = delete;

    // pixel 아래의 변이다. 없으면 IsNone()이다.
    Grab FindGrab(const editor::EditorViewportProjection& projection,
                  const Vec2d& pixel) const noexcept;

    // 변을 잡으면 참이고 끌기가 시작된다.
    bool Press(const editor::EditorViewportProjection& projection, const Vec2d& pixel) noexcept;
    void Drag(const editor::EditorViewportProjection& projection, const Vec2d& pixel) noexcept;
    void Release() noexcept;

    // 변이나 gizmo를 끄는 중인지다.
    bool IsDragging() const noexcept {
        return scope_ != nullptr;
    }

    // 미리보기를 그린다. 오류: 할당 실패 OutOfMemory.
    Result<void> AppendElements(const editor::EditorViewportProjection& projection, bool hasRegions,
                                editor::SceneViewElements& elements) const noexcept;

    Optional<editor::EditorViewportGizmoFrame>
    Frame(editor::EditorViewportGizmoSpace space) noexcept override;
    // 기울이는 회전은 쓰지 않는다.
    bool AllowsPart(editor::EditorViewportGizmoPart part) const noexcept override;
    bool Begin(editor::EditorViewportGizmoPart part,
               const editor::EditorViewportModifiers& modifiers) noexcept override;
    bool Apply(const editor::EditorViewportGizmoDelta& delta) noexcept override;
    void End() noexcept override;
    // 끌기를 시작 값으로 되돌린다(변 끌기도 같다).
    void Cancel() noexcept override;

private:
    // 지금 자리와 component 한 변의 quad 수다.
    struct State {
        TerrainNewPlacement placement;
        int32 componentQuads = 1;
    };

    Optional<State> Read() const noexcept;
    // 미리보기 평면에서 pixel의 자리다. 가운데가 원점이고 한 칸이 component 하나다.
    static Optional<Vec2d> HitPlane(const State& state,
                                    const editor::EditorViewportProjection& projection,
                                    const Vec2d& pixel) noexcept;
    bool BeginDrag(StringView title) noexcept;

    TerrainToolDocument& document_;
    UniquePtr<editor::TransactionScope> scope_;
    State start_;
    Grab grab_;
    // 누른 자리에서 잡은 변까지의 어긋남이다(component 단위). 멀리서 보면 한 칸보다 클 수 있다.
    Vec2d grabOffset_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
