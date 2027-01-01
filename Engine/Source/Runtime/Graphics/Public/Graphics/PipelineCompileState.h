#pragma once

#include <Base/Types.h>
#include <Core/Text/String.h>
#include <Graphics/PipelineCompileContext.h>
#include <Platform/Memory.h>

namespace rocks::graphics {

class PipelineCompileCall;

// 장치 하나가 파이프라인을 만드는 동안의 상태다. backend가 멤버로 두고 장치 잠금으로 지킨다.
// PipelineCompileCall과 PipelineCompileScope만 바꾼다.
//
// backend의 실패 함수는 장치의 문구에 바로 적지 않고 ErrorText가 고른 곳에 적는다:
//   String& ErrorText() noexcept { return compiles_.ErrorText(lastError_); }
struct PipelineCompileState {
    // 지금 실패 문구를 적을 곳이다. 문맥이 걸린 호출이 잠금을 쥐고 있으면 그 호출의 문구고, 아니면
    // 장치의 lastError다.
    String& ErrorText(String& lastError) const noexcept;

    // 잠금을 놓고 드라이버를 부르는 중인 호출의 수다. 장치 소멸자가 0인지 본다.
    uint32 running = 0;
    // 지금 잠금을 쥔 스레드가 하는 호출이다. 문맥이 걸린 호출일 때만 있다.
    PipelineCompileCall* call = nullptr;
};

// 파이프라인을 만드는 장치 함수가 잠금을 쥔 직후에 만든다. 문맥이 걸린 호출이면 그동안 적히는 실패
// 문구를 모았다가, 끝날 때 문맥의 error에 옮긴다. 문맥이 null이면 아무 일도 하지 않는다.
//
// 사용 예:
//   platform::LockGuard lock(gate_);
//   PipelineCompileCall call(compiles_, desc.compile, allocator_);
class PipelineCompileCall {
public:
    PipelineCompileCall(PipelineCompileState& state, PipelineCompileContext* context,
                        Allocator& allocator) noexcept
        : state_(state), context_(context), text_(allocator) {
        if (context_ != nullptr) {
            state_.call = this;
        }
    }

    ~PipelineCompileCall() noexcept {
        if (context_ != nullptr) {
            CopyError(text_.View());
            state_.call = nullptr;
        }
    }

    PipelineCompileCall(const PipelineCompileCall&) = delete;
    PipelineCompileCall& operator=(const PipelineCompileCall&) = delete;

private:
    friend class PipelineCompileScope;
    friend struct PipelineCompileState;

    void CopyError(StringView text) noexcept {
        usize bytes = text.ByteCount();
        if (bytes >= PipelineCompileContext::ErrorBytes) {
            bytes = PipelineCompileContext::ErrorBytes - 1;
            // 이어지는 byte에서 끊지 않는다.
            while (bytes > 0 && (static_cast<uint8>(text.Data()[bytes]) & 0xC0u) == 0x80u) {
                --bytes;
            }
        }

        if (bytes != 0) {
            platform::MemoryCopy(context_->error, text.Data(), bytes);
        }

        context_->error[bytes] = '\0';
    }

    PipelineCompileState& state_;
    PipelineCompileContext* context_;
    String text_;
};

inline String& PipelineCompileState::ErrorText(String& lastError) const noexcept {
    return call != nullptr ? call->text_ : lastError;
}

} // namespace rocks::graphics
