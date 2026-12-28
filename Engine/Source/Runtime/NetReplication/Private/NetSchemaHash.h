#pragma once

#include <NetReplication/NetSchema.h>

namespace rocks::net {

// schema의 정규 표현을 해시한다(Docs/Design/GameNetworking 6.2·6.16절). 양쪽 빌드의 bit 배치나 뜻이
// 달라지는 것은 모두 넣고, 이름은 넣지 않는다.
ContentHash HashNetSchema(const NetSchema& schema) noexcept;

// 필드 하나의 정규 표현이다. 몇 번째 필드인지는 넣지 않는다.
ContentHash HashNetSchemaField(const NetSchema& schema, usize field) noexcept;

} // namespace rocks::net
