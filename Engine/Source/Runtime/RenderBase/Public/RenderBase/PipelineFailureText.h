#pragma once

#include <Core/Text/StringView.h>
#include <Graphics/PipelineCompileContext.h>
#include <Platform/Memory.h>

namespace rocks::render {

// 파이프라인을 만들지 못한 까닭의 영어 문구 사본이다(PipelineCache::LastFailure). 할당하지 않는다.
// 칸보다 긴 문구는 글자 경계에서 자른다.
struct PipelineFailureText {
    static constexpr usize Capacity = graphics::PipelineCompileContext::ErrorBytes;

    void Assign(StringView source) noexcept {
        usize bytes = source.ByteCount();
        if (bytes >= Capacity) {
            bytes = Capacity - 1;
            while (bytes > 0 && (static_cast<uint8>(source.Data()[bytes]) & 0xC0u) == 0x80u) {
                --bytes;
            }
        }

        if (bytes != 0) {
            platform::MemoryCopy(text, source.Data(), bytes);
        }

        text[bytes] = '\0';
    }

    // 실패가 없으면 빈 글이다.
    StringView View() const noexcept {
        return StringView(text);
    }

    char text[Capacity] = {};
};

} // namespace rocks::render
