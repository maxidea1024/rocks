#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/FunctionNetMeta.h>
#include <Meta/PropertyPathSchema.h>
#include <NetReplication/NetSchema.h>
#include <Object/FunctionCall.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>

namespace rocks {
class Object;
class TypeRegistry;
} // namespace rocks

namespace rocks::net {

// RPC 하나다(Docs/Design/GameNetworking 8.13절). RPC 번호(TypeLease::NetRpcAt) 순서로 둔다.
struct NetRpcSchema {
    // 이름, 안정 ID와 지정자(net)다. NetTypeSchema가 사는 동안 유효하다.
    const FunctionSchema* function = nullptr;
    // 매개변수를 선언 순서의 필드로 삼은 schema다. 값의 주소는 호출 frame의 칸
    // (FunctionCall::ArgumentSlot)이거나 NetRpcSink::Submit이 준 인자의 주소다. StringView
    // 매개변수의 값은 String이다.
    UniquePtr<NetSchema> arguments;
    // "RpcActor::Use"다. 로그에 쓴다. 클래스는 선언한 것이라 상속한 RPC도 이름이 같다.
    String fullName;

    const FunctionNetMeta& Net() const noexcept {
        return *function->net;
    }

    StringView Name() const noexcept {
        return arguments->Name();
    }

    StringView FullName() const noexcept {
        return fullName.View();
    }
};

// 등록된 클래스 하나의 복제 schema다(Docs/Design/GameNetworking 6.16절). NetSchema에 객체에서
// 필드를 찾는 방법과 OnReplicated 함수, RPC를 더한다. 타입의 lease를 쥐므로 이것이 있는 동안 그
// 타입은 등록을 풀 수 없다. 만든 뒤에는 바뀌지 않아 여러 스레드가 함께 읽을 수 있다.
//
// 필드 번호가 두 가지다. 복제 번호(TypeLease::NetFieldIndex)는 선언한 필드마다 하나이고, schema
// 번호는 NetSplit 필드가 멤버 수만큼 차지한다. NetSchemaField::source가 복제 번호다.
//
// 사용 예:
//   auto schema = NetTypeSchema::TryMake(lease);
//   if (!schema) { return Result<void>::Failure(schema.Error()); }
//   for (usize field = 0; field < schema.Value()->Schema().Fields().Size(); ++field) {
//       schema.Value()->Schema().Quantize(field, schema.Value()->Value(object, field), state, ctx);
//   }
class NetTypeSchema {
public:
    // numberedObjects는 NetSchemaSource의 것이다. failure에는 실패한 필드와 이유가 남는다. 그
    // 이름은 type이 사는 동안 유효하다. RPC의 매개변수가 까닭이면 field가 함수, member가
    // 매개변수다. 복제 필드가 없는 클래스도 만든다(필드가 0개다). 오류: 클래스가 아니면
    // InvalidArgument, 복제할 수 없는 필드나 매개변수면 Unsupported, NetSchema::TryMake의 오류,
    // OutOfMemory.
    ROCKS_NETREPLICATION_API static Result<SharedPtr<const NetTypeSchema>>
    TryMake(const TypeLease& type, NetSchemaFailure* failure = nullptr,
            bool numberedObjects = false) noexcept;

    // TryMake가 쓴다.
    ROCKS_NETREPLICATION_API NetTypeSchema(TypeLease type, UniquePtr<NetSchema> schema,
                                           Array<NetRpcSchema> rpcs,
                                           Array<TypeLease> argumentTypes) noexcept;
    NetTypeSchema(const NetTypeSchema&) = delete;
    NetTypeSchema& operator=(const NetTypeSchema&) = delete;

    const TypeLease& Type() const noexcept {
        return type_;
    }

    const NetSchema& Schema() const noexcept {
        return *schema_;
    }

    // RPC 번호 순서다. 기반의 것이 앞이다.
    Span<const NetRpcSchema> Rpcs() const noexcept {
        return rpcs_.View();
    }

    // 받은 RPC를 부를 때 쓴다. 오류: TypeLease::Clone의 오류.
    //
    // 사용 예:
    //   auto function = type.AcquireRpc(number);
    //   if (!function) { return Result<void>::Failure(function.Error()); }
    //   FunctionCall call(allocator, Move(function.Value()));
    ROCKS_NETREPLICATION_API Result<FunctionHandle> AcquireRpc(uint32 number) const noexcept;

    // 필드와 RPC의 배치를 함께 줄인 값이다. 양쪽 빌드가 같은 번호와 같은 bit로 주고받는지 견준다.
    // RPC의 방향과 신뢰 여부, 인자의 배치가 들고, 이름과 서버만 쓰는 값(SkipOwner, 빈도, 검증
    // 함수)은 들지 않는다.
    const ContentHash& Hash() const noexcept {
        return hash_;
    }

    // RPC 하나의 배치를 줄인 값이다. 몇 번째인지와 이름은 들지 않는다. 두 빌드의 어느 RPC가 다른지
    // 찾을 때 쓴다(NetSchema::FieldHash와 같다).
    ROCKS_NETREPLICATION_API uint32 RpcHash(uint32 number) const noexcept;

    // schema 번호 field의 원본 필드 주소다. NetSchema::Quantize와 Dequantize에 넘긴다. object는 이
    // 타입이나 그 파생이어야 한다.
    ROCKS_NETREPLICATION_API const void* Value(const Object& object, usize field) const noexcept;
    ROCKS_NETREPLICATION_API void* Value(Object& object, usize field) const noexcept;

    // 객체의 Predicted 필드를 상대가 받아 되돌린 값으로 바꾼다(NetSchema::Settle). 결과는 바뀐
    // 필드다(schema 번호). 통지하지 않고 바뀌었다고 표시하지도 않는다.
    ROCKS_NETREPLICATION_API NetFieldMask
    SettlePredicted(Object& object, const NetValueContext& context) const noexcept;

    // 복제 번호 number가 차지하는 첫 schema 번호와 개수다.
    struct FieldRange {
        uint32 first = 0;
        uint32 count = 0;
    };

    ROCKS_NETREPLICATION_API FieldRange SchemaFields(uint32 number) const noexcept;

    static constexpr usize NoField = NumericLimits<usize>::Max();

    // path의 값을 나르는 schema 번호다. 경로는 이 타입의 객체에서 시작한다. 복제하지 않는 필드거나
    // 복제하지 않는 멤버를 지나는 경로면 NoField다.
    ROCKS_NETREPLICATION_API usize FindField(Span<const PathStep> path) const noexcept;

    // 복제 번호 number의 OnReplicated 함수다. 없으면 null이다.
    ROCKS_NETREPLICATION_API const RuntimeReplicatedHandler*
    OnReplicated(uint32 number) const noexcept;

private:
    TypeLease type_;
    UniquePtr<NetSchema> schema_;
    Array<NetRpcSchema> rpcs_;
    // 인자의 schema가 가리키는 enum과 struct다. 등록이 풀리지 않게 쥔다.
    Array<TypeLease> argumentTypes_;
    ContentHash hash_{};
};

// 타입마다 NetTypeSchema 하나를 만들어 나눠 준다. 타입을 다시 등록하면(핫 리로드) 새 것을 만들고,
// 옛 것은 쓰는 쪽이 놓을 때까지 산다. 한 스레드에서만 쓴다(받은 schema는 여러 스레드가 읽어도
// 된다).
//
// 캐시는 물어본 타입의 lease를 쥔다(만들지 못한 것도). 모듈을 내리기 전에 Clear를 부른다. 안
// 부르면 등록 풀기가 Busy다.
//
// 사용 예:
//   NetSchemaCache schemas;
//   auto schema = schemas.Find(lease);
//   if (!schema) { continue; } // 이유는 로그에 한 번 남는다
class NetSchemaCache {
public:
    ROCKS_NETREPLICATION_API NetSchemaCache() noexcept;
    NetSchemaCache(const NetSchemaCache&) = delete;
    NetSchemaCache& operator=(const NetSchemaCache&) = delete;

    // 이 타입의 객체 참조는 복제하는 객체만 가리킨다(NetSchemaSource::numberedObjects). 파생 타입은
    // 따로 부른다. 그 타입을 처음 Find하기 전에 부른다. Clear해도 남는다. 두 쪽이 다르면 schema의
    // 해시가 달라 서로 붙지 않는다. 오류: OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> NumberObjectsOf(TypeId type) noexcept;

    // 만들지 못한 타입은 같은 등록에 대해 다시 시도하지 않고 같은 오류를 준다(OutOfMemory는 다시
    // 시도한다). 오류는 NetTypeSchema::TryMake와 같다.
    ROCKS_NETREPLICATION_API Result<SharedPtr<const NetTypeSchema>>
    Find(const TypeLease& type) noexcept;

    // Find가 이 타입은 복제할 수 없다고 정했는지다. Find의 다른 실패(메모리 등)와 가른다.
    ROCKS_NETREPLICATION_API bool IsRejected(TypeId type) const noexcept;

    // 새 revision으로 바뀐 타입의 것을 놓는다. 놓은 수를 돌려준다. 지금 등록된 타입의 것은 남는다.
    ROCKS_NETREPLICATION_API usize Trim() noexcept;

    ROCKS_NETREPLICATION_API void Clear() noexcept;

    usize Count() const noexcept {
        return entries_.Count();
    }

private:
    struct Entry {
        // 실패한 타입도 쥔다. 등록을 풀었다 다시 하면 revision이 다시 1이라 번호만으로는 옛 오류와
        // 구별할 수 없다.
        TypeLease type;
        ErrorCode error = ErrorCode::None;
        // error가 있으면 null이다.
        SharedPtr<const NetTypeSchema> schema;
    };

    HashMap<TypeId, Entry> entries_;
    HashSet<TypeId> numbered_;
};

// schema를 여러 줄로 적는다(net.schema). 첫 줄은 이름·필드 수·RPC 수·상태 크기·해시이고, 다음은
// 필드마다 번호·이름·종류·최대 bit·방식·조건이다. 필드에 지정자가 없는 벡터는 "not reduced"로
// 표시한다. 그 뒤는 RPC마다 번호·이름·방향·지정자와, 들여 쓴 매개변수다. 오류: OutOfMemory.
ROCKS_NETREPLICATION_API Result<void> DescribeSchema(const NetTypeSchema& type,
                                                     StringBuilderBase& out) noexcept;

} // namespace rocks::net
