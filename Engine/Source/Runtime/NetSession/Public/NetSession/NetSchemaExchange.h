#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NetBase/NetMemory.h>

// schema 해시가 달라 거절된 접속에서 어느 타입이 다른지 알아내는 두 메시지다(Docs/Design/
// GameNetworking 6.69절 "불일치 진단"). 개발 빌드만 주고받는다. 접속하는 쪽이 NetSchemaList를 여러
// 메시지로 보내고 서버가 NetSchemaDiff 하나로 답한다. 세션은 타입을 모르므로 목록을 만들고 견주는
// 것은 위 계층이다.
namespace rocks::net {

inline constexpr uint32 NetSchemaListPartTypes = 300;
inline constexpr uint32 NetMaxSchemaListParts = 8;
// 이보다 많으면 뒤의 것은 보내지 않는다.
inline constexpr uint32 NetMaxSchemaListTypes = NetSchemaListPartTypes * NetMaxSchemaListParts;
// 타입과 필드의 이름은 이만큼에서 자른다(NetShortSchemaName).
inline constexpr usize NetMaxSchemaNameBytes = 128;
// 답에서 타입의 이름이 차지하는 크기와 답 전체의 크기다.
inline constexpr usize NetMaxSchemaDiffNameBytes = 4 * 1024;
inline constexpr usize NetMaxSchemaDiffBytes = 16 * 1024;

// 복제하는 타입 하나를 알아볼 만큼만 줄인 것이다.
struct NetSchemaListType {
    // 안정 ID의 앞 8 byte(Guid::high)다.
    uint64 id = 0;
    // 타입 해시의 앞 4 byte다.
    uint32 hash = 0;

    friend bool operator==(const NetSchemaListType&, const NetSchemaListType&) noexcept = default;
};

// typeCount개를 보내는 데 드는 메시지 수다. 0개여도 하나다.
ROCKS_NETSESSION_API uint32 NetSchemaListPartCount(usize typeCount) noexcept;

// 목록의 part번째 메시지를 쓰고 길이를 돌려준다. types는 전체 목록이고 ID 순이다. 오류: part가
// NetSchemaListPartCount 이상이면 InvalidArgument, buffer가 작으면 CapacityExceeded.
// NetMaxSessionMessageBytes면 언제나 들어간다.
ROCKS_NETSESSION_API Result<usize> TryWriteSchemaListPart(Span<const NetSchemaListType> types,
                                                          uint32 part, Span<uint8> buffer) noexcept;

// 받은 메시지를 모은 목록이다.
class ROCKS_NETSESSION_API NetSchemaList {
public:
    // 다음 메시지를 더한다. 참이면 다 왔다. 오류: 차례나 개수가 틀렸거나, 전체 수가 앞의 것과
    // 다르거나, ID가 작아지거나, 이미 다 왔으면 CorruptData, OutOfMemory. 실패하면 Clear하고
    // 버린다.
    Result<bool> TryAdd(Span<const uint8> message) noexcept;

    // 메모리까지 놓는다.
    void Clear() noexcept;

    // 온 것이다. ID 순이다.
    Span<const NetSchemaListType> Types() const noexcept {
        return types_.View();
    }

    // 상대가 가진 전체 수다. Types보다 많으면 뒤가 잘린 것이다.
    uint32 TypeCount() const noexcept {
        return typeCount_;
    }

    bool IsCut() const noexcept {
        return typeCount_ > NetMaxSchemaListTypes;
    }

private:
    Array<NetSchemaListType> types_{NetAllocator()};
    uint32 typeCount_ = 0;
    uint32 nextPart_ = 0;
};

enum class NetSchemaDifference : uint8 {
    ClientOnly = 1,
    ServerOnly = 2,
    Changed = 3, // 두 쪽에 다 있지만 해시가 다르다
};

// 필드 하나나 RPC 하나다.
struct NetSchemaDiffField {
    StringView name;
    uint32 hash = 0;
};

struct NetSchemaDiffType {
    NetSchemaDifference difference = NetSchemaDifference::Changed;
    uint64 id = 0;
    // 서버가 모르는 타입(ClientOnly)이면 비어 있다.
    StringView name;
    // 서버의 필드와 RPC다. NetSchemaDiff::fields의 firstField부터 필드가, 이어서 RPC가 있다.
    // hasFields가 거짓이면 싣지 않은 것이고, 둘 다 없는 타입과 다르다.
    bool hasFields = false;
    uint32 firstField = 0;
    uint32 fieldCount = 0;
    uint32 rpcCount = 0;
};

// 서버의 답이다. 이름은 쓸 때는 타입의 것을, 읽었을 때는 메시지를 가리킨다.
struct NetSchemaDiff {
    // 다른 타입의 전체 수다. types에는 앞의 것만 있을 수 있다.
    uint32 clientOnly = 0;
    uint32 serverOnly = 0;
    uint32 changed = 0;
    Array<NetSchemaDiffType> types{NetAllocator()};
    Array<NetSchemaDiffField> fields{NetAllocator()};

    Span<const NetSchemaDiffField> FieldsOf(const NetSchemaDiffType& type) const noexcept {
        return fields.View().Slice(type.firstField, type.fieldCount);
    }

    Span<const NetSchemaDiffField> RpcsOf(const NetSchemaDiffType& type) const noexcept {
        return fields.View().Slice(usize{type.firstField} + type.fieldCount, type.rpcCount);
    }
};

// 메시지에 실리는 이름이다. 글자의 중간에서 자르지 않는다. 받은 이름과 견줄 때 제 이름에도 쓴다.
ROCKS_NETSESSION_API StringView NetShortSchemaName(StringView name) noexcept;

// 답을 message에 쓴다. types의 앞에서부터 NetMaxSchemaDiffNameBytes만큼의 이름을 싣고, 남은
// 자리에 드는 필드 목록만 싣는다. 빠진 타입은 수로만 남는다. 오류: OutOfMemory.
ROCKS_NETSESSION_API Result<void> TryWriteSchemaDiff(const NetSchemaDiff& diff,
                                                     Array<uint8>& message) noexcept;

// 종류 byte까지 든 답을 읽는다. target은 비어 있어야 한다. 이름은 message를 가리킨다. 오류: 값이나
// 길이가 규칙을 어기면 CorruptData, OutOfMemory. 그때 target은 쓰지 않는다.
ROCKS_NETSESSION_API Result<void> TryReadSchemaDiff(Span<const uint8> message,
                                                    NetSchemaDiff& target) noexcept;

} // namespace rocks::net
