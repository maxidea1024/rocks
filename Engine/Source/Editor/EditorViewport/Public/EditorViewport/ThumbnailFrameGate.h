#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 썸네일 한 장이 다 그려졌는지 정한다(Docs/Design/RocksStrata 52.4절 3, Docs/Design/
// TextureStreaming 5.7.7절). 장면 콘텐츠와 텍스처가 모두 준비된 프레임이 이어지면 다 그린 것이다.
// 텍스처는 다른 뷰포트의 물체가 움직이면 끝내 맞춰지지 않을 수 있으므로 정한 프레임만 기다린다.
//
// 사용 예:
//   gate.Fill(scenes.IsContentLoading(), scenes.AreTexturesSettled());   // view를 채울 때
//   gate.NoteDrawn();                                                   // 그 view를 그린 뒤
//   if (gate.IsDrawn()) { 타깃을 읽는다. }
class ThumbnailFrameGate {
public:
    // 준비된 뒤 그려야 하는 프레임 수다(마지막으로 올라온 자원이 실린 다음 프레임까지).
    static constexpr uint32 SettledFrames = 2;
    // 로드가 끝난 뒤 텍스처를 기다리는 프레임 수의 상한이다.
    static constexpr uint32 MaxTextureFrames = 120;

    // 새 그림을 시작한다.
    void Reset() noexcept {
        *this = ThumbnailFrameGate{};
    }

    // view를 채운 프레임의 상태다. 로드가 남아 있는 동안에는 텍스처를 기다린 것으로 세지 않는다.
    void Fill(bool isLoading, bool areTexturesSettled) noexcept {
        const bool waits = !isLoading && !areTexturesSettled && textureFrames_ < MaxTextureFrames;
        textureFrames_ += waits ? 1u : 0u;
        isReadyFill_ = !isLoading && !waits;
    }

    // 마지막으로 채운 view를 그렸다.
    void NoteDrawn() noexcept {
        hasFrame_ = true;
        readyFrames_ = isReadyFill_ ? readyFrames_ + 1 : 0;
    }

    bool IsDrawn() const noexcept {
        return readyFrames_ >= SettledFrames;
    }

    // 한 번이라도 그렸다. 다 그리기 전이면 빠진 것이 있을 수 있다.
    bool HasFrame() const noexcept {
        return hasFrame_;
    }

private:
    uint32 readyFrames_ = 0;
    uint32 textureFrames_ = 0;
    bool isReadyFill_ = false;
    bool hasFrame_ = false;
};

} // namespace rocks::editor
