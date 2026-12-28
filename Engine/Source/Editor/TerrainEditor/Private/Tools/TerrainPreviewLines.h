#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <EditorFramework/Rendering/SceneViewElements.h>

namespace rocks {

struct TerrainPreviewGrid;

// 지형의 크기를 미리 보이는 선이다(Docs/Design/Terrain 7.9.4절과 8.9.8절). 새 지형과 가져올 파일의
// 자리를 같은 모양으로 그린다. 처음 난 오류를 기억하고 그 뒤로는 아무것도 더하지 않는다.
//
// 사용 예:
//   TerrainPreviewLines lines(frame, elements);   // frame: quad 좌표에서 World로
//   lines.AddGrid({.min = min, .max = max, .sectionQuads = 63, .sections = 1});
//   return lines.TakeStatus();
//
// 수명: elements를 빌린다. 게임 스레드 전용이다.
class TerrainPreviewLines final {
public:
    // 모서리에서 다른 색으로 보이는 길이다(component 한 변에 대한 비).
    static constexpr double CornerLength = 1.0 / 3.0;

    TerrainPreviewLines(const Transform& frame, editor::SceneViewElements& elements) noexcept
        : frame_(frame), elements_(elements) {
    }

    // 높이 0인 평면에 선 하나를 긋는다. isAlongX면 x축과 나란한 선이고, across는 다른 축의
    // 자리다. from이 to보다 작지 않으면 긋지 않는다.
    void Add(bool isAlongX, double across, double from, double to, uint32 color,
             render::RenderDepthGroup group = render::RenderDepthGroup::Foreground) noexcept;

    // 사각형의 변과 모서리, 그 안의 region과 component와 section 경계를 긋는다. 칸의 크기가 양수가
    // 아니면 긋지 않는다.
    void AddGrid(const TerrainPreviewGrid& grid) noexcept;

    // 처음 난 오류다(할당 실패 OutOfMemory).
    Result<void> TakeStatus() noexcept {
        return Move(status_);
    }

private:
    void AddBorders(bool isAlongX, const TerrainPreviewGrid& grid) noexcept;

    Transform frame_;
    editor::SceneViewElements& elements_;
    Result<void> status_ = Result<void>::Success();
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
