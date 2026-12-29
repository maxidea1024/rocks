#pragma once

#include <ControlRig/RigElementKey.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

// UE rig의 요소와 변수가 Rocks에서 갖는 이름이다(Docs/Design/UnrealExchange 27.4절). '/'는 모듈의
// 경계라 '_'로 바꾸고, 앞에 정한 이름과 겹치면 뒤에 _1부터 붙인다.
//
// 바꿀 것이 없는 이름을 먼저 더하면 그 이름들은 그대로 남는다:
//   for (const bool isChanged : {false, true}) {
//       for (각 요소) { if (ExchangeRigNames::NeedsChange(text) == isChanged) { names.Add({kind,
//       name}, text); } }
//   }
class ExchangeRigNames {
public:
    ExchangeRigNames(NamePool& pool, Allocator& allocator) noexcept
        : allocator_(allocator), pool_(pool), renamed_(allocator), used_(allocator) {
    }

    ExchangeRigNames(const ExchangeRigNames&) = delete;
    ExchangeRigNames& operator=(const ExchangeRigNames&) = delete;

    static bool NeedsChange(StringView text) noexcept {
        return text.Contains("/");
    }

    // source(글자는 text)의 이름을 정해 돌려준다. 오류: InvalidArgument(이름이 될 수 없는 글자),
    // 할당 실패.
    Result<Name> Add(const RigElementKey& source, StringView text) noexcept;

    // Add가 정한 이름이다. 더하지 않은 것은 그대로다.
    Name Find(const RigElementKey& source) const noexcept {
        const Name* const renamed = renamed_.Find(source);
        return renamed != nullptr ? *renamed : source.name;
    }

private:
    Allocator& allocator_;
    NamePool& pool_;
    // 바뀐 것만 있다.
    HashMap<RigElementKey, Name> renamed_;
    HashSet<RigElementKey> used_;
};

} // namespace rocks::exchange_detail
