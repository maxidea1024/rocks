#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetBots/NetBot.h>

// 용량 측정 파일이다(Docs/Design/GameNetworking 7.59절).
namespace rocks::net {

// 도구가 아는 이름이다. NetSweepPlan::base에 언제나 있다.
inline constexpr StringView NetSweepConnections = "connections";
inline constexpr StringView NetSweepJoinRate = "joinRate";
inline constexpr StringView NetSweepServers = "servers";

// 한 기계에 띄우는 서버의 상한이다.
inline constexpr uint32 NetSweepMaxServers = 16;

// 이름 하나와 그 값(파일에 적은 글)이다.
struct NetSweepSetting {
    String name{NetAllocator()};
    String value{NetAllocator()};
};

// 기준값에서 이름 하나만 바꾸는 축이다.
struct NetSweepAxis {
    // NetSweepPlan::base의 번호다.
    usize setting = 0;
    // 가벼운 것부터다. 기준값도 제자리에 들어 있다.
    Array<String> values{NetAllocator()};
    usize baseIndex = 0;
};

// 이름의 값을 서버에 넘기는 법이다. "{}"가 값이 된다.
struct NetSweepPass {
    String name{NetAllocator()};
    String pattern{NetAllocator()};
};

struct NetSweepPlan {
    // 구분자가 없으면 함께 빌드한 프로그램의 이름이다.
    String program{NetAllocator()};
    Array<String> arguments{NetAllocator()};
    // 서버 i는 port + i에서 듣는다.
    uint16 port = 7777;
    Array<NetSweepSetting> base{NetAllocator()};
    Array<NetSweepAxis> axes{NetAllocator()};
    Array<NetSweepPass> passes{NetAllocator()};
    NetBotLevels levels = NetBotLevels::Persistent;
    uint32 warmSeconds = 30;
    uint32 measureSeconds = 120;
    uint32 runs = 3;
    // 쓸 논리 코어의 bit다. 0이면 나누지 않는다.
    uint64 serverCores = 0;
    uint64 botCores = 0;
    // 서버와 봇이 아닌 프로세스가 이보다 많은 core를 쓰면 그 실행은 오염된 것이다.
    double otherCpuCores = 0.5;
    // 참이면 들어와 있는 동안이 아니라 들어오는 동안을 잰다.
    bool measuresJoin = false;
};

// 한 측정점의 값이다. NetSweepPlan::base와 같은 차례다.
using NetSweepValues = Array<StringView>;

// 측정 파일을 읽는다. 모르는 칸이나 넘길 수 없는 이름이 있으면 읽지 않는다. 오류: 글이 틀리면
// CorruptData이고 why에 줄과 까닭을 쓴다. 그 밖은 OutOfMemory.
//
// 사용 예:
//   NetSweepPlan plan;
//   StringBuilder<> why(NetAllocator());
//   if (auto read = TryReadNetSweepPlan(text, plan, why); !read) { /* why를 적는다 */ }
ROCKS_NETBOTTOOL_API Result<void> TryReadNetSweepPlan(StringView text, NetSweepPlan& plan,
                                                      StringBuilderBase& why) noexcept;

// axis의 index번째 값으로 바꾼 측정점이다. axis가 null이면 기준 점이다. 글은 plan을 빌린다.
ROCKS_NETBOTTOOL_API Result<void> TryMakeNetSweepValues(const NetSweepPlan& plan,
                                                        const NetSweepAxis* axis, usize index,
                                                        NetSweepValues& values) noexcept;

// name의 값이다. 없으면 빈 글이다.
ROCKS_NETBOTTOOL_API StringView FindNetSweepValue(const NetSweepPlan& plan,
                                                  Span<const StringView> values,
                                                  StringView name) noexcept;

// 위의 값을 수로 읽는다. 아는 이름은 언제나 읽힌다. 없거나 수가 아니면 missing이다.
ROCKS_NETBOTTOOL_API uint32 ReadNetSweepNumber(const NetSweepPlan& plan,
                                               Span<const StringView> values, StringView name,
                                               uint32 missing) noexcept;

// 도구가 서버마다 정하는 것이다.
struct NetSweepServerFiles {
    uint16 port = 0;
    StringView metrics;
    StringView levels;
};

// 도구가 언제나 정하는 CVar 가운데 조건으로 적을 것이다. 접속의 한도는 봇이 모두 한 주소에서
// 들어오므로 푼다.
ROCKS_NETBOTTOOL_API Result<void> AppendNetSweepSettings(uint32 connections,
                                                         Array<NetSweepSetting>& out) noexcept;

// 서버 하나의 명령줄이다. 파일의 args, pass, 도구가 정하는 것의 차례다. 같은 CVar면 뒤의 것이
// 이긴다.
ROCKS_NETBOTTOOL_API Result<void> AppendNetSweepServerArguments(const NetSweepPlan& plan,
                                                                Span<const StringView> values,
                                                                const NetSweepServerFiles& files,
                                                                Array<String>& out) noexcept;

} // namespace rocks::net
