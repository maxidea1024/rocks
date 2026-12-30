#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Platform/Sync.h>

namespace rocks {

class NamePool;

// 노드가 실행 중에 새로 만드는 이름의 수를 세고 막는다(Docs/Design/ControlRig 10.7절). 이름 풀의
// 이름은 지워지지 않고 엔진 전체가 함께 쓴다. 매 프레임 새 이름을 만드는 잘못된 rig가 풀을 채우지
// 못하게 한다. 여러 스레드가 함께 써도 된다.
class ROCKS_CONTROLRIG_API RigNameBudget {
public:
    static constexpr uint32 DefaultLimit = 16384;

    explicit constexpr RigNameBudget(uint32 limit = DefaultLimit) noexcept : limit_(limit) {
    }

    RigNameBudget(const RigNameBudget&) = delete;
    RigNameBudget& operator=(const RigNameBudget&) = delete;

    // text의 이름을 names에서 찾고, 없으면 만든다. 이미 있는 이름은 세지 않는다. 여러 스레드가 같은
    // 새 이름을 함께 만들어도 한 번만 센다.
    //
    // remaining은 부른 쪽이 더 만들 수 있는 이름의 수다. 새로 만들었으면 하나 준다.
    //
    // 오류: CapacityExceeded(remaining이 0이거나, 이 한도나 풀이 찼다), InvalidArgument(UTF-8이
    // 아니다), OutOfMemory. 실패하면 세지 않는다.
    Result<Name> FindOrMake(NamePool& names, StringView text, uint32& remaining) noexcept;

    // FindOrMake와 같고, 이름의 글이 대소문자까지 text와 같다. 이름은 대소문자를 구별하지 않으므로
    // FindOrMake는 대소문자가 다른 글의 이름을 줄 수 있다. 글을 그대로 옮길 때 쓴다. 대소문자만
    // 다른 이름을 새로 만들어도 하나로 센다. 풀의 잠금을 한 번 더 지난다.
    //
    // 예: 풀에 "Attack"만 있을 때 "attack"을 물으면 "Attack"과 같은(==) 이름이고 글은 "attack"이다.
    Result<Name> FindOrMakeExact(NamePool& names, StringView text, uint32& remaining) noexcept;

    // 지금까지 만든 이름의 수다.
    uint32 Count() const noexcept;

private:
    Result<Name> Make(NamePool& names, StringView text, bool isExact, uint32& remaining) noexcept;

    uint32 limit_;
    mutable platform::Mutex mutex_;
    uint32 count_ ROCKS_GUARDED_BY(mutex_) = 0;
};

// 엔진의 모든 rig가 함께 쓰는 것이다.
ROCKS_CONTROLRIG_API RigNameBudget& EngineRigNameBudget() noexcept;

} // namespace rocks
