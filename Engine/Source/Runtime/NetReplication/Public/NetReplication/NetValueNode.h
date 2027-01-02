#pragma once

#include <NetReplication/NetQuantize.h>
#include <NetReplication/NetValueShape.h>

// NetSchema 안에서 값 하나를 다루는 방법이다. 만드는 것은 NetSchema뿐이고, 밖에서는 진단이 읽는다.
namespace rocks::net {

// 직렬화기 번호다. schema 해시에 들어가므로 값을 바꾸지 않고 새 것은 끝에 붙인다.
enum class NetValueForm : uint8 {
    None,
    Bool,
    Integer,       // 타입 폭의 가변 길이
    RangedInteger, // 최솟값에서 떨어진 거리
    Enumeration,
    Real,
    Vector,
    Rotation, // Quat
    Angles,   // Rotator
    Guid,
    Name,
    String,
    Text,
    Object,
    Asset,
    Class,
    SoftObject,
    Struct,
    List, // Array
    Set,
    Map,
    Optional,
    FixedArray,
    KeyedMap, // NetMap, 그리고 원소 ID를 키로 하는 NetArray·NetList. 바뀐 키만 보낼 수 있다
    KeyedSet, // NetSet
};

constexpr bool IsKeyedForm(NetValueForm form) noexcept {
    return form == NetValueForm::KeyedMap || form == NetValueForm::KeyedSet;
}

// 첫 자식이 키인 컨테이너인지다.
constexpr bool IsMapOrSetForm(NetValueForm form) noexcept {
    return form == NetValueForm::Map || form == NetValueForm::Set || IsKeyedForm(form);
}

// 실수·벡터·회전을 정수로 바꾸는 방식이다. schema 해시에 들어간다.
enum class NetEncodingKind : uint8 {
    Full,      // 성분을 그대로
    Fixed,     // 범위와 단위(range)
    Step,      // 단위(precision)의 정수
    Direction, // octahedral, 성분마다 bits
    Smallest,  // smallest-three, 성분마다 bits
    Short,     // 축마다 16 bit 각도
    Scale,     // 크기 배율. 1과 균일한 값을 짧게
};

struct NetEncoding {
    NetEncodingKind kind = NetEncodingKind::Full;
    uint32 bits = 0;
    double precision = 0.0;
    NetFixedRange range{};

    bool SameAs(const NetEncoding& other) const noexcept {
        return kind == other.kind && bits == other.bits && precision == other.precision &&
               range.minimum == other.range.minimum && range.maximum == other.range.maximum &&
               range.precision == other.range.precision;
    }
};

struct NetValueNode {
    NetValueForm form = NetValueForm::None;
    NetMathType math = NetMathType::None;
    ValueKind kind = ValueKind::Opaque;
    // 상태나 그 안의 값이 상태 밖 블록을 가질 수 있다. 아니면 byte 비교·복사로 다룬다.
    bool hasBlocks = false;
    // 값이나 그 안에 객체 참조가 있다.
    bool hasObjects = false;
    // 값이나 그 안에 보내면서 달라질 수 있는 것이 있다: 실수, 범위가 있는 정수, 열거형. 해시에 들지
    // 않는다.
    bool isRounded = false;
    // 양자화가 할당하지 않는다. 함께 쓰는 표를 고쳐야 하거나 실패하는 것은 안에 든 참조·이름·에셋·
    // 클래스를 표가 아직 모르거나 가리키는 대상이 적어 둘 자리보다 많을 때뿐이다. 그래서 worker가
    // 해 볼 수 있다(7.37절). 허용 목록이다: 새 형식은 그것을 확인하고 켠다. 해시에 들지 않는다.
    bool isPlain = false;
    // 객체 참조를 번호로만 싣는다. 레벨에 저장된 이름으로는 가리키지 않는다(NetSchemaSource).
    bool numberedObjects = false;
    // 필드 지정자가 하나도 없는 벡터다(net.schema가 표시한다).
    bool unreduced = false;
    // 부모 상태 안의 위치, 크기, 정렬이다. 컨테이너 원소의 위치는 원소 칸 안의 위치다.
    uint32 stateOffset = 0;
    uint32 stateSize = 0;
    uint32 stateAlignment = 1;
    // 가장 많이 쓸 때의 bit 수다. 참조는 NetMaxReferenceBits로 센다. 토큰 표가 차서 글자를 싣는
    // 참조가 있으면 넘을 수 있으므로 패킷 조립은 이 값을 절대 상한으로 쓰지 않는다.
    uint64 maxBits = 0;
    // 상태에 담는 방식과 조종하지 않는 연결에 보내는 방식이다. Predicted 필드만 둘이 다르다.
    NetEncoding stored{};
    NetEncoding observed{};
    // RangedInteger·Enumeration: 가장 작은 값의 bit와 폭이다. choices가 있으면 0과 마지막 순번이다.
    uint64 minimum = 0;
    uint64 span = 0;
    // 컨테이너·문자열의 상한이다. FixedArray는 원소 수다.
    uint32 maxCount = 0;
    // 컨테이너 원소 칸 하나의 크기다(Map·KeyedMap은 키와 값).
    uint32 entrySize = 0;
    // NetDelta 필드의 바로 아래 멤버면 그 단위의 번호다(NetSchemaField::unitCount).
    uint8 unit = 0;
    uint32 firstChild = 0;
    uint32 childCount = 0;
    Guid id{};
    // struct 멤버의 이름이다(진단용). 해시에 들지 않는다. 멤버가 아니면 비었다.
    StringView name{};
    TypeId type{};
    const EnumSchema* enumeration = nullptr;
    // flag 묶음이 아닌 Enumeration의 선언한 값이다. 작은 것부터이고 겹치지 않는다. 상태와 wire에는
    // 이 표의 순번이 든다. 비었으면 minimum에서 떨어진 거리다(flag 묶음).
    Span<const int64> choices{};
    const RuntimeContainerOps* container = nullptr;
    void* (*address)(void* structValue) noexcept = nullptr;
    // 있으면 받은 참조를 이것으로 쓴다(ObjectRef). 없으면 handle을 그대로 둔다: 약한 참조와,
    // ObjectRefArray·ObjectRefMap에 넘길 값이다.
    RuntimeReferenceAssignFunction assignReference = nullptr;
};

} // namespace rocks::net
