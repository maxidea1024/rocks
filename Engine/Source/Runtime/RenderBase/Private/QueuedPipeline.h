#pragma once

#include "PipelineWork.h"

#include <Core/Hash/ContentHash.h>

namespace rocks::render {

// 차례를 기다리는 요청이다(Docs/Design/PipelinePrewarm 5.3절). 상태는 캐시에 등록한 것을 가리키므로
// 베낄 것이 없다. 만들 때까지 집합이 사라지지 않도록 두 집합의 lease를 쥔다.
class QueuedPipeline final {
public:
    QueuedPipeline() noexcept = default;
    ~QueuedPipeline() noexcept;
    QueuedPipeline(const QueuedPipeline&) = delete;
    QueuedPipeline& operator=(const QueuedPipeline&) = delete;

    // work의 집합에 lease를 쥔다. 한 번만 부른다. 집합이 회수되었으면 Destroyed다.
    Result<void> Assign(const PipelineWork& work) noexcept;

    const PipelineWork& Work() const noexcept {
        return work_;
    }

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
    PipelineWork work_;
    // lease를 쥔 집합이다.
    ShaderSet* set_ = nullptr;
    ShaderSet* pixelSet_ = nullptr;
};

} // namespace rocks::render
