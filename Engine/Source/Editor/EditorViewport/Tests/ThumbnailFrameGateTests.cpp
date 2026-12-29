#include <EditorViewport/ThumbnailFrameGate.h>
#include <TestSupport/Test.h>

// 썸네일 한 장이 다 그려졌는지의 판단이다(Docs/Design/TextureStreaming 5.7.7절).
namespace rocks::thumbnail_frame_gate_tests_file {

using namespace rocks;
using editor::ThumbnailFrameGate;

// 다 그려질 때까지 그린 프레임 수다. 끝내 다 그려지지 않으면 상한이다.
uint32 FramesUntilDrawn(ThumbnailFrameGate& gate, bool isLoading,
                        bool areTexturesSettled) noexcept {
    constexpr uint32 MaxFrames = ThumbnailFrameGate::MaxTextureFrames * 2;
    uint32 frame = 0;
    while (frame < MaxFrames && !gate.IsDrawn()) {
        gate.Fill(isLoading, areTexturesSettled);
        gate.NoteDrawn();
        ++frame;
    }

    return frame;
}

} // namespace rocks::thumbnail_frame_gate_tests_file

using namespace rocks::thumbnail_frame_gate_tests_file;

// 준비된 프레임이 이어져야 한다. 도중에 로드나 텍스처가 남으면 처음부터 센다.
TEST(ThumbnailFrameGate_NeedsReadyFramesInARow) {
    ThumbnailFrameGate gate;
    CHECK(FramesUntilDrawn(gate, false, true) == ThumbnailFrameGate::SettledFrames);
    gate.Reset();
    CHECK(!gate.IsDrawn());
    for (uint32 round = 0; round < 3; ++round) {
        gate.Fill(false, true);
        gate.NoteDrawn();
        CHECK(!gate.IsDrawn());
        gate.Fill(round == 0, round == 0);
        gate.NoteDrawn();
        CHECK(!gate.IsDrawn());
    }

    CHECK(FramesUntilDrawn(gate, false, true) == ThumbnailFrameGate::SettledFrames);
}

// 텍스처는 정한 프레임만 기다린다. 로드 중에는 세지 않고, 새 그림은 처음부터 센다.
TEST(ThumbnailFrameGate_LimitsTheTextureWait) {
    ThumbnailFrameGate gate;
    for (uint32 frame = 0; frame < ThumbnailFrameGate::MaxTextureFrames * 2; ++frame) {
        gate.Fill(true, false);
        gate.NoteDrawn();
        CHECK(!gate.IsDrawn());
    }

    constexpr uint32 limit =
        ThumbnailFrameGate::MaxTextureFrames + ThumbnailFrameGate::SettledFrames;
    CHECK(FramesUntilDrawn(gate, false, false) == limit);
    gate.Reset();
    CHECK(FramesUntilDrawn(gate, false, false) == limit);
}
