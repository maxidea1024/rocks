#pragma once

#include <Base/Types.h>

namespace rocks {

// 인스턴스 하나를 가리키는 안정 id다(UE FPrimitiveInstanceId — Docs/Design/EngineRuntime 43.11절).
// 인스턴스를 더할 때 정해지고, 다른 인스턴스를 지워 번호가 바뀌어도 그대로다. 가리키던 인스턴스를
// 지우면 무효가 된다. 같은 slot을 새 인스턴스가 받아도 세대가 달라 옛 id와 같지 않다(UE id에는
// 세대가 없다). 기본값은 어떤 인스턴스도 가리키지 않는다. 한 컴포넌트 안에서만 뜻이 있고 저장하지
// 않는다.
//
// 사용 예:
//   auto id = trees.GetInstanceId(index);            // 번호 → id
//   ...                                              // 다른 나무를 지운다
//   auto now = trees.FindInstance(id.Value());       // id → 지금 번호, 지웠으면 StaleHandle
struct PrimitiveInstanceId {
    // 인스턴스가 놓인 자리다. 렌더 상태가 인스턴스 값을 두는 자리이기도 하다.
    uint32 slot = 0;
    // 자리를 새로 받을 때마다 커진다. 0은 빈 값이다.
    uint32 generation = 0;

    bool IsNull() const noexcept {
        return generation == 0;
    }

    friend bool operator==(PrimitiveInstanceId, PrimitiveInstanceId) = default;
};

} // namespace rocks
