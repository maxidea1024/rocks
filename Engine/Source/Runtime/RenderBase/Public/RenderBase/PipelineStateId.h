#pragma once

#include <Base/Types.h>

namespace rocks::render {

class PipelineCache;
class PipelineStateRecord;

// 캐시에 등록한 고정 기능 상태의 번호다(Docs/Design/Renderer 59.3절, UE
// FGraphicsMinimalPipelineStateId 대응). 상태는 수백 byte이고 slot 이름이 72개라, 그리기마다 읽어
// 키를 만들면 찾는 값보다 비싸다. 상태를 루프 밖에서 한 번 등록하고 그리기마다 이 번호로 찾는다.
//
// 번호를 준 캐시에서만, 그 캐시가 살아 있는 동안 쓴다. 다른 캐시에 주면 InvalidArgument다.
// 셰이더를 다시 컴파일하거나 PipelineCache::Clear를 불러도 그대로 쓸 수 있다.
//
// 사용 예:
//   const auto state = cache.AddState(desc);
//   if (!state) { return Result<void>::Failure(state.Error()); }
//   for (const Draw& draw : draws) {
//       auto pipeline = cache.FindOrCreate(draw.shaders, state.Value());
//   }
class PipelineStateId {
public:
    constexpr PipelineStateId() noexcept = default;

    // AddState가 준 번호인가다. 기본 생성한 것은 거짓이다.
    constexpr bool IsValid() const noexcept {
        return record_ != nullptr;
    }

    friend constexpr bool operator==(const PipelineStateId&,
                                     const PipelineStateId&) noexcept = default;

private:
    friend class PipelineCache;

    constexpr PipelineStateId(const PipelineStateRecord* record, uint64 cache) noexcept
        : record_(record), cache_(cache) {
    }

    const PipelineStateRecord* record_ = nullptr;
    // 번호를 준 캐시의 일련번호다. 다른 캐시의 record_를 읽지 않도록 먼저 견준다.
    uint64 cache_ = 0;
};

} // namespace rocks::render
