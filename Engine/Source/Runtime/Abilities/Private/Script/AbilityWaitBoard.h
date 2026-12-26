#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::detail {

struct AbilityWaitRecord;

// 스크립트에 알릴 기다리기의 목록이다(Docs/Design/Abilities 9.5절). World마다 하나고
// AbilityWorldSystem이 갖는다. 기다리기만 하는 것은 여기 없으므로 프레임의 비용은 올라온
// 수만큼이다.
class AbilityWaitBoard {
public:
    explicit AbilityWaitBoard(Allocator& allocator) noexcept;

    AbilityWaitBoard(const AbilityWaitBoard&) = delete;
    AbilityWaitBoard& operator=(const AbilityWaitBoard&) = delete;

    // 기다리기 하나가 올라올 자리를 잡는다. 그것이 사라질 때 Release를 부른다. 그래서 올릴 때는
    // 실패하지 않는다. 오류: Close 뒤면 NotReady, 할당 실패.
    Result<void> Reserve() noexcept;
    void Release() noexcept;

    // 다음 Send가 record를 알린다. 이미 올렸거나 Close 뒤면 아무 일도 없다.
    void Post(const SharedPtr<AbilityWaitRecord>& record) noexcept;

    // 올라온 것을 알린다. 스크립트 단계의 재개 앞에서 부른다. 끝난 것은 다음 Send까지 붙잡는다.
    void Send() noexcept;

    // 모두 놓는다. World가 끝날 때 부른다.
    void Close() noexcept;

private:
    using Records = Array<SharedPtr<AbilityWaitRecord>>;

    Records posted_;
    // 지금 알리는 것이다.
    Records sending_;
    // 지난 Send가 끝을 알린 것이다. 그 단계의 스크립트가 결과를 읽는다.
    Records sent_;
    // 자리를 잡은 수다. 세 목록은 저마다 이만큼의 자리가 있다.
    usize live_ = 0;
    bool closed_ = false;
};

} // namespace rocks::detail
