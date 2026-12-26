#include <Renderer/RenderTargetDrawResult.h>

namespace rocks::render {

RenderTargetDrawTag RenderTargetDrawTagOf(uint64 number, const RenderTargetDrawResult* result,
                                          bool executed) noexcept {
    RenderTargetDrawTag tag;
    tag.number = number;
    tag.isWritten = result != nullptr && result->isRecorded;
    if (!tag.isWritten) {
        tag.error = result == nullptr || result->error == ErrorCode::None ? ErrorCode::NotReady
                                                                          : result->error;
        return tag;
    }

    tag.error = result->error;
    if (tag.error == ErrorCode::None && !executed) {
        tag.error = ErrorCode::Destroyed;
    } else if (tag.error == ErrorCode::NotReady) {
        // 이미 그렸으므로 다시 보내라고 할 수 없다.
        tag.error = ErrorCode::DependencyFailed;
    }

    return tag;
}

} // namespace rocks::render
