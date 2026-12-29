#pragma once

#include "ExchangeRigContext.h"

#include <ControlRig/ControlRigControl.h>

namespace rocks::exchange_detail {

struct ExchangeRigControl {
    explicit ExchangeRigControl(Allocator& allocator) noexcept : control(allocator) {
    }

    ControlRigControl control;
    // UE가 화면에 보이는 이름이다. 채널 노드가 이것으로 찾는다.
    Name displayName;
    // UE 편집기의 조작에만 쓰는 설정이 기본값과 다르다.
    bool hasEditorSettings = false;
};

// 컨트롤 요소 하나의 설정과 값을 읽는다(Docs/Design/UnrealExchange 28.4절). name은 문서 안의
// 이름이다. out.control.name은 부르는 쪽이 정한다.
//
// 경고: 쓸 수 없는 수, 다른 회전 차례와 회전 제한이 함께 있음. 오류: 형식이 틀림 CorruptBundle /
// CorruptData, OutOfMemory.
Result<void> ReadExchangeRigControl(ExchangeRigContext& context, JsonValue element, StringView name,
                                    ExchangeRigControl& out) noexcept;

} // namespace rocks::exchange_detail
