#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NetBots/NetBotCrowd.h>
#include <Platform/File.h>

namespace rocks::net {

// NetBot의 명령줄이다(Docs/Design/GameNetworking 7.58절). 글은 명령줄을 빌린다.
struct NetBotArguments {
    // 주소나 이름이다. 포트가 없으면 NetDefaultGamePort다.
    StringView host;
    uint32 count = 1;
    uint32 threads = 0;
    uint32 joinRate = 15;
    // 접속을 시작한 때부터 도는 시간이다. 0이면 끝내라고 할 때까지다.
    uint32 durationSeconds = 0;
    uint64 seed = 1;
    StringView name = "Bot ";
    // 서버가 이 공개키를 답해야 붙는다. net-query가 적는 16진수 64자다.
    bool hasKey = false;
    uint8 key[crypto::ChannelKeyBytes] = {};
    StringView password;
    StringView tokenPath;
    StringView levelsPath;
    NetBotLevels levels = NetBotLevels::None;
    // 0이 아니면 이 실행의 서버에만 붙는다. 서버의 지표와 명단 파일의 run이고 16진수 16자다.
    uint64 instance = 0;
    NetSimulationPreset simulation = NetSimulationPreset::None;
    StringView reportPath;
    // 표준 입력이 끝나면 나간다.
    bool exitsOnInputEnd = false;
};

ROCKS_NETBOTTOOL_API StringView NetBotUsage() noexcept;

// 봇을 붙이는 대신 용량을 재는 명령줄이다(7.59절).
struct NetSweepArguments {
    // 측정 파일과, 결과를 쓸 폴더다.
    StringView planPath;
    StringView outputPath;
    // 결과에 적을 커밋이다. 주지 않아도 된다.
    StringView commit;
};

// 인자에 --sweep이 있는지다. 있으면 ParseNetBotArguments가 아니라 아래로 읽는다.
ROCKS_NETBOTTOOL_API bool IsNetSweep(Span<const StringView> arguments) noexcept;

// 오류는 InvalidArgument이고 rejected가 그 인자의 이름이다.
ROCKS_NETBOTTOOL_API Result<NetSweepArguments>
ParseNetSweepArguments(Span<const StringView> arguments, StringView& rejected) noexcept;

// 인자를 읽는다. 오류는 InvalidArgument이고 rejected가 그 인자의 이름이다. 값은 담지 않는다.
// 비밀번호일 수 있다. 인자끼리 어긋나면(비밀번호나
// 토큰을 공개키 없이 줌, 둘을 함께 줌, 명단 파일 없이 레벨을 고름) 앞의 것이 rejected다.
// 시뮬레이터가 없는 구성에서 --sim을 주면 Unsupported다.
//
// 사용 예:
//   StringView rejected;
//   auto parsed = ParseNetBotArguments(context.Arguments(), rejected);
//   if (!parsed) { /* rejected와 NetBotUsage()를 적는다 */ }
ROCKS_NETBOTTOOL_API Result<NetBotArguments> ParseNetBotArguments(Span<const StringView> arguments,
                                                                  StringView& rejected) noexcept;

// 한 줄에 하나인 토큰 파일을 읽어 count개까지 담는다. 줄 끝의 CR은 떼고 빈 줄은 건너뛴다. 오류:
// 파일이 없으면 NotFound, count개보다 적으면 NotReady, 토큰이 NetMaxJoinTokenBytes보다 길면
// CapacityExceeded, 그 밖은 ReadWholeFile의 것.
ROCKS_NETBOTTOOL_API Result<void> ReadNetBotTokens(platform::FileSystem& files, StringView path,
                                                   uint32 count,
                                                   Array<Array<uint8>>& tokens) noexcept;

} // namespace rocks::net
