#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Text/Name.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <NetReplication/NetPlacedDirectory.h>

// 이름·에셋·클래스·배치 객체·prefab을 번호로 바꾸는 표와 그 wire
// 형식이다(Docs/Design/GameNetworking 6.9·6.17·6.58·6.59절).
namespace rocks {
class NamePool;
} // namespace rocks

namespace rocks::net {

enum class NetTokenKind : uint8 {
    None,
    Name,
    Asset,
    Class,
    Placed, // 레벨에 저장된 객체
    Prefab, // prefab 에셋과 그 구조의 해시
};

// 번호 하나가 뜻하는 값이다. 이름은 표기까지 같아야 같은 토큰이다.
struct NetToken {
    NetTokenKind kind = NetTokenKind::None;
    rocks::Name name{};
    // Placed면 저장된 Actor의 ID다.
    Guid id{};
    // Placed의 배치 번호다(NetPlacedName). 다른 종류면 0이다.
    uint32 placedIndex = 0;
    // Placed와 Prefab의 구조의 해시다. 다른 종류면 0이다.
    uint32 layout = 0;

    static NetToken Of(rocks::Name name) noexcept {
        return name.IsNone() ? NetToken{} : NetToken{.kind = NetTokenKind::Name, .name = name};
    }

    static NetToken Of(NetTokenKind kind, const Guid& id) noexcept {
        return id == Guid{} ? NetToken{} : NetToken{.kind = kind, .id = id};
    }

    static NetToken Of(const NetPlacedName& placed) noexcept {
        return placed.IsNull() ? NetToken{}
                               : NetToken{.kind = NetTokenKind::Placed,
                                          .id = placed.entity,
                                          .placedIndex = placed.index,
                                          .layout = placed.layout};
    }

    NetPlacedName Placed() const noexcept {
        return NetPlacedName{.entity = id, .index = placedIndex, .layout = layout};
    }

    friend bool operator==(const NetToken& left, const NetToken& right) noexcept {
        return left.kind == right.kind && left.id == right.id && left.name == right.name &&
               left.name.displayId == right.name.displayId &&
               left.placedIndex == right.placedIndex && left.layout == right.layout;
    }
};

struct NetTokenHash {
    uint64 operator()(const NetToken& token) const noexcept {
        const uint64 placed = uint64{token.layout} << 32 | token.placedIndex;
        return MixHash(token.name.displayId ^
                       MixHash(token.id.high ^ MixHash(token.id.low ^ MixHash(placed)))) ^
               static_cast<uint64>(token.kind);
    }
};

// 자리 하나를 싣는 방식이다.
enum class NetTokenForm : uint8 {
    Null,
    Known,   // 번호
    Define,  // 번호와 내용
    Literal, // 내용
};

inline constexpr uint32 NetTokenFormBits = 2;
inline constexpr uint32 NetMaxTokens = 65'535;

// 권한 쪽의 표다. 모든 연결이 함께 쓴다. 번호는 1부터다.
class ROCKS_NETREPLICATION_API NetTokenTable {
public:
    explicit NetTokenTable(uint32 limit) noexcept;

    // 없으면 더한다. 표가 찼거나 메모리가 없으면 0이다.
    uint32 FindOrAdd(const NetToken& token) noexcept;

    // 없으면 0이다.
    uint32 Find(const NetToken& token) const noexcept {
        const uint32* number = numbers_.Find(token);
        return number != nullptr ? *number : 0;
    }

    uint32 Count() const noexcept {
        return static_cast<uint32>(numbers_.Count());
    }

    bool IsFull() const noexcept {
        return Count() == limit_;
    }

    void Clear() noexcept {
        numbers_.Clear();
    }

private:
    HashMap<NetToken, uint32, NetTokenHash> numbers_;
    uint32 limit_;
};

// 받는 쪽의 표다. 상대가 정의한 것만 안다.
class ROCKS_NETREPLICATION_API NetReceivedTokens {
public:
    // 상대 때문에 이름 표에 새로 넣는 이름은 maxNewNames개까지다. 이름 표는 넣은 것을 놓지 않으므로
    // Clear로 되돌아가지 않는다.
    explicit NetReceivedTokens(uint32 maxNewNames) noexcept;

    // 오류: 같은 번호에 다른 내용이면 CorruptData, OutOfMemory.
    Result<void> TryDefine(uint32 number, const NetToken& token) noexcept;
    // 받은 이름을 표에서 찾거나 넣는다. 오류: 새 이름이 상한을 넘거나 표가 찼으면 CapacityExceeded(
    // 다시 해도 같다), NamePool::TryIntern의 오류.
    Result<Name> TryIntern(NamePool& names, StringView text) noexcept;
    // 정의한 적이 없거나 종류가 다르면 null이다.
    const NetToken* Find(uint32 number, NetTokenKind kind) const noexcept;

    void Clear() noexcept {
        tokens_.Clear();
    }

private:
    Array<NetToken> tokens_; // 번호 - 1의 자리
    uint32 maxNewNames_;
    uint32 newNames_ = 0;
};

// 내용을 쓴다. 이름은 text로 준다(Name이 아니면 비어 있다).
ROCKS_NETREPLICATION_API void WriteTokenContent(NetBitWriter& writer, const NetToken& token,
                                                StringView text) noexcept;

// 자리 하나를 읽고, 정의면 tokens에 적는다. 문법이 틀리면 reader가 실패한다. 오류: OutOfMemory,
// 이름이 왔는데 names가 null이면 Unsupported, NetReceivedTokens::TryIntern의 오류.
ROCKS_NETREPLICATION_API Result<NetToken> ReadToken(NetBitReader& reader, NetTokenKind kind,
                                                    NamePool* names,
                                                    NetReceivedTokens& tokens) noexcept;

// 번호를 쓰지 않는 방향(클라이언트 → 서버)의 자리 하나다. 언제나 Null이나 Literal이다.
ROCKS_NETREPLICATION_API void WriteLiteralToken(NetBitWriter& writer, const NetToken& token,
                                                StringView text) noexcept;

struct NetLiteralToken {
    NetToken token{}; // null이거나 unknown이면 kind가 None이다
    // 이쪽 이름 표에 없는 이름이다.
    bool unknown = false;
};

// WriteLiteralToken이 쓴 것을 읽는다. 상대가 보낸 이름을 이름 표에 넣지 않는다: 표는 넣은 것을 놓지
// 않으므로 상대가 끝없이 키울 수 있다. 문법이 틀리거나 번호가 왔으면 reader가 실패한다. 오류:
// OutOfMemory.
ROCKS_NETREPLICATION_API Result<NetLiteralToken>
ReadLiteralToken(NetBitReader& reader, NetTokenKind kind, const NamePool* names) noexcept;

} // namespace rocks::net
