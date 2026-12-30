#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <NetSession/NetSchemaExchange.h>

namespace rocks {
class TypeRegistry;
} // namespace rocks

// 타입이 달라 거절된 접속에서 어느 타입의 무엇이 다른지 찾아 적는다(Docs/Design/GameNetworking
// 6.69절 "불일치 진단"). 메시지는 NetSession/NetSchemaExchange.h다.
namespace rocks::net {

class NetSchemaDigest;
class NetSchemaTable;

// 접속하는 쪽이 보낼 목록이다. target은 비어 있어야 한다. 오류: OutOfMemory.
ROCKS_NETGAME_API Result<void> ListSchemaTypes(const NetSchemaDigest& digest,
                                               Array<NetSchemaListType>& target) noexcept;

// 서버의 타입과 상대의 목록을 견주어 target에 채운다. 한쪽에만 있는 타입이 앞이다. 앞쪽의 다른 타입
// 몇에는 table(digest를 만든 표)에서 읽은 필드를 붙인다. table이 null이면 붙이지 않는다. 이름은
// 등록된 타입의 것을 가리킨다. 오류: OutOfMemory.
ROCKS_NETGAME_API Result<void> CompareSchemas(const NetSchemaDigest& digest,
                                              const NetSchemaTable* table, TypeRegistry& types,
                                              const NetSchemaList& theirs,
                                              NetSchemaDiff& target) noexcept;

// 다른 것을 사람이 읽는 줄들로 out에 쓴다. 줄은 \n으로 끝난다. client가 null이면 서버 쪽 글이다.
// 접속하는 쪽이면 제 타입의 이름과, clientTable이 있으면 필드의 차이까지 쓴다. 오류: out의 것.
//
// 사용 예:
//   only the server has: Door, Lift
//   different: Player, Barrel
//   Player: 'health' differs; only the server has rpc 'Aim'
//   Barrel: the fields and RPCs are the same, so its default values or declared subobjects differ
ROCKS_NETGAME_API Result<void> DescribeSchemaDiff(const NetSchemaDiff& diff, TypeRegistry& types,
                                                  const NetSchemaDigest* client,
                                                  const NetSchemaTable* clientTable,
                                                  StringBuilderBase& out) noexcept;

// text의 줄마다 visitor(StringView)를 부른다.
template <class Visitor>
void ForEachLine(StringView text, Visitor&& visitor) noexcept {
    usize start = 0;
    for (usize index = 0; index < text.ByteCount(); ++index) {
        if (text.Data()[index] == '\n') {
            visitor(StringView(text.Data() + start, index - start));
            start = index + 1;
        }
    }
}

} // namespace rocks::net
