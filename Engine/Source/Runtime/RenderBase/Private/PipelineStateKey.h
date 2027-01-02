#pragma once

#include <Core/Containers/Array.h>
#include <Graphics/Device.h>

namespace rocks::render {

// 고정 기능 상태의 내용을 byte로 늘어놓은 것이다. 정점 배치와 slot 이름의 글자까지 들어 있어, 부른
// 쪽의 메모리가 사라져도 견줄 수 있다.
struct PipelineStateKey {
    explicit PipelineStateKey(Allocator& allocator) noexcept : bytes(allocator) {
    }

    Array<uint8> bytes;
    uint64 hash = 0;
};

// state의 내용으로 key를 채운다. 셰이더 handle 칸과 PipelineDesc::compile은 상태의 내용이 아니라
// 넣지 않는다. 메모리가 모자라면 거짓이다.
ROCKS_RENDERBASE_API bool BuildPipelineStateKey(const graphics::PipelineDesc& state,
                                                PipelineStateKey& key) noexcept;

} // namespace rocks::render
