#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SharedPtr.h>
#include <NetReplication/NetSchema.h>
#include <Object/TypeLease.h>

namespace rocks::net {

// 한 tick의 입력 하나가 차지할 수 있는 bit 수다. Input frame의 조각이 길이를 10 bit로 적는다.
inline constexpr uint32 NetMaxInputBits = 1'023;

// 입력 struct(ROCKS_STRUCT(NetInput)) 하나의 schema다(Docs/Design/GameNetworking 9.19절). 게임 값 ↔
// 양자화 상태 ↔ bit를 바꾸고, 누르고 있는 값과 눌린 순간(NetEdge)을 나눠 다룬다. 타입의 lease를
// 쥔다. 만든 뒤에는 바뀌지 않아 여러 스레드가 함께 읽을 수 있다.
//
// 상태는 StateSize() byte이고 NetStateAlignment로 정렬한다. 쓰기 전에 SetNeutral로 채운다. 밖에
// 블록을 갖지 않으므로 byte로 복사하고 버려도 된다.
//
// 사용 예:
//   auto schema = NetInputSchema::TryMake(lease);       // 입력 타입마다 한 번
//   schema.Value()->Capture(&input, state, context);    // 보내는 쪽: 표본을 줄인다
//   schema.Value()->Write(state, writer, context);
//   schema.Value()->Read(reader, state, context);       // 받는 쪽
//   schema.Value()->Store(state, &input, context);      // 두 쪽: 줄인 값으로 시뮬레이션한다
class NetInputSchema {
public:
    // failure에는 실패한 멤버(member)와 이유가 남는다. 그 이름은 type이 사는 동안 유효하다. 오류:
    // NetInput struct가 아니면 InvalidArgument, 입력에 담을 수 없는 값이면 Unsupported,
    // NetMaxInputBits를 넘으면 CapacityExceeded, NetSchema::TryMake의 오류, OutOfMemory.
    ROCKS_NETREPLICATION_API static Result<SharedPtr<const NetInputSchema>>
    TryMake(const TypeLease& type, NetSchemaFailure* failure = nullptr) noexcept;

    // TryMake가 쓴다.
    ROCKS_NETREPLICATION_API NetInputSchema(TypeLease type, UniquePtr<NetSchema> schema) noexcept;
    NetInputSchema(const NetInputSchema&) = delete;
    NetInputSchema& operator=(const NetInputSchema&) = delete;

    const TypeLease& Type() const noexcept {
        return type_;
    }

    // 멤버마다 필드 하나다. 값의 주소로는 입력 struct의 주소를 준다.
    const NetSchema& Schema() const noexcept {
        return *schema_;
    }

    // 멤버의 배치와 눌림 표시, 중립 값을 함께 줄인 값이다. 두 빌드가 견준다.
    const ContentHash& Hash() const noexcept {
        return hash_;
    }

    // 멤버 하나의 배치와 눌림 표시를 줄인 값이다. 거절된 까닭을 찾을 때 견준다.
    ROCKS_NETREPLICATION_API uint32 FieldHash(usize field) const noexcept;

    usize StateSize() const noexcept {
        return schema_->StateSize();
    }

    // Write가 가장 많이 쓸 때의 bit 수다. NetMaxInputBits를 넘지 않는다.
    uint32 MaxBits() const noexcept {
        return maxBits_;
    }

    // NetEdge 멤버다. bit가 Schema()의 필드 번호다.
    const NetFieldMask& EdgeFields() const noexcept {
        return edges_;
    }

    // 중립으로 채운다: 기본 생성한 struct의 값이다. 아무것도 누르지 않은 입력이다.
    ROCKS_NETREPLICATION_API void SetNeutral(Span<uint8> state) const noexcept;

    // input(이 타입의 값)을 줄여 state에 담는다. 범위 밖의 값은 자른다. 실패하면 state의 일부만
    // 바뀌어 있을 수 있다. 객체 참조가 있는 타입이면 context.references가 필요하고, 번호가 없는
    // 객체는 null이 된다. 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> Capture(const void* input, Span<uint8> state,
                                                  const NetValueContext& context) const noexcept;

    // state를 input에 푼다. 이쪽에 없거나 타입이 다른 객체는 null이 된다. 실패하면 input의 일부만
    // 바뀌어 있을 수 있다. 오류: NetReferenceCodec::ObjectOf의 일시 오류(Busy, OutOfMemory).
    ROCKS_NETREPLICATION_API Result<void> Store(Span<const uint8> state, void* input,
                                                const NetValueContext& context) const noexcept;

    ROCKS_NETREPLICATION_API void Write(Span<const uint8> state, NetBitWriter& writer,
                                        const NetValueContext& context) const noexcept;

    // 상대가 보낸 입력 하나를 state에 담는다. 실패하면 reader는 실패가 되고 state의 일부만 바뀌어
    // 있을 수 있다. 오류: 틀린 bit(유한하지 않은 실수도)는 CorruptData, OutOfMemory는 상대의
    // 잘못이 아니다.
    ROCKS_NETREPLICATION_API Result<void> Read(NetBitReader& reader, Span<uint8> state,
                                               const NetValueContext& context) const noexcept;

    ROCKS_NETREPLICATION_API bool IsSame(Span<const uint8> left,
                                         Span<const uint8> right) const noexcept;

    // 눌린 것이 하나라도 있는지다: 중립이 아닌 NetEdge 멤버다.
    ROCKS_NETREPLICATION_API bool HasEdge(Span<const uint8> state) const noexcept;

    // 눌린 것을 모두 뗀다. 앞 tick의 입력을 되풀이할 때 쓴다.
    ROCKS_NETREPLICATION_API void ClearEdges(Span<uint8> state) const noexcept;

    // NetEdge 멤버만 from의 것으로 바꾼다. 늦게 온 눌림을 다음 입력에 옮길 때 쓴다.
    ROCKS_NETREPLICATION_API void CopyEdges(Span<const uint8> from, Span<uint8> to) const noexcept;

private:
    Result<void> TryMeasure(NetSchemaFailure& failure) noexcept;
    Result<void> TryReadNeutral(NetSchemaFailure& failure) noexcept;
    Span<const uint8> Neutral() const noexcept;

    TypeLease type_;
    UniquePtr<NetSchema> schema_;
    Array<uint64> neutral_;
    NetFieldMask edges_{};
    uint32 maxBits_ = 0;
    ContentHash hash_{};
};

} // namespace rocks::net
