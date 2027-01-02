#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <RenderBase/PipelineCache.h>

namespace rocks::render {

// 캐시 항목의 키다(Docs/Design/RenderBase 9.7절). 셰이더 코드의 해시와 고정 기능 상태 전체를 byte로
// 늘어놓은 것이다.
struct PipelineCacheKey {
    explicit PipelineCacheKey(Allocator& allocator) noexcept : bytes(allocator) {
    }

    Array<uint8> bytes;
    uint64 hash = 0;
    // VS나 CS의 코드와 PS의 코드다(compute면 둘이 같다).
    ContentHash code{};
    ContentHash pixelCode{};
};

// key의 code와 pixelCode를 채운 뒤 부른다. bytes와 hash를 채운다. 메모리가 모자라면 거짓이다.
// 부르는 쪽 메모리를 가리키는 것(정점 배치, slot 이름)은 모두 베낀다. PipelineDesc::compile은
// 파이프라인의 내용이 아니라 넣지 않는다.
bool BuildPipelineKey(const graphics::PipelineDesc& state, PipelineCacheKey& key) noexcept;
// compute 판이다. 상태를 모두 셰이더의 바인딩 layout에서 만들므로 키는 CS의 코드 하나다.
bool BuildComputePipelineKey(PipelineCacheKey& key) noexcept;

} // namespace rocks::render
