#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과 채널 원소의 변수 하나다(UE FNiagaraDataChannelVariable — 12.14.4·12.14.5절,
// Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md).
// type은 PlumeTypeRegistry 이름이다. 게임 쪽 저장 타입은 PlumeChannelLayout이 정한다
// (float·vec·quat·position은 double — PUD571).
ROCKS_STRUCT()
struct PlumeChannelVariable {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() Name type;
#if ROCKS_WITH_EDITOR_DATA
    // 이름·타입을 바꿀 때마다 편집기가 새로 발급하는 표지다(UE FGuid Version — PUD570). 빈 값은
    // 정하지 않음이다. 런타임은 읽지 않는다(효과 포트 함수 핀이 따라가는 데 쓴다 — PU11c1).
    ROCKS_PROPERTY(EditorOnly) Guid version;
#endif
};

} // namespace rocks
