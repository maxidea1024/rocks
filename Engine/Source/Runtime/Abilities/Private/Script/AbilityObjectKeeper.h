#pragma once

#include "AbilityObjectRecord.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// 도는 능력이 붙잡지 않는 AbilityScriptObject를 붙잡는다(Docs/Design/Abilities 9.2절). World마다
// 하나고 AbilityWorldSystem이 갖는다.
class AbilityObjectKeeper {
public:
    explicit AbilityObjectKeeper(Allocator& allocator) noexcept;

    AbilityObjectKeeper(const AbilityObjectKeeper&) = delete;
    AbilityObjectKeeper& operator=(const AbilityObjectKeeper&) = delete;

    // owner가 비면 다음 프레임의 스크립트 단계까지다. 같은 owner에게 또 맡겨도 한 번이다. 오류:
    // owner가 record의 객체 자신이면 InvalidArgument, 이미 사라졌으면 Destroyed, 할당 실패.
    Result<void> Keep(const SharedPtr<AbilityObjectRecord>& record, ObjectHandle owner) noexcept;

    // 스크립트 단계 하나가 지났다. 기한이 되거나 owner가 사라진 것을 놓는다.
    void Step(World& world) noexcept;

private:
    struct Kept {
        SharedPtr<AbilityObjectRecord> record{};
        ObjectHandle owner{};
    };

    // 이번 단계부터 붙잡은 것과 그 앞 단계부터 붙잡은 것이다.
    Array<SharedPtr<AbilityObjectRecord>> fresh_;
    Array<SharedPtr<AbilityObjectRecord>> older_;
    Array<Kept> owned_;
};

} // namespace rocks::detail
