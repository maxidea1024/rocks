#pragma once

#include <Base/Types.h>
#include <Graphics/DeviceTypes.h>

namespace rocks::render {

// 버퍼와 쓰기 텍스처를 번호로 묶는 compute 파이프라인이다. 번호는 셰이더의 바인딩 layout에서 나오며
// 셰이더마다, 퍼뮤테이션마다 다르다(RenderBase/ComputePipelineState.h). 그래서 파이프라인과 번호를
// 한 값으로 들고 다닌다. OpenSlottedCompute가 채운다.
//
// 사용 예:
//   commands.SetPipeline(opened.pipeline);
//   commands.SetBufferView(opened.reads[0], input);           // 여는 쪽이 준 이름의 차례다
//   commands.SetWritableBufferView(opened.writes[0], output);
struct SlottedComputePipeline {
    static constexpr uint32 MaxReads = 4;
    static constexpr uint32 MaxWrites = 2;

    graphics::PipelineHandle pipeline;
    // 셰이더 집합의 항목 번호다. 읽기 텍스처와 상수 블록의 slot을 찾을 때 쓴다.
    uint32 entry = 0;
    // 읽기 버퍼의 slot이다.
    uint32 reads[MaxReads] = {};
    // 쓰기 버퍼와 쓰기 텍스처의 slot이다.
    uint32 writes[MaxWrites] = {};
    // 셰이더가 그리기별 상수를 읽는가다. 읽지 않으면 보내지 않는다.
    bool sendsConstants = false;
};

} // namespace rocks::render
