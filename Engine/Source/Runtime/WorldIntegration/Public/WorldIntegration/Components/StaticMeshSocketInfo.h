#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 정적 메시 소켓 하나의 로드 사본이다(Docs/Design/EngineRuntime 30.3.1절).
struct StaticMeshSocketInfo {
    explicit StaticMeshSocketInfo(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    // 메시 공간(cm)의 자리다.
    Transform local;
};

// 메시 하나의 소켓 전부다. 같은 메시의 컴포넌트들이 나누고, 만든 뒤에는 바꾸지 않는다.
//
// 사용 예:
//   if (const StaticMeshSocketInfo* muzzle = info.sockets->Find("Muzzle")) { ... }
struct ROCKS_WORLDINTEGRATION_API StaticMeshSocketSet {
    explicit StaticMeshSocketSet(Allocator& allocator) noexcept : sockets(allocator) {
    }

    // 없으면 null이다. 이름은 Name처럼 대소문자를 가리지 않는다. 같은 이름이 둘이면 앞의 것이다.
    const StaticMeshSocketInfo* Find(StringView name) const noexcept;

    Array<StaticMeshSocketInfo> sockets;
};

} // namespace rocks
