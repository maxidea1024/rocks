#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class PlumeChannelScriptReader;

// Sparks 구독 알림이다(Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md
// 12.14.9절 — UE FNDCSubscriptionInfo·OnNewElements). reader는 새 원소의 사본이다(번호 0부터
// count − 1 — 알림을 언제 받든 값이 같다). first·last는 그 소비 직후 채널 안 번호다.
ROCKS_STRUCT(ScriptType)
struct PlumeChannelScriptUpdate {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptReadOnly) WeakObjectRef<PlumeChannelScriptReader> reader;
    ROCKS_PROPERTY(ScriptReadOnly) int32 first = 0;
    ROCKS_PROPERTY(ScriptReadOnly) int32 last = 0;
    ROCKS_PROPERTY(ScriptReadOnly) int32 count = 0;
};

} // namespace rocks
