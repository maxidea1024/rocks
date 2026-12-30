#include <EditorViewport/EditorViewportRedraw.h>
#include <TestSupport/Test.h>

// 편집 viewport 다시 그리기 판정 시험이다(Docs/Design/RocksStrata 37.13절 4): 처음 한 번은 그린다,
// Realtime은 늘 그린다, 받아들여진 프레임 뒤에는 바뀜이 없으면 그리지 않는다, 카메라 revision·
// MarkChanged가 다시 그리게 한다, 거부된 프레임(Drawn 없음)은 다음 프레임에 다시 낸다, 채운 뒤의
// 바뀜은 그 프레임이 받아들여져도 남는다.

using namespace rocks;

namespace editor_viewport_redraw_tests_file {

using editor::EditorViewportRedraw;

constexpr uint64 FirstRevision = 0;
constexpr uint64 MovedRevision = 1;

TEST(EditorViewport_RedrawFirstAndRealtime) {
    EditorViewportRedraw redraw;
    // 처음은 바뀜이 있는 것으로 본다(타깃을 처음 채운다).
    CHECK(redraw.Needs(false, FirstRevision));
    redraw.Filled(FirstRevision);
    redraw.Drawn();
    CHECK(!redraw.Needs(false, FirstRevision));
    // Realtime은 바뀜과 상관없이 그린다.
    CHECK(redraw.Needs(true, FirstRevision));
}

TEST(EditorViewport_RedrawCameraAndMarks) {
    EditorViewportRedraw redraw;
    redraw.Filled(FirstRevision);
    redraw.Drawn();

    // 카메라가 움직이면(조작 revision) 그린다.
    CHECK(redraw.Needs(false, MovedRevision));
    redraw.Filled(MovedRevision);
    redraw.Drawn();
    CHECK(!redraw.Needs(false, MovedRevision));

    // 장면 바뀜 마커·보기 바뀜은 MarkChanged다.
    redraw.MarkChanged();
    CHECK(redraw.Needs(false, MovedRevision));
    redraw.Filled(MovedRevision);
    redraw.Drawn();
    CHECK(!redraw.Needs(false, MovedRevision));
}

TEST(EditorViewport_RedrawRejectedAndLateChange) {
    EditorViewportRedraw redraw;
    redraw.Filled(FirstRevision);
    redraw.Drawn();

    // 채웠지만 프레임이 거부됐다(Drawn 없음) — 다음 프레임에 다시 낸다.
    redraw.MarkChanged();
    redraw.Filled(FirstRevision);
    CHECK(redraw.Needs(false, FirstRevision));

    // 채운 뒤에 온 바뀜은 그 프레임이 받아들여져도 남는다.
    redraw.Filled(FirstRevision);
    redraw.MarkChanged();
    redraw.Drawn();
    CHECK(redraw.Needs(false, FirstRevision));
    redraw.Filled(FirstRevision);
    redraw.Drawn();
    CHECK(!redraw.Needs(false, FirstRevision));
}

} // namespace editor_viewport_redraw_tests_file
