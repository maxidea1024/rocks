#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 시스템 컴파일 최적화 선택이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.7절, UE
// UNiagaraSystem의
// bBakeOutRapidIteration*·bTrimAttributes*·bCompressAttributes·bDisableDebugSwitches*). "OnCook"은
// 쿠킹 때만 켜는 값이고 기본값은 UE 생성자와 같다.
ROCKS_STRUCT()
struct PlumeCookOptions {
    ROCKS_GENERATED_BODY()

    // 즉시 상수를 상수로 접는다(5.4절).
    ROCKS_PROPERTY() bool bakeLiveConstants = false;
    ROCKS_PROPERTY() bool bakeLiveConstantsOnCook = true;
    // 읽는 곳 없는 속성을 뺀다.
    ROCKS_PROPERTY() bool trimAttributes = false;
    ROCKS_PROPERTY() bool trimAttributesOnCook = true;
    // 다듬기에서 입자 읽기 포트의 읽기를 무시한다.
    ROCKS_PROPERTY() bool ignoreParticleReadsForTrim = false;
    // float → half로 줄일 수 있는 속성을 줄인다.
    ROCKS_PROPERTY() bool compressAttributes = false;
    // 디버그 static switch를 끈다.
    ROCKS_PROPERTY() bool disableDebugSwitches = false;
    ROCKS_PROPERTY() bool disableDebugSwitchesOnCook = true;
};

} // namespace rocks
