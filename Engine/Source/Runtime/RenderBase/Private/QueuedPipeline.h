#pragma once

#include "PipelineWork.h"

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>

namespace rocks::render {

// 차례를 기다리는 요청의 사본이다(Docs/Design/PipelinePrewarm 5.3절). 부르는 쪽의 요청은 스택이나
// 파일 버퍼의 정점 배치와 이름을 가리키므로 모두 베껴 자기 것을 가리키게 한다. 만들 때까지 집합이
// 사라지지 않도록 두 집합의 lease를 쥔다.
class QueuedPipeline final {
public:
    explicit QueuedPipeline(Allocator& allocator) noexcept;
    ~QueuedPipeline() noexcept;
    QueuedPipeline(const QueuedPipeline&) = delete;
    QueuedPipeline& operator=(const QueuedPipeline&) = delete;

    // work를 베끼고 lease를 쥔다. 한 번만 부른다. 메모리가 모자라면 OutOfMemory, 집합이
    // 회수되었으면 Destroyed다.
    Result<void> Assign(const PipelineWork& work) noexcept;

    PipelineWork Work() const noexcept;

    // epoch의 집합을 쓰는가다.
    bool Uses(uint64 epoch) const noexcept;

    // 회수된 집합을 쓰는가다. 그러면 만들 수 없고, 새 집합으로 바뀌기를 기다린다.
    bool UsesRetired() const noexcept;

    // previous를 next의 같은 셰이더로 바꾸고 lease를 옮긴다. 같은 셰이더가 없거나 코드가
    // 다르면(code는 VS나 CS의 것, pixelCode는 PS의 것) 거짓이고, 이 요청은 버려야 한다.
    bool ReplaceSet(const ShaderSet& previous, ShaderSet& next, const ContentHash& code,
                    const ContentHash& pixelCode) noexcept;

    // lease를 놓는다. 그 뒤로는 Work를 쓰지 않는다.
    void ReleaseSets() noexcept;

private:
    Result<void> CopyNames(graphics::PipelineBindingNames& names) noexcept;

    GraphicsPipelineRequest graphics_;
    ComputePipelineRequest compute_;
    Array<graphics::VertexAttribute> attributes_;
    Array<graphics::VertexStream> streams_;
    Array<char> names_;
    // lease를 쥔 집합이다.
    ShaderSet* set_ = nullptr;
    ShaderSet* pixelSet_ = nullptr;
    bool isCompute_ = false;
};

} // namespace rocks::render
