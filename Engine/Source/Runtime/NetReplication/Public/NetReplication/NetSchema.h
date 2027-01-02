#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetStatBlock.h>
#include <NetReplication/NetComparedValue.h>
#include <NetReplication/NetReferenceCodec.h>
#include <NetReplication/NetValueNode.h>

namespace rocks::net {

inline constexpr usize NetMaxSchemaFields = 256;
// 복제 객체 하나에 딸린 부분(루트 포함)의 상한이다. 그래서 부분 번호의 집합도 NetFieldMask에 든다.
inline constexpr uint32 NetMaxObjectParts = 256;
inline constexpr usize NetMaxSchemaGroups = 8;
inline constexpr usize NetMaxStateBytes = 64 * 1024;
// 컨테이너 필드 하나가 가장 클 때의 bit 수 상한이다(2 KiB). 원소가 하나인 Optional에는 걸지 않는다.
inline constexpr uint64 NetMaxContainerBits = 16 * 1024;
// RPC의 컨테이너 매개변수의 상한이다(NetRpcMaxLargeBytes).
inline constexpr uint64 NetMaxArgumentBits = 64 * 1024 * 8;
// 원소 단위로 복제하는 컨테이너(NetArray·NetList·NetMap·NetSet)의 상한이다. 원소 하나와, 전체를 한
// 번에 보낼 때의 bit 수다(6.16절).
inline constexpr uint64 NetMaxKeyedEntryBits = 16 * 1024;
inline constexpr uint64 NetMaxKeyedBits = 2 * 1024 * 1024;
inline constexpr uint32 NetDefaultKeyedCount = 1024;
inline constexpr uint32 NetDefaultStringBytes = 1024;
inline constexpr uint32 NetDefaultElementCount = 64;
inline constexpr uint32 NetMaxElementCount = 65'535;
// Predicted 벡터를 상태에 담는 단위다(6.3절). 지정한 정밀도가 더 작으면 그것을 쓴다.
inline constexpr double NetPredictedPrecision = 1.0 / 1024.0;
inline constexpr uint32 NetPredictedRotationBits = 20;
// 상태 칸의 정렬이다. 상태 buffer는 이 정렬이어야 한다.
inline constexpr usize NetStateAlignment = 8;
// 상태가 이보다 큰 필드는 새 값을 만들 칸을 할당한다. 그래서 평범하지 않다(NetSchema::PlainFields).
inline constexpr usize NetPlainStateBytes = 256;
// NetDelta 필드 하나의 단위 수의 상한이다(Docs/Design/GameNetworking 7.72절).
inline constexpr uint32 NetMaxDeltaUnits = 64;
// 가장 많이 쓸 때 이만한 bit에 드는 멤버는 단위 하나로 묶는다. 저마다 가르면 mask가 값보다 크다.
inline constexpr uint64 NetSmallMemberBits = 16;
// 바뀐 단위를 모르거나 모두 바뀌었다.
inline constexpr uint64 NetAllUnits = NumericLimits<uint64>::Max();
// 한 타입에서 worker가 미리 양자화하는 NetDelta 필드의 수다. 나머지는 게임 스레드가 한다.
inline constexpr uint32 NetMaxPlainDeltaFields = 4;

// 필드마다 bit 하나다.
struct NetFieldMask {
    static constexpr usize WordBits = 64;
    static constexpr usize WordCount = NetMaxSchemaFields / WordBits;

    uint64 words[WordCount] = {};

    void Set(usize field) noexcept {
        words[field / WordBits] |= uint64{1} << (field % WordBits);
    }

    void Clear(usize field) noexcept {
        words[field / WordBits] &= ~(uint64{1} << (field % WordBits));
    }

    bool Test(usize field) const noexcept {
        return (words[field / WordBits] >> (field % WordBits) & 1) != 0;
    }

    bool IsEmpty() const noexcept {
        return (words[0] | words[1] | words[2] | words[3]) == 0;
    }

    friend constexpr bool operator==(const NetFieldMask&, const NetFieldMask&) noexcept = default;
};

// 레코드를 받는 쪽이다. Predicted 필드를 어느 정밀도로 싣는지가 갈린다.
enum class NetAudience : uint8 {
    Controller, // 이 객체를 조종하고 예측하는 연결. 상태 그대로
    Observer,   // 나머지. 필드에 지정한 방식
};

struct NetSchemaField {
    Guid id{};
    StringView name{};
    // 원본 필드의 번호다. NetSplit으로 나뉜 필드는 같은 번호를 나눠 갖는다.
    uint32 source = 0;
    // 나뉜 필드면 원본 필드 값에서 이 멤버의 주소를 구한다. 아니면 null이다.
    void* (*memberAddress)(void* fieldValue) noexcept = nullptr;
    uint32 node = 0;
    NetFieldCondition condition = NetFieldCondition::None;
    // Groups()의 번호다. 없으면 NoGroup이다.
    uint8 group = 0;
    bool predicted = false;
    // NetDelta 필드의 단위 수다. 갱신에서 저마다 빠질 수 있다. 0이면 언제나 통째로 간다.
    uint8 unitCount = 0;
    // NetSchema::UnitCount개 가운데 이 필드의 첫 단위다.
    uint32 firstUnit = 0;
    // 평범한 NetDelta 필드 가운데 몇째인지다(NetMaxPlainDeltaFields보다 작다). 아니면
    // NoPlainDelta다.
    uint8 plainDelta = NoPlainDelta;

    static constexpr uint8 NoGroup = 0xFF;
    static constexpr uint8 NoPlainDelta = 0xFF;

    // 이 필드의 모든 단위다. 단위가 없으면 비었다.
    constexpr uint64 Units() const noexcept {
        return NetLowBitMask(unitCount);
    }
};

// schema를 만들지 못한 이유다. 만드는 동안만 유효한 입력의 이름을 가리킨다.
struct NetSchemaFailure {
    StringView field{};      // 문제가 있는 최상위 필드
    StringView member{};     // struct 안이면 그 멤버
    const char* reason = ""; // 영어 한 문장
};

struct NetSchemaSource {
    TypeId type{};
    StringView name{};
    // 기반의 필드가 앞, 자기 필드가 선언 순서로 뒤다. 이 순서가 필드 번호다.
    Span<const NetValueShape> fields{};
    // 이 타입의 객체 참조는 복제하는 객체만 가리킨다. 복제하지 않는 것은 레벨에 저장된 것이어도
    // null이다. 붙은 부모처럼, 대상의 자리가 두 쪽에서 같아야 뜻이 있는 필드에 쓴다.
    bool numberedObjects = false;
    // RPC의 인자다. 한 번 가고 말므로 컨테이너의 상한이 NetMaxContainerBits가 아니라
    // NetMaxArgumentBits다(8.17절).
    bool arguments = false;
};

// 양자화하거나 객체에 쓴 값이 가리킨 대상 하나다(NetReferenceIndex).
struct NetReferenceTarget {
    // 권한 쪽은 양자화한 핸들, 받는 쪽은 상태에 든 번호다.
    static uint64 KeyOf(ObjectHandle object) noexcept {
        return object.slot | uint64{object.generation} << 32;
    }

    static uint64 KeyOf(const NetObjectReference& reference) noexcept {
        return reference.object.value | uint64{reference.part} << 32;
    }

    // KeyOf(NetObjectReference)에 준 part다.
    static uint32 PartOf(uint64 key) noexcept {
        return static_cast<uint32>(key >> 32);
    }

    uint64 key = 0;
    // 아직 가리킬 수 없거나(권한 쪽) 객체가 없어(받는 쪽) null이 되었다.
    bool missing = false;
    // 받는 쪽에서, 번호가 아니라 레벨에 저장된 이름으로 가리켰다.
    bool placed = false;

    friend constexpr bool operator==(const NetReferenceTarget&,
                                     const NetReferenceTarget&) noexcept = default;
};

// 평범한 필드 하나의 새 상태다(NetSchema::QuantizePlain). 작업마다 하나씩 두고 다시 쓴다.
struct NetPlainCell {
    NetPlainCell() noexcept : targets(NetAllocator()) {
    }

    alignas(NetStateAlignment) uint8 bytes[NetPlainStateBytes] = {};
    // 가리킨 대상이다. 미리 잡아 둔 자리까지만 쓴다.
    Array<NetReferenceTarget> targets;
    // 범위 밖 값을 잘랐는지다.
    bool clamped = false;
};

struct NetValueContext {
    // 참조·이름·에셋·클래스 값이 있는 schema면 필요하다(없으면 Fatal). NetServerReplication과
    // NetClientReplication은 받은 값과 무관하게 자기 것을 쓴다.
    NetReferenceCodec* references = nullptr;
    // 호스트 통계다. 없으면 세지 않는다.
    NetStatBlock* stats = nullptr;
    // 게임 값에 새로 만드는 Optional·정적 배열 원소의 allocator다(보통 객체 allocator). 없으면
    // NetAllocator다. 문자열과 다른 컨테이너는 자기 allocator를 쓴다.
    Allocator* valueAllocator = nullptr;
    // Quantize가 원소 단위 컨테이너의 바뀐 원소에 적는 순번이다(WriteSince). 0이면 이력을 만들지
    // 않는다: 쿠킹된 값이거나 받는 쪽이다. 이력이 있는 상태에 0으로 양자화하면 안 된다.
    uint32 revision = 0;
    // 있으면 Quantize와 Dequantize가 null이 아닌 객체 참조마다 하나씩 더한다. 더할 메모리가 없으면
    // OutOfMemory다.
    Array<NetReferenceTarget>* targets = nullptr;
    // 강한 참조가 있는 필드를 Dequantize할 때 그 값을 가진 객체다(없으면 Fatal). 호출자가 객체의
    // Borrow를 쥔다.
    const RuntimeReferenceOwner* owner = nullptr;
    // 있으면 상태가 새로 갖는 블록(문자열과 컨테이너)의 byte 수를 더한다. 상대가 보낸 값이 메모리를
    // 얼마나 쓰는지 셀 때 쓴다.
    usize* blockBytes = nullptr;
};

struct NetValueTextOptions {
    // 이만큼까지 쓰고 자른 자리에 "..."을 적는다. 글자와 escape의 중간에서 자르지 않는다.
    usize maxBytes = 1024;
    // 자른 값에는 자르지 않은 글의 해시 앞 16자를 붙인다. 잘린 뒤만 다른 두 값을 가린다.
    bool hashWhole = false;
};

// 한 타입의 복제 schema다(Docs/Design/GameNetworking 6.2·6.16절). 필드 표와, 게임 값 ↔ 양자화 상태
// ↔ bit 변환을 갖는다.
//
// 상태는 StateSize() byte이고 NetStateAlignment로 정렬한다. 쓰기 전에 InitializeState로
// 채운다(0으로 지우기만 하면 항등이 아닌 회전이나 선언하지 않은 enum 값이 된다). 문자열과
// 컨테이너는 상태 밖 블록을 가지므로 버리기 전에 ReleaseState를 부른다. byte로 복사하면 안 된다.
//
// 만든 뒤에는 바뀌지 않는다. 서로 다른 상태에 대한 호출은 여러 스레드에서 함께 할 수
// 있다(references와 stats는 호출자가 나눈다).
//
// 사용 예:
//   NetSchemaFailure failure;
//   auto schema = NetSchema::TryMake(source, &failure);
//   ...
//   auto changed = schema.Value()->Quantize(field, &actor.charge, state, context);
//   if (changed && changed.Value()) { MarkChanged(field); }
//   schema.Value()->Write(field, state, writer, NetAudience::Observer, context);
class NetSchema {
public:
    // 오류: 지정자나 모양이 맞지 않으면 InvalidArgument, 복제할 수 없는 종류면 Unsupported, 상한을
    // 넘으면 CapacityExceeded, OutOfMemory. failure에 필드와 이유를 남긴다.
    ROCKS_NETREPLICATION_API static Result<UniquePtr<NetSchema>>
    TryMake(const NetSchemaSource& source, NetSchemaFailure* failure = nullptr) noexcept;

    // TryMake가 쓴다.
    explicit NetSchema(Allocator& allocator) noexcept;
    NetSchema(const NetSchema&) = delete;
    NetSchema& operator=(const NetSchema&) = delete;

    TypeId Type() const noexcept {
        return type_;
    }

    StringView Name() const noexcept {
        return name_.View();
    }

    // 필드의 배치를 줄인 값이다. 이름은 들어가지 않는다(그룹 이름은 들어간다). 두 빌드의 타입을
    // 견줄 때는 RPC까지 든 NetTypeSchema::Hash를 쓴다.
    const ContentHash& Hash() const noexcept {
        return hash_;
    }

    Span<const NetSchemaField> Fields() const noexcept {
        return fields_.View();
    }

    // 필드 하나의 배치를 줄인 값이다. 두 빌드의 어느 필드가 다른지 찾을 때 쓴다(6.69절). 몇 번째
    // 필드인지와 이름은 들지 않는다. 부를 때마다 구한다.
    ROCKS_NETREPLICATION_API uint32 FieldHash(usize field) const noexcept;

    Span<const NetValueNode> Nodes() const noexcept {
        return nodes_.View();
    }

    const NetValueNode& FieldNode(usize field) const noexcept {
        return nodes_[fields_[field].node];
    }

    Span<const String> Groups() const noexcept {
        return groups_.View();
    }

    // 모든 NetDelta 필드의 단위 수다.
    uint32 UnitCount() const noexcept {
        return unitCount_;
    }

    usize StateSize() const noexcept {
        return stateSize_;
    }

    // 소유 연결·그 밖의 연결의 갱신 레코드에 실릴 수 있는 필드다. InitialOnly는 빠져 있다.
    const NetFieldMask& OwnerFields() const noexcept {
        return ownerFields_;
    }

    const NetFieldMask& OtherFields() const noexcept {
        return otherFields_;
    }

    const NetFieldMask& InitialFields() const noexcept {
        return initialFields_;
    }

    // 받는 쪽이 보는 시각에 맞춰 쓸 필드다(NetAtViewTime). 형식과 해시에는 들지 않는다.
    const NetFieldMask& ViewTimeFields() const noexcept {
        return viewTimeFields_;
    }

    const NetFieldMask& PredictedFields() const noexcept {
        return predictedFields_;
    }

    // Predicted 필드가 가장 클 때의 합이다.
    uint64 PredictedBits() const noexcept {
        return predictedBits_;
    }

    // Predicted 필드 가운데 Settle이 값을 바꿀 수 있는 것이다.
    const NetFieldMask& RoundedFields() const noexcept {
        return roundedFields_;
    }

    // 앞의 필드 64개 가운데 QuantizePlain에 줄 수 있는 것이다. bit가 필드 번호다.
    uint64 PlainFields() const noexcept {
        return plainFields_;
    }

    const NetFieldMask& GroupFields(usize group) const noexcept {
        ROCKS_ASSERT(group < NetMaxSchemaGroups);
        return groupFields_[group];
    }

    // 새 상태를 필드마다 기본값으로 채운다: 0, 항등 회전, +X 방향, 첫 열거자, 빈 문자열과 컨테이너.
    // 0이 범위에 없으면 가장 가까운 끝이다. 언제나 상대가 받아들이는 값이다. 이미 쓴 상태면 먼저
    // ReleaseState를 부른다.
    ROCKS_NETREPLICATION_API void InitializeState(Span<uint8> state) const noexcept;

    // 상태가 가진 블록을 모두 돌려주고 0으로 지운다. 다시 쓰려면 InitializeState를 부른다.
    ROCKS_NETREPLICATION_API void ReleaseState(Span<uint8> state) const noexcept;

    // 게임 값을 양자화해 상태에 넣는다. value는 원본 필드의 주소다. 결과는 상태가 바뀌었는지다.
    // 실패하면 상태는 그대로다. 오류: 상한을 넘은 문자열·컨테이너와 이력 한도를 넘은 Text는
    // CapacityExceeded, 보낼 수 없는 Text는 Unsupported, 보낼 수 없는 이름은 CheckName의 오류,
    // OutOfMemory. 바뀌었고 units가 있으면 바뀐 단위를 적는다. 단위가 없는 필드면 NetAllUnits다.
    ROCKS_NETREPLICATION_API Result<bool> Quantize(usize field, const void* value,
                                                   Span<uint8> state,
                                                   const NetValueContext& context,
                                                   uint64* units = nullptr) const noexcept;

    // PlainFields에 든 필드를 상태를 건드리지 않고 made에 양자화한다. 할당하지 않고, 세지도
    // 알리지도 않고, 함께 쓰는 표를 읽기만 한다. 그래서 made가 다르면 여러 스레드가 함께 부를 수
    // 있다. 안에 든 참조·이름·에셋·클래스 가운데 known이 모르는 것이 있거나(null이면 비어 있지 않은
    // 것) 가리킨 대상이 made의 자리보다 많으면 거짓이고, 그 필드는 Quantize로 해야 한다.
    //
    // 참이면 결과가 Quantize의 것과 같다. 부른 쪽이 가리킨 대상의 기록이 그대로인지 보고
    // AdoptPlain으로 상태에 넣은 뒤, 나중에 한 스레드에서 정한 순서로 NoteClamped를 부른다.
    ROCKS_NETREPLICATION_API bool QuantizePlain(usize field, const void* value,
                                                const NetReferenceCodec* known,
                                                NetPlainCell& made) const noexcept;

    // QuantizePlain이 만든 것을 상태에 넣는다. 결과와 units는 Quantize와 같다.
    ROCKS_NETREPLICATION_API bool AdoptPlain(usize field, const NetPlainCell& made,
                                             Span<uint8> state,
                                             uint64* units = nullptr) const noexcept;

    // 필드의 값이 범위로 잘렸다고 세고, 처음이면 알린다. Quantize는 스스로 부른다.
    ROCKS_NETREPLICATION_API void NoteClamped(usize field,
                                              const NetValueContext& context) const noexcept;

    // 거절된 값 대신 남은 상태에서, 이제 없는 대상(NetReferenceCodec::HasObject)을 가리키는 객체
    // 참조를 null로 바꾼다. 결과는 바꾼 것이 있는지다.
    ROCKS_NETREPLICATION_API bool DropObjects(usize field, Span<uint8> state,
                                              const NetValueContext& context) const noexcept;

    // 상태를 게임 값에 쓴다. value는 원본 필드의 주소다. 컨테이너와 문자열은 실패하면 이전 내용이
    // 남지만, struct와 강한 참조를 담은 컨테이너(ObjectRefArray는 뺀다)는 앞부분까지 바뀌어 있을 수
    // 있다. 다시 부르면 맞춰진다. 오류: OutOfMemory, 객체가 받지 않는 값의 오류, 강한 참조가 있으면
    // Registry의 쓰기 오류(Busy면 나중에 다시 할 수 있다).
    ROCKS_NETREPLICATION_API Result<void> Dequantize(usize field, Span<const uint8> state,
                                                     void* value,
                                                     const NetValueContext& context) const noexcept;

    // 상태의 필드 하나를 따로 담는다. 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<NetComparedValue>
    CopyValue(usize field, Span<const uint8> state) const noexcept;
    // CopyValue로 담아 둔 값을 쓴다. 나머지는 상태를 쓰는 것과 같다.
    ROCKS_NETREPLICATION_API Result<void> Dequantize(const NetComparedValue& kept, void* value,
                                                     const NetValueContext& context) const noexcept;

    // 게임 값을, 상대가 받아 되돌린 값으로 바꾼다. 예측하는 쪽과 서버가 스텝마다 불러 같은 값에서
    // 다음 스텝을 시작한다. value는 원본 필드의 주소다. 결과는 값이 바뀌었는지다. Map과 Set의 키는
    // 그대로 둔다. 할당하지 않는다.
    ROCKS_NETREPLICATION_API bool Settle(usize field, void* value,
                                         const NetValueContext& context) const noexcept;

    // from의 필드를 state에 담되, 객체 참조를 그 객체를 지금 Quantize하면 나올 값으로 바꾼다.
    // 이쪽에 없는 대상은 null이다. 받은 값을 이쪽 객체의 값과 IsSame으로 견줄 때 쓴다. 실패하면
    // state는 그대로다. 오류: 지금 답할 수 없는 참조의 오류, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void>
    CopyRenumbered(usize field, Span<const uint8> from, Span<uint8> state,
                   const NetValueContext& context) const noexcept;

    ROCKS_NETREPLICATION_API void Write(usize field, Span<const uint8> state, NetBitWriter& writer,
                                        NetAudience audience,
                                        const NetValueContext& context) const noexcept;

    // 순번 since까지 받은 상대에게 보낸다. 원소 단위 컨테이너는 그 뒤에 바뀐 원소와 지운 키만 싣고,
    // 다른 형식은 Write와 같은 bit이다. since가 0이거나, 지운 키의 기록을 이미 버렸거나, 전체보다
    // 나을 것이 없으면 전체를 싣는다. 어느 쪽이든 Read로 읽는다.
    //
    // 받는 쪽 상태는 since 이후 이 상태까지의 어느 시점이어도 된다(여러 번 적용해도 같다).
    // since보다 앞선 상태면 옛 원소가 남고, 그래서 상한을 넘는 만큼 새 원소를 받지 않는다. 받는
    // 쪽이 실제로 가진 순번부터 다시 보내면 같아진다.
    //
    // 사용 예:
    //   schema.WriteSince(field, state, connection.sentRevision, writer, audience, context);
    ROCKS_NETREPLICATION_API void WriteSince(usize field, Span<const uint8> state, uint32 since,
                                             NetBitWriter& writer, NetAudience audience,
                                             const NetValueContext& context) const noexcept;

    // 갱신 레코드의 필드 하나를 쓴다. NetDelta 필드면 units에 든 단위와 그 mask만 싣고, 아니면
    // WriteSince다. units는 비어 있지 않고 필드의 단위 안이어야 한다. ReadUpdate로 읽는다.
    ROCKS_NETREPLICATION_API void WriteUpdate(usize field, Span<const uint8> state, uint64 units,
                                              uint32 since, NetBitWriter& writer,
                                              NetAudience audience,
                                              const NetValueContext& context) const noexcept;

    // revision보다 앞선 상대에게는 WriteSince가 이 필드를 전체로 싣게 한다. 한동안 보내지 않던
    // 필드를 다시 보낼 때 쓴다. 원소 단위 컨테이너가 아니면 할 일이 없다. 이력이 있는 상태여야 한다
    // (순번을 주고 양자화한 상태).
    ROCKS_NETREPLICATION_API void ResendWhole(usize field, Span<uint8> state,
                                              uint32 revision) const noexcept;

    // 상대가 보낸 값을 상태에 넣는다. 결과는 상태가 바뀌었는지다. 실패하면 상태는 그대로이고
    // reader는 언제나 실패가 된다(값 중간에 멈췄으므로 뒤 필드를 읽을 수 없다). 오류: 틀린 bit는
    // CorruptData, OutOfMemory는 상대의 잘못이 아니다.
    ROCKS_NETREPLICATION_API Result<bool> Read(usize field, NetBitReader& reader, Span<uint8> state,
                                               NetAudience audience,
                                               const NetValueContext& context) const noexcept;

    // WriteUpdate가 쓴 것을 상태에 넣는다. 실리지 않은 단위는 그대로 둔다. isFirst면 이 필드를 받은
    // 적이 없으므로 모든 단위가 실려야 하고, 아니면 틀린 bit다. 나머지는 Read와 같다.
    ROCKS_NETREPLICATION_API Result<bool> ReadUpdate(usize field, NetBitReader& reader,
                                                     Span<uint8> state, NetAudience audience,
                                                     const NetValueContext& context,
                                                     bool isFirst) const noexcept;

    // Array<uint8> 필드의 내용이다. 다른 필드면 거짓이다. bytes는 state를 바꿀 때까지 유효하다.
    bool FindBytes(usize field, Span<const uint8> state, Span<const uint8>& bytes) const noexcept;

    // 두 상태에서 이 필드가 같은지다.
    ROCKS_NETREPLICATION_API bool IsSame(usize field, Span<const uint8> left,
                                         Span<const uint8> right) const noexcept;

    // 게임 값을 양자화하면 지금 상태와 같은지다(NetStateCapture::VerifyDirty). 상태를 바꾸지 않고
    // 잘림과 거절을 세지도 알리지도 않는다. 오류는 Quantize와 같다.
    ROCKS_NETREPLICATION_API Result<bool> Matches(usize field, const void* value,
                                                  Span<const uint8> state,
                                                  const NetValueContext& context) const noexcept;

    // 객체의 지금 값을 견주려고 양자화한다. value는 원본 필드의 주소다. 이력을 만들지 않고 잘림과
    // 거절을 세지도 알리지도 않는다. 참조가 있는 schema면 context.references는 아무것도 거절하지
    // 않는 것이어야 하고, targets는 null이어야 한다. 오류: 상한을 넘은 문자열·컨테이너 등
    // Quantize가 거절하는 값의 오류, OutOfMemory.
    //
    // 사용 예:
    //   auto before = schema.QuantizeForCompare(field, type.Value(object, field), context);
    //   ... // 받은 값을 쓴다
    //   auto after = schema.QuantizeForCompare(field, type.Value(object, field), context);
    //   const bool changed = !before || !after || !schema.IsSame(before.Value(), after.Value());
    ROCKS_NETREPLICATION_API Result<NetComparedValue>
    QuantizeForCompare(usize field, const void* value,
                       const NetValueContext& context) const noexcept;

    // 이 schema의 같은 필드에서 만든 두 값이 같은지다. 잘린 값은 무엇과도 같지 않다.
    ROCKS_NETREPLICATION_API bool IsSame(const NetComparedValue& left,
                                         const NetComparedValue& right) const noexcept;

    // 원소 단위 컨테이너에서 더하고 바꾸고 뺀 원소의 자리를 찾는다. previous는 before를 만든 값의
    // 사본(ValueCopy)이고, current는 after를 만든 값 그 자체다. 그사이 바뀌었으면 안 된다. before나
    // after가 비었거나 잘렸으면 앞의 원소를 모두 뺀 것, 지금 원소를 모두 더한 것으로 준다. 오류:
    // OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void>
    DiffElements(usize field, const NetComparedValue& before, const void* previous,
                 const NetComparedValue& after, const void* current, NetElementDiff& out,
                 const NetValueContext& context) const noexcept;

    // 상태에 든 필드 하나를 사람이 읽는 한 줄로 out에 붙인다(6.41절). 같은 상태를 가진 두 쪽에서
    // 같은 글이 된다. Predicted 값은 audience가 받는 정밀도로 쓴다. 상대가 보낸 글의 줄바꿈과 제어
    // 문자는 escape한다. 이름이 있는 schema면 references가 필요하다(없으면 Fatal). 오류: out의 것.
    //
    // 사용 예:
    //   schema.DescribeValue(field, store.State(ref), NetAudience::Observer, codec, {}, text);
    //   // open → true, location → (1, 2.5, 0), owner → #12.3, tags → ['Red', 'Blue']
    ROCKS_NETREPLICATION_API Result<void> DescribeValue(usize field, Span<const uint8> state,
                                                        NetAudience audience,
                                                        NetReferenceCodec* references,
                                                        const NetValueTextOptions& options,
                                                        StringBuilderBase& out) const noexcept;

    // 표시 없이 바뀐 것을 하나 세고 그 전까지의 수를 돌려준다.
    uint64 CountMissed(usize field) const noexcept;

    // 범위로 잘린 횟수와 거절한 횟수다(필드별, 이 프로세스에서).
    ROCKS_NETREPLICATION_API uint64 ClampedCount(usize field) const noexcept;
    ROCKS_NETREPLICATION_API uint64 RejectedCount(usize field) const noexcept;

private:
    friend class NetSchemaBuilder;
    friend class NetComparedValue;

    // 필드 하나의 계수 칸 수다: 잘린 횟수, 거절한 횟수, 표시를 놓친 횟수.
    static constexpr usize CounterCount = 3;

    // 필드의 칸 하나를 0으로 채워 잡는다.
    Result<NetComparedValue> MakeCell(usize field) const noexcept;
    Result<void> DequantizeCell(usize field, const uint8* cell, void* value,
                                const NetValueContext& context) const noexcept;
    void ReportRejected(usize field, ErrorCode error,
                        const NetValueContext& context) const noexcept;
    // scratch(새 값)로 상태를 바꾼다. 같으면 새 값을 버리고 거짓이다.
    bool Adopt(const NetValueNode& node, uint8* cell, uint8* scratch) const noexcept;
    // 두 칸에서 다른 단위다. 단위가 없는 필드면 NetAllUnits다.
    uint64 ChangedUnits(usize field, const uint8* before, const uint8* after) const noexcept;

    Allocator* allocator_;
    TypeId type_{};
    String name_;
    String fieldNames_; // 필드 이름을 이어 붙인 글자. fields_의 name이 가리킨다
    Array<NetSchemaField> fields_;
    Array<NetValueNode> nodes_;
    Array<String> groups_;
    // 열거형 노드마다의 값 표다. nodes_의 choices가 가리킨다.
    Array<Array<int64>> choices_;
    // InitializeState가 복사하는 상태다.
    Array<uint64> initialState_;
    // 필드마다 CounterCount개다. 원자적으로 더한다.
    mutable Array<uint64> counters_;
    NetFieldMask ownerFields_{};
    NetFieldMask otherFields_{};
    NetFieldMask initialFields_{};
    NetFieldMask predictedFields_{};
    NetFieldMask viewTimeFields_{};
    NetFieldMask roundedFields_{};
    uint64 predictedBits_ = 0;
    uint64 plainFields_ = 0;
    NetFieldMask groupFields_[NetMaxSchemaGroups] = {};
    usize stateSize_ = 0;
    uint32 unitCount_ = 0;
    ContentHash hash_{};
};

} // namespace rocks::net
