#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringBuilder.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetStateNotes.h>
#include <NetTransport/NetCaptureNotes.h>

namespace rocks::net {

// 이름 표 하나의 상한이다. 읽은 표는 메모리에서 몇십 배가 되므로, 틀린 파일이 메모리를 다 쓰지 않게
// 한다.
inline constexpr usize NetMaxCaptureNamesBytes = usize{8} << 20;

// 쪽지의 번호에 이름과 값 푸는 법을 붙이는 표를 만든다(Docs/Design/GameNetworking 7.66절). 표는
// 타입을 쥐지 않으므로 타입의 등록을 막지 않고 World보다 오래 살아도 된다. World마다 하나를 만들어
// 그 World의 연결 모두에 준다(NetConnection::SetCaptureNames). 오류: OutOfMemory, 표가
// NetMaxCaptureNamesBytes보다 크면 CapacityExceeded.
ROCKS_NETREPLICATION_API Result<SharedPtr<const NetCaptureNames>>
TryMakeNetCaptureNames(const NetSchemaTable& table) noexcept;

// 캡처 파일의 이름 표를 읽은 것이다. 글은 파일 byte를 빌린다.
//
// 사용 예:
//   NetSchemaNames names;
//   if (!names.TryRead(content)) { ... }
//   const NetNamedType* type = names.TypeAt(note.schema);
//   if (type != nullptr && note.number < type->fields.Size()) {
//       DescribeNetNoteValue(type->fields[note.number], note, frame.content, text);
//   }
struct NetNamedField {
    StringView name{};
    NetValueForm form = NetValueForm::None;
    // 앞의 상태가 없어도 값을 풀 수 있는지다. 아니면 마디는 뜻이 없다. struct면 멤버 가운데 풀 수
    // 없는 것이 있어도 참이다.
    bool isReadable = false;
    // struct의 멤버면 단위의 번호다(NetValueNode::unit).
    uint8 unit = 0;
    // NetDelta 필드의 단위 수다. 0이 아니면 갱신에는 실은 단위의 mask가 앞에 있다.
    uint8 unitCount = 0;
    // struct의 멤버다. struct가 아니면 비어 있다. 블록은 NetNamedType::members가 갖는다.
    Span<const NetNamedField> members{};
    // 조종하는 연결에 쓰는 법과 나머지에 쓰는 법이다. 부호와 범위만 있고 열거자의 이름은 없다.
    NetValueNode controller{};
    NetValueNode observer{};
};

struct NetNamedType {
    explicit NetNamedType(Allocator& allocator) noexcept
        : fields(allocator), rpcs(allocator), choices(allocator), members(allocator) {
    }

    StringView name{};
    Array<NetNamedField> fields;         // NetSchema의 필드 번호 차례
    Array<StringView> rpcs;              // RPC 번호 차례. "Door::Open"
    Array<Array<int64>> choices;         // 열거형 필드의 값 표. 필드의 마디가 가리킨다
    Array<Array<NetNamedField>> members; // struct마다의 멤버. 필드와 멤버가 가리킨다
};

class ROCKS_NETREPLICATION_API NetSchemaNames {
public:
    NetSchemaNames() noexcept;

    // 다시 부르면 앞의 것을 버린다. 틀린 글이나 수면 CorruptData이고 비어 있다. 값 푸는 법만 틀린
    // 필드는 isReadable이 거짓이 될 뿐이다. 오류: CorruptData, OutOfMemory.
    Result<void> TryRead(Span<const uint8> content) noexcept;

    uint32 Count() const noexcept {
        return static_cast<uint32>(types_.Size());
    }

    // 모르는 번호면 null이다.
    const NetNamedType* TypeAt(uint32 number) const noexcept {
        return number < types_.Size() ? &types_[number] : nullptr;
    }

private:
    Array<NetNamedType> types_;
};

// 쪽지가 가리키는 필드의 값을 글로 쓴다. content는 NetStateNote::start가 세는 내용이다. 풀 수
// 없거나, 읽고 난 자리가 쪽지의 길이와 다르거나, 내용이 잘렸으면 앞의 64 bit를 16진수로
// 쓴다("0x1f..."). struct는 실린 멤버만 "{location: (1, 2, 3)}"으로 쓴다. 이 파일만으로 풀 수 없는
// 멤버(비어 있지 않은 참조와 이름, 문자열, 컨테이너)를 만나면 거기서부터 16진수다. 오류: out의 것,
// OutOfMemory.
ROCKS_NETREPLICATION_API Result<void> DescribeNetNoteValue(const NetNamedField& field,
                                                           const NetStateNote& note,
                                                           Span<const uint8> content,
                                                           StringBuilderBase& out) noexcept;

// 내용의 한 구간을 16진수로 쓴다. 먼저 온 bit가 낮은 자리다. 64 bit를 넘으면 "..."이 붙는다.
ROCKS_NETREPLICATION_API Result<void> DescribeNetNoteBits(const NetStateNote& note,
                                                          Span<const uint8> content,
                                                          StringBuilderBase& out) noexcept;

} // namespace rocks::net
