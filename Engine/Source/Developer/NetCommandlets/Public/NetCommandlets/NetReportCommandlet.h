#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::net {

enum class NetReportFormat : uint8 {
    Text,
    Json,
    Csv,
};

struct NetReportOptions {
    NetReportFormat format = NetReportFormat::Text;
    // 0이 아니면 이 연결만 본다.
    uint32 connection = 0;
    // 참이면 요약 대신 packetNumber번 패킷의 구조를 쓴다(보낸 것과 받은 것이 모두 나올 수 있다).
    bool showPacket = false;
    uint64 packetNumber = 0;
    // 참이면 요약 대신 연결 이벤트 이력을 쓴다.
    bool showEvents = false;
    // 참이면 요약 대신 타입과 필드와 RPC의 표만 쓴다. CSV의 요약에는 이 표가 없다.
    bool showNotes = false;
    // 글로 쓰는 표의 줄 수다. JSON과 CSV에는 모두 있다.
    uint32 top = 20;
    // 참이면 요약 대신 이 객체의 레코드와 RPC를 시각 차례로 쓴다. 세대를 정하지 않으면 그 번호를 쓴
    // 모두다.
    bool showObject = false;
    uint32 objectIndex = 0;
    bool hasGeneration = false;
    uint8 objectGeneration = 0;
    // 참이면 요약 대신 before와 견준다. before와 file은 저마다 캡처이거나 이 함수가 JSON으로 쓴
    // 요약이다. connection은 file에만 든다.
    bool showDiff = false;
    Span<const uint8> before{};
};

// 캡처 파일(.rnetcap)의 내용을 보고로 쓴다(Docs/Design/GameNetworking 10.10절). 요약은 기간, 패킷·
// byte, frame 종류별 양, 패킷 크기 분포, 손실과 RTT의 초 단위 흐름이다. 손실과 RTT는 캡처에 든
// ACK로 다시 셈한 값이라 캡처가 시작하기 전의 패킷은 빠진다. 쪽지가 있는 캡처(net.capture.notes)면
// 어느 타입과 필드와 RPC가 몇 bit를 썼는지도 있다(7.67절).
//
// 오류: 파일이 잘렸거나 틀리면 CorruptData, 형식 version이 다르면 Unsupported, 찾는 패킷이나
// 객체가 없으면 NotFound, JSON에서 연결 하나를 고르라고 하면 InvalidArgument, OutOfMemory.
ROCKS_NETCOMMANDLETS_API Result<void> WriteNetReport(Span<const uint8> file,
                                                     const NetReportOptions& options,
                                                     StringBuilderBase& out) noexcept;

// net-report <capture.rnetcap> [--conn <번호>] [--packet <번호> | --conn-events | --notes |
//            --object <번호[.세대]> | --diff <앞의 캡처나 JSON>] [--top <수>]
//            [--format text|json|csv]
// 보고를 표준 출력에 쓴다. 종료 코드는 성공 0, 파일·내용 오류 1, 사용법 오류 2다. context는 쓰지
// 않는다.
ROCKS_NETCOMMANDLETS_API Result<int32>
RunNetReportCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

} // namespace rocks::net
