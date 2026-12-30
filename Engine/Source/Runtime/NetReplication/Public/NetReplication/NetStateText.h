#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringBuilder.h>
#include <NetReplication/NetObjectId.h>
#include <Object/ObjectHandle.h>

namespace rocks::net {

class NetSchemaTable;
class NetStateStore;

// 복제를 사람이 읽는 글로 쓴다(Docs/Design/GameNetworking 6.41–6.44절). 콘솔 명령 net.object,
// net.schemas, net.top, net.dump_state가 쓴다. 모두 읽기만 하고 게임 코드를 부르지 않는다.

// NetServerReplication::DescribeTraffic이 무엇을 묶어 보이는지다.
enum class NetTrafficView : uint8 {
    Schemas, // 루트의 타입마다
    Objects,
    Fields,
};

// 객체의 표시 이름을 아는 쪽이다. 여러 객체를 적는 글이 하나씩 묻는다.
class NetObjectLabels {
public:
    // 이름이 있으면 빈칸 하나와 따옴표로 묶은 이름(AppendQuoted)을 붙인다. root는 이미 없어진 것일
    // 수 있다. 게임 코드를 부르지 않는다.
    virtual void AppendLabel(ObjectHandle root, StringBuilderBase& out) const noexcept = 0;

protected:
    ~NetObjectLabels() = default;
};

// 복제 객체 하나를 어떻게 쓰는지다.
struct NetObjectTextOptions {
    // 클래스 이름 뒤에 따옴표로 붙인다. 비우면 붙이지 않는다.
    StringView label{};
    // label이 비었을 때 묻는다. 없으면 이름을 붙이지 않는다.
    const NetObjectLabels* labels = nullptr;
    // 서버: 이 연결만 보인다. 0이면 모두다.
    uint32 connection = 0;
    // 서버: 연결 번호 - 1의 자리마다 대신 보일 번호다. 없거나 0인 자리는 연결 번호 그대로다.
    Span<const uint32> shownConnections{};
    // 클라이언트: 지금 시각이다. 얼마나 기다렸는지를 쓴다.
    uint64 nowNs = 0;
};

// "#12.3"(번호 12, generation 3)이다. null이면 "null"이다.
ROCKS_NETREPLICATION_API void AppendObjectId(StringBuilderBase& out, NetObjectId id) noexcept;

// text를 큰따옴표로 묶는다. 따옴표와 줄바꿈, 제어 문자, 글의 방향을 바꾸는 문자는 escape다. 상대가
// 보냈을 수 있는 글을 로그나 콘솔에 쓸 때 쓴다.
ROCKS_NETREPLICATION_API void AppendQuoted(StringBuilderBase& out, StringView text) noexcept;

// 표에 든 타입마다 한 줄이다(이름순): 필드 수, 상태 byte, 최대 bit, store에 있는 객체와 부분의 수,
// 해시의 앞 8자. 끝에 합계가 있다. 두 쪽의 출력을 견주면 어느 타입이 다른지 안다. 오류:
// OutOfMemory, out의 것.
ROCKS_NETREPLICATION_API Result<void> DescribeSchemas(const NetSchemaTable& table,
                                                      const NetStateStore& store,
                                                      StringBuilderBase& out) noexcept;

} // namespace rocks::net
