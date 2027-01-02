#pragma once

#include "PipelineWork.h"

#include <RenderBase/PipelineCreationRecord.h>
#include <RenderBase/PipelineFailureText.h>

namespace rocks::render {

class PipelineCreationLog;

// 파이프라인 하나를 만든 결과다. 사라질 때 log가 있으면 record를 적는다. 로그를 쓸 수 있으므로
// 잠금보다 먼저 선언해 잠금을 놓은 뒤에 사라지게 한다.
struct PipelineMakeResult {
    PipelineMakeResult() noexcept = default;
    ~PipelineMakeResult() noexcept;
    PipelineMakeResult(const PipelineMakeResult&) = delete;
    PipelineMakeResult& operator=(const PipelineMakeResult&) = delete;

    Result<graphics::PipelineHandle> pipeline =
        Result<graphics::PipelineHandle>::Failure(ErrorCode::Destroyed);
    // 실패한 까닭이다.
    PipelineFailureText text;
    // log가 null이어도 셰이더 이름은 들어 있다.
    PipelineCreationRecord record;
    PipelineCreationLog* log = nullptr;
    // 사라질 때 실패를 Error나 Warning으로 적는가다(작업 스레드의 것만). 렌더 lane이 만든 실패는
    // 부른 쪽이 적는다.
    bool reportsFailure = false;
};

// 장치 셰이더를 얻어 파이프라인을 만든다. 잠금 밖에서 부르고, 두 집합은 그동안 살아 있어야 한다.
// context의 begin·end·user는 부르는 쪽이 채운다. 실패한 까닭은 장치가 context에 적은
// 것만 쓴다. Device::LastError는 장치에 하나라 다른 호출의 것일 수 있다.
//
// 만드는 동안 집합이 회수되면 장치가 사라진 셰이더를 거절할 수 있다. 셰이더의 잘못이 아니므로
// Destroyed로 바꾸고 기록하지 않는다.
void MakePipeline(graphics::Device& device, const PipelineWork& work,
                  graphics::PipelineCompileContext& context, PipelineMakeResult& made) noexcept;

} // namespace rocks::render
