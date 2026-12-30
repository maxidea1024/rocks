#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 변환 노드의 성분 연결 하나다(6.11.3절 — Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE
// FNiagaraConvertConnection). 성분은 이름 경로의 마지막 이름이다("X"·"Y"… — 비면 핀 전체).
ROCKS_STRUCT()
struct PlumeConvertConnection {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name fromPin;
    ROCKS_PROPERTY() Name fromComponent;
    ROCKS_PROPERTY() Name toPin;
    ROCKS_PROPERTY() Name toComponent;
};

} // namespace rocks
