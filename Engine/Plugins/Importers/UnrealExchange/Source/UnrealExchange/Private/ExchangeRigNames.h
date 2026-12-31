#pragma once

#include <ControlRig/RigElementKey.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

// UE rig의 요소와 변수가 Rocks에서 갖는 이름이다(Docs/Design/UnrealExchange 28.4절). '/'는 모듈의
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
        : allocator_(allocator), pool_(pool), renamed_(allocator), oldNames_(allocator),
          used_(allocator), numbers_(allocator) {
    }

    ExchangeRigNames(const ExchangeRigNames&) = delete;
    ExchangeRigNames& operator=(const ExchangeRigNames&) = delete;

    static bool NeedsChange(StringView text) noexcept {
        return text.Contains("/");
    }

    // UE의 변수나 커넥터 text의 칸 path가 겹치지 않을 때 갖는 이름이다: "text.path"에서 '/'를 '_'로
    // 바꾼 것이다. 다른 rig의 이름은 그 rig가 무엇과 겹쳤는지 알 수 없어 이것으로 찾는다. 칸이
    // 하나인 타입은 path가 비어 있다. 오류: Add와 같다.
    static Result<Name> CellName(NamePool& pool, Allocator& allocator, StringView text,
                                 StringView path) noexcept;

    // source(글자는 text)의 이름을 정해 돌려준다. 오류: InvalidArgument(이름이 될 수 없는 글자),
    // NamePool과 할당의 오류.
    Result<Name> Add(const RigElementKey& source, StringView text) noexcept;

    // Add가 정한 이름이다. 더하지 않은 것은 그대로다.
    Name Find(const RigElementKey& source) const noexcept {
        const Name* const renamed = renamed_.Find(source);
        return renamed != nullptr ? *renamed : source.name;
    }

    // 종류가 무엇이든 name을 다른 이름으로 바꾼 적이 있는지다. 종류를 모르는 값이 옛 이름을 담고
    // 있는지 볼 때 쓴다.
    bool IsOldName(Name name) const noexcept {
        return oldNames_.Contains(name);
    }

private:
    Allocator& allocator_;
    NamePool& pool_;
    // 바뀐 것만 있다.
    HashMap<RigElementKey, Name> renamed_;
    HashSet<Name> oldNames_;
    HashSet<RigElementKey> used_;
    // 겹친 이름 → 마지막으로 붙인 번호다. 같은 이름이 많아도 1부터 다시 세지 않는다.
    HashMap<RigElementKey, uint32> numbers_;
};

} // namespace rocks::exchange_detail
