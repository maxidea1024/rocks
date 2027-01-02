#pragma once

#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

// 등록이 복제 지정자 블록(FieldSchema::net — Docs/Design/GameNetworking 6.16절)을 검사·배치·깊게
// 복사하는 내부 도우미다(정의는 TypeRegistryNetMeta.cpp). MetaCompiler를 거치지 않는
// 발급자(Sparks·수동 등록)도 같은 불변식을 지키게 한다. 값 종류와 지정자가 맞는지(예: 문자열에
// NetRange)는 복제 schema를 만들 때 NetReplication이 본다.
namespace rocks {
struct RuntimeFieldOps;
}

namespace rocks::detail {

// 레코드 블록 안 FieldNetMeta 배열의 배치다. 문자열 byte(textBytes)는 레코드의 문자열 영역에
// 더한다.
struct NetMetaBlockLayout {
    usize metas = 0;
    usize textBytes = 0;
    usize offset = 0;

    // start 뒤에 배열을 놓고 끝 위치를 돌려준다.
    usize Place(usize start) noexcept;
};

// 필드를 선언한 자리다. 자리마다 받는 지정자가 다르다.
enum class NetMetaPlace : uint8 {
    ClassField,
    StructMember, // 값 지정자만 갖는다
    InputMember   // TypeFlags::NetInput struct의 멤버다. 값 지정자와 edge를 갖는다
};

// RPC 매개변수(ROCKS_PARAMETER)의 값 지정자가 맞는지다. 거부 이유를 돌려주고, 맞으면 비어 있다.
StringView ParameterNetMetaProblem(const FieldNetMeta& net) noexcept;

// fields의 복제 블록을 검사한다. 이벤트·EditorOnly 필드에는 둘 수 없다. 위반은 원인을
// Object.TypeRegistry Error 로그로 남기고 InvalidArgument다.
Result<NetMetaBlockLayout> ValidateFieldNetMetas(Span<const FieldSchema> fields,
                                                 NetMetaPlace place) noexcept;

// 클래스 필드의 함수표가 복제 블록과 맞는지다: 복제 필드는 storage가 있고 객체 밖 필드·런타임 참조
// 칸이 아니며, onReplicated는 복제 필드에만 있고 call이 있다. 위반은 로그와 거짓이다.
bool ValidateNetFieldOps(const FieldSchema& field, const RuntimeFieldOps& ops) noexcept;

// 검사를 마친 블록을 block(layout으로 배치한 레코드 블록)에 깊게 복사하고 문자열을 text에 이어
// 쓴다. fields는 레코드에 복사한 필드 배열(source와 같은 순서)이고 net을 복사본으로 바꾼다.
void CopyFieldNetMetas(const NetMetaBlockLayout& layout, uint8* block,
                       Span<const FieldSchema> source, FieldSchema* fields, uint8*& text) noexcept;

// 복제 번호를 정한다. fields는 상속 필드를 포함한 이 타입의 필드,
// baseFields·baseNumbers·baseCount는 기반 레코드의 필드와 번호 표(기반이나 복제 필드가 없으면 비어
// 있다)다. order(번호 → 위치, 복제 필드 수만큼)와 numbers(위치 → 번호, fields.Size()개)를 채운다.
// 자기 필드는 FieldNetMeta::order 순이고 같으면 표 순서다.
void NumberNetFields(Span<const FieldSchema> fields, Span<const FieldSchema> baseFields,
                     const uint32* baseNumbers, uint32 baseCount, uint32* order,
                     uint32* numbers) noexcept;

// 두 블록이 같은지다(둘 다 null이면 같다 — 상속 필드 대조).
bool SameFieldNetMeta(const FieldNetMeta* left, const FieldNetMeta* right) noexcept;

} // namespace rocks::detail
