#pragma once

#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>

namespace rocks::navigation {

// from의 이름을 to에 같은 글자로 넣는다. 설정 문맥과 World의 이름 pool은 다를 수 있고(패키지
// 게임), pool이 다른 Name은 글자가 같아도 다르다(Docs/Design/Navigation 12.3절). 빈 이름은 빈
// 이름이다. 오류: from에 없는 이름, OutOfMemory.
//
// 사용 예:
//   Result<Name> name = ReinternName(*settingsNames, *worldNames, config.name);
inline Result<Name> ReinternName(NamePool& from, NamePool& to, const Name& name) noexcept {
    if (name.IsNone() || &from == &to) {
        return Result<Name>::Success(name);
    }

    Result<NameLease> lease = from.Acquire(name);
    return lease ? to.TryIntern(lease.Value().View()) : Result<Name>::Failure(lease.Error());
}

} // namespace rocks::navigation
