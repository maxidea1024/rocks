#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// 포트 이미터 의존 이름 가운데 시스템 slot에 없는 것 하나다(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.8절). 쿠킹이 Warning으로 알리고 건너뛴다.
// - emitter: 의존을 낸 이미터 slot 번호(compiled.emitters 차례)다.
// - dependency: 포트가 낸 이름 그대로다.
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
struct PlumePortMissingEmitter {
    explicit PlumePortMissingEmitter(Allocator& allocator) noexcept : dependency(allocator) {
    }

    int32 emitter = -1;
    String dependency;
};

} // namespace rocks
