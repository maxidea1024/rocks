#pragma once

#include <Base/Types.h>
#include <RenderBase/PipelineCreationCause.h>
#include <ShaderCore/ShaderType.h>

namespace rocks::render {

// 파이프라인 하나를 만든 기록이다(Docs/Design/PipelinePrewarm 4장). 이름은 사본이라 셰이더 집합이
// 바뀐 뒤에도 읽을 수 있다.
struct PipelineCreationRecord {
    PipelineCreationCause cause = PipelineCreationCause::Missed;
    // 만들었는가다. 거짓이면 장치가 거절했다.
    bool created = true;
    // 만든 프레임의 번호다. PipelineCreationLog가 채운다. 프레임 밖이면 0이다.
    uint64 frame = 0;
    // 장치 셰이더의 첫 생성과 파이프라인 생성에 걸린 시간(ns)이다.
    uint64 driverNanoseconds = 0;
    // 렌더 lane이 그 때문에 멈춘 시간(ns)이다. 미리 만들었으면 0이다.
    uint64 blockedNanoseconds = 0;
    // 첫 셰이더(VS나 CS)의 머티리얼 묶음 id와 정점 입력 타입이다. 엔진 셰이더면 0이다.
    uint64 bundleId = 0;
    shader::VertexInputTypeId vertexInputType = shader::NoVertexInputType;
    // VS와 PS의 순서다. compute면 CS 하나이고 둘째 이름은 비어 있다.
    uint32 permutations[2] = {};
    char shaders[2][shader::MaxShaderTypeNameBytes + 1] = {};
};

} // namespace rocks::render
