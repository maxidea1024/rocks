#pragma once

#include <Core/Containers/Array.h>
#include <InputActions/InputKey.h>
#include <Localization/Text.h>

namespace rocks::ui {

// 입력 액션 하나의 표시 snapshot이다(Docs/Design/UiToolkit 51.7절 UG3b 3항). 플레이어 평가기
// 표에서 복사한 값이라 PC 빌림 밖에서 읽는다 — 라우터(generic 판정)와 동작 아이콘·표시줄 위젯이
// 쓴다.
//
// - keys: 지금 바인딩의 key(바인딩 순서, 같은 key는 한 번). 장치마다 첫 key가 아이콘이다.
// - description: 액션 설정의 description(표시 이름의 마지막 대안).
// - navBarPriority·isGeneric: ScreenActionMetadata 값.
struct ScreenActionInfo {
    explicit ScreenActionInfo(Allocator& allocator) noexcept : keys(allocator) {
    }

    // other의 값으로 바꾼다. 오류: keys 할당 실패 OutOfMemory(그때 이 값은 바뀌지 않는다).
    Result<void> TryAssign(const ScreenActionInfo& other) noexcept {
        Array<input::InputKey> copied(keys.GetAllocator());
        if (auto reserved = copied.TryReserve(other.keys.Size()); !reserved) {
            return reserved;
        }

        for (const input::InputKey& key : other.keys) {
            (void)copied.TryPushBack(key);
        }

        keys = Move(copied);
        description = other.description.Clone();
        navBarPriority = other.navBarPriority;
        isGeneric = other.isGeneric;
        return Result<void>::Success();
    }

    Array<input::InputKey> keys;
    Text description;
    int32 navBarPriority = 0;
    bool isGeneric = true;
};

} // namespace rocks::ui
