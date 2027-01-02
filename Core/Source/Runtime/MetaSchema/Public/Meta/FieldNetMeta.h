#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

// 복제 필드의 지정자 데이터다(Docs/Design/GameNetworking 6.2·6.16절). 메타 컴파일러가
// ROCKS_PROPERTY의 Replicated와 Net… 지정자를 이 값으로 싣고, NetReplication이 읽어 복제 schema를
// 만든다. 데이터만 있으므로 복제 필드가 있는 모듈은 NetReplication에 의존하지 않는다.
namespace rocks {

// 필드가 어느 연결에 가는지다(NetCondition).
enum class NetFieldCondition : uint8 {
    None,       // 범위에 든 모든 연결
    OwnerOnly,  // 소유 연결만
    SkipOwner,  // 소유 연결 말고 전부
    InitialOnly // 생성 레코드에만
};

// 값을 줄이는 방식이다(NetQuantize). 값은 schema 해시에 들어가므로 새 방식은 끝에 붙인다.
enum class NetQuantizeMode : uint8 {
    Default,   // 타입의 기본 방식
    Full,      // 줄이지 않는다(벡터·회전)
    Direction, // 길이를 버리고 방향만(Vec3)
    Scale      // 크기 배율(Vec3). 모두 1이면 1 bit, 셋이 같으면 하나만. 성분은 float로 줄인다
};

// 0이거나 거짓인 칸은 "지정하지 않음"이다.
//
// 사용 예:
//   // ROCKS_PROPERTY(Replicated, NetCondition = OwnerOnly, NetRange = "0..100") int32 charge;
//   constexpr FieldNetMeta ChargeNet{.condition = NetFieldCondition::OwnerOnly,
//                                    .hasRange = true,
//                                    .integerMinimum = 0,
//                                    .integerSpan = 100};
struct FieldNetMeta {
    NetFieldCondition condition = NetFieldCondition::None;
    NetQuantizeMode quantize = NetQuantizeMode::Default;
    bool predicted = false;
    // 클라이언트가 이 값을 보낸 tick을 화면에 보일 때 객체에 쓴다(NetAtViewTime, 9.25절).
    bool atViewTime = false;
    // struct 필드의 멤버마다 변경 bit를 따로 준다(NetSplit).
    bool split = false;
    // struct 필드의 갱신에서 상대가 이미 가진 멤버를 뺀다(NetDelta, 7.72절). 받는 쪽에서는 언제나
    // struct 하나로 바뀐다.
    bool delta = false;
    // 입력 struct의 멤버다(NetEdge). 기본값이 아니면 그 tick에 눌린 것이고, 되풀이하지 않는다.
    bool edge = false;
    // NetRange가 있다. 정수는 integer…, 실수는 real… 칸을 쓴다.
    bool hasRange = false;
    // 선언한 클래스의 복제 필드 가운데 선언 순서다. 필드 번호를 정한다(기반 클래스의 필드가 앞).
    uint32 order = 0;
    // NetGroup 이름이다. 비어 있으면 그룹이 없다.
    Span<const char> group{};
    // 정수 범위의 가장 작은 값(부호 있는 타입이면 2의 보수 bit 그대로)과 폭(최대 − 최소)이다.
    // uint64 전체와 int64 전체를 같은 칸으로 나타낸다.
    uint64 integerMinimum = 0;
    uint64 integerSpan = 0;
    double realMinimum = 0.0;
    double realMaximum = 0.0;
    // NetPrecision이다. 벡터는 성분의 단위다.
    double precision = 0.0;
    // NetBits다. 회전·방향 성분의 bit 수다.
    uint32 componentBits = 0;
    // NetMaxCount다. 컨테이너의 원소 수, String·Text의 byte 수 상한이다.
    uint32 maxCount = 0;
    // NetMaxElementBytes다. 컨테이너에 든 String·Text 하나(Map의 키 포함)의 byte 상한이다.
    uint32 maxElementBytes = 0;
};

} // namespace rocks
