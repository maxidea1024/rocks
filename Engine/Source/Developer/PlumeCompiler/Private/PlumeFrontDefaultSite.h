#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 연결된 기본값 핀을 컴파일하는 자리다(06.12.17 PU4f2d1a — Begin Defaults가 이 맵이다). MapGet이
// 기본값 연결 그래프를 기다리는 동안 번역기 표 위에 있다.
struct FrontDefaultSite {
    // 기본값을 푸는 MapGet(전역 노드 번호)과 그 틀이다.
    uint32 node = 0;
    uint32 frame = 0;
    // Begin Defaults 맵 사슬 머리다: 호출 틀이면 호출 입구 맵, 단계·이미터 틀이면 MapGet 자리 맵.
    uint32 head = 0;
};

} // namespace rocks::plume_compiler_detail
