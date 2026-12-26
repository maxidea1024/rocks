#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::plume_cook_test {

// UE 에디터 패키지가 저장한 커브 DI LUT 하나다(Docs/Design/Plume/09-DataPorts/
// 09.11-Pu8eCurvePorts.ko.md 9.11.9절 — 생성 헤더 PlumeCurveUeLuts.h의 원소).
// - script: 엔진 원본 경로(generate_library.py 목록의 path).
// - node: 포트 기본값을 가진 Input 노드 Guid 글.
// - input: Input 노드 이름(UE export 이름과 다를 수 있다).
// - portClass: Rocks 포트 class 이름(CurvePort 등).
// - minTime·maxTime·invTimeRange·samplesMinusOne: UE LUTMinTime·LUTMaxTime·LUTInvTimeRange·
//   LUTNumSamplesMinusOne의 float bit.
// - values·valueCount: UE ShaderLUT의 float bit(성분 순서 그대로).
struct PlumeCurveUeLut {
    StringView script;
    StringView node;
    StringView input;
    StringView portClass;
    uint32 minTime = 0;
    uint32 maxTime = 0;
    uint32 invTimeRange = 0;
    uint32 samplesMinusOne = 0;
    const uint32* values = nullptr;
    usize valueCount = 0;
};

} // namespace rocks::plume_cook_test
