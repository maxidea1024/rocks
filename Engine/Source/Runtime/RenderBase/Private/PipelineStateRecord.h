#pragma once

#include "PipelineStateKey.h"

namespace rocks::render {

// 등록한 상태 하나다(Docs/Design/Renderer 59.3절). 정점 배치와 이름을 베껴 자기 것을 가리킨다.
// 하나씩 할당하고 채운 뒤에는 바꾸지 않으므로, 다른 스레드가 상태를 더하는 동안에도 잠금 없이 읽을
// 수 있다.
class PipelineStateRecord final {
public:
    PipelineStateRecord(Allocator& allocator, PipelineStateKey&& key) noexcept;
    PipelineStateRecord(const PipelineStateRecord&) = delete;
    PipelineStateRecord& operator=(const PipelineStateRecord&) = delete;

    // state를 베낀다. 한 번만 부른다. 셰이더 handle 칸과 compile은 비워 둔다(만들 때 채운다).
    // 메모리가 모자라면 OutOfMemory다.
    Result<void> Assign(const graphics::PipelineDesc& state) noexcept;

    const graphics::PipelineDesc& State() const noexcept {
        return state_;
    }

    const PipelineStateKey& Key() const noexcept {
        return key_;
    }

private:
    Result<void> CopyNames(graphics::PipelineBindingNames& names) noexcept;

    PipelineStateKey key_;
    graphics::PipelineDesc state_;
    Array<graphics::VertexAttribute> attributes_;
    Array<graphics::VertexStream> streams_;
    Array<char> names_;
};

} // namespace rocks::render
