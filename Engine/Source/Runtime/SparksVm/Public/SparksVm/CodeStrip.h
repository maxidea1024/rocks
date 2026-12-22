#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::sparks {

// 대상 빌드에서 뺀 코드다(Docs/Design/SparksLanguage 14.7절). 컴파일러가 이 값으로 본문을 빼고,
// 프로그램 목록이 적고, 게임 session이 자기 실행 파일과 대조한다.
//
// 사용 예(Client 타깃용 컴파일):
//   compilation.SetCodeStrip(CodeStrip::Server);   // 서버 RPC 본문·권한 구역을 뺀다
enum class CodeStrip : uint8 {
    None,   // 빼지 않음(Game·Editor 타깃)
    Server, // 서버 전용 코드(Client 타깃)
    Client  // 클라이언트 전용 코드(Server 타깃)
};

// 도구 인자·프로그램 목록의 이름(`server`·`client`)이다. None은 빈 글자다(적지 않는다).
constexpr StringView CodeStripName(CodeStrip strip) noexcept {
    return strip == CodeStrip::Server   ? StringView("server")
           : strip == CodeStrip::Client ? StringView("client")
                                        : StringView();
}

// 이름(`server`·`client`)을 strip에 읽는다. 그 밖의 글자(빈 글자 포함)면 거짓이고 strip은 그대로다.
constexpr bool ParseCodeStrip(StringView name, CodeStrip& strip) noexcept {
    if (name == CodeStripName(CodeStrip::Server)) {
        strip = CodeStrip::Server;
        return true;
    }

    if (name == CodeStripName(CodeStrip::Client)) {
        strip = CodeStrip::Client;
        return true;
    }

    return false;
}

// strip으로 만든 프로그램을 그 코드가 있는 실행 파일(serverCode·clientCode —
// ROCKS_WITH_SERVER_CODE·ROCKS_WITH_CLIENT_CODE)에서 돌려도 되는지다. 뺀 코드가 필요한 실행
// 파일이면 거짓이다. 빼지 않은 프로그램은 어디서나 된다.
constexpr bool CodeStripRuns(CodeStrip strip, bool serverCode, bool clientCode) noexcept {
    return strip == CodeStrip::None || (strip == CodeStrip::Server ? !serverCode : !clientCode);
}

} // namespace rocks::sparks
