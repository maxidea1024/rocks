#pragma once

#include <Base/Types.h>

// 외부 모듈(게임 밖에서 들어온 Sparks 모듈)이 쓸 수 있는 기능의
// 분류다(Docs/Design/SparksRelease.ko.md 7.3절, SR-D15). 기능을 노출하는 쪽이 분류를 적고, 모듈을
// 적재할 때 ScriptHost::CheckModuleAccess가 모듈의 참조·선언 표를 모듈의 권한과 맞춰 본다. 게임
// 자신의 모듈은 이 검사를 받지 않는다.
namespace rocks {

// 노출된 기능 하나가 닿는 범위다.
enum class ScriptAccess : uint8 {
    // 분류하지 않았다. 권한과 상관없이 외부 모듈에 열지 않는다(새 기능을 더하고 분류를 잊어도
    // 열리지 않는다).
    Unspecified,
    // World 안의 상태만 읽고 쓴다. 모든 모듈이 쓴다.
    World,
    // 저장 파일이나 그 밖의 파일·장치에 닿는다(ScriptPermissions::Storage).
    Storage,
    // 게임 설정을 읽거나 바꾼다(ScriptPermissions::Configuration).
    Configuration,
    // 다른 기기와 주고받는다(ScriptPermissions::Network).
    Network
};

// 모듈 하나의 권한이다. None은 언어 12.8절의 `ModSafe`로, World 안의 상태만 다룬다.
enum class ScriptPermissions : uint32 {
    None = 0,
    // `Saves` 함수, 파일에 닿는 엔진 함수(ScriptEffects "io"), `@save` 필드.
    Storage = 1u << 0,
    // `Settings.Get`과 `@cvar` 필드.
    Configuration = 1u << 1,
    // `@net` 필드와 `@rpc` 함수.
    Network = 1u << 2
};

// ScriptPermissions의 알려진 비트 전부다.
inline constexpr uint32 KnownScriptPermissions = (1u << 3) - 1;

constexpr ScriptPermissions operator|(ScriptPermissions left, ScriptPermissions right) noexcept {
    return static_cast<ScriptPermissions>(static_cast<uint32>(left) | static_cast<uint32>(right));
}

// permissions가 needed의 권한을 모두 가지는지다.
constexpr bool HoldsScriptPermissions(ScriptPermissions permissions,
                                      ScriptPermissions needed) noexcept {
    return (static_cast<uint32>(needed) & ~static_cast<uint32>(permissions)) == 0;
}

// permissions를 가진 모듈이 access 분류의 기능을 쓸 수 있는지다.
constexpr bool AllowsScriptAccess(ScriptPermissions permissions, ScriptAccess access) noexcept {
    const auto has = [permissions](ScriptPermissions needed) noexcept {
        return (static_cast<uint32>(permissions) & static_cast<uint32>(needed)) != 0;
    };

    switch (access) {
    case ScriptAccess::World:
        return true;
    case ScriptAccess::Storage:
        return has(ScriptPermissions::Storage);
    case ScriptAccess::Configuration:
        return has(ScriptPermissions::Configuration);
    case ScriptAccess::Network:
        return has(ScriptPermissions::Network);
    case ScriptAccess::Unspecified:
        break;
    }

    return false;
}

// 엔진 함수의 schema flag(FunctionFlags)에서 분류를 정한다: 치트·편집기 함수는 외부 모듈에 열지
// 않고(Unspecified), 파일·장치에 닿는 함수(ScriptIo)는 Storage, 그 밖은 World다.
ROCKS_SCRIPTRUNTIME_API ScriptAccess ScriptAccessOfFunction(uint32 functionFlags) noexcept;

} // namespace rocks
