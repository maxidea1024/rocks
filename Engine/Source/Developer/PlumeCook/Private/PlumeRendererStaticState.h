#pragma once

#include <Core/Optional.h>

namespace rocks {

// 렌더러 하나의 enabled 판정 입력이다(PlumeReadRendererStaticState —
// Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md 10.19.4.4절).
// - enabled: 렌더러 enabled 칸이다.
// - bound: enabledBinding.rootName이 비지 않았다.
// - saved: 저장 칸 resolvedStaticEnabled다(비면 없음).
// - compiled: 컴파일 결과로 푼 static 값이다(묶이지 않았거나 Resolved가 아니면 없음).
// - sharedConflict: 같은 렌더러 객체를 여러 slot이 쓰고 slot마다 compiled가 달라 compiled를 비웠다
//   (PlumeReadSystemRendererStaticStates — 풀이의 Conflict와 같다).
struct PlumeRendererStaticState {
    bool enabled = true;
    bool bound = false;
    Optional<bool> saved;
    Optional<bool> compiled;
    bool sharedConflict = false;
};

} // namespace rocks
