#pragma once

#include <NetCommandlets/NetReportCommandlet.h>

namespace rocks::net {

// 두 캡처의 타입과 필드와 RPC를 이름으로 맞춰 견준다(Docs/Design/GameNetworking 7.67절). 어느
// 쪽이든 캡처 파일이나 net-report --format json의 결과다. options의 연결은 now에만 든다.
//
// 오류: 읽을 수 없으면 CorruptData, 캡처의 형식이 다르면 Unsupported, JSON에서 연결 하나를 고르라고
// 하면 InvalidArgument, OutOfMemory.
Result<void> WriteDiff(Span<const uint8> before, Span<const uint8> now,
                       const NetReportOptions& options, StringBuilderBase& out) noexcept;

} // namespace rocks::net
