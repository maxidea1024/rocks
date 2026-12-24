#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Meta/FieldNetMeta.h>
#include <Meta/TypeSchema.h>
#include <Object/ContainerValueOps.h>

namespace rocks::net {

// 전용 방식으로 싣는 Core 수학 타입이다. 리플렉션에서는 struct지만 성분이 아니라 값 하나로 다룬다.
// 값은 schema 해시에 들어가므로 새 타입은 끝에 붙인다.
enum class NetMathType : uint8 {
    None,
    Vec3,
    Vec3d,
    Quat,
    Quatd,
    Rotator,
    Rotatord,
    Transform, // 멤버는 rotation·translation·scale 순서다. 필드의 지정자를 멤버에 나눠 준다
};

// 복제할 값 하나의 모양이다(Docs/Design/GameNetworking 6.16절). NetSchema는 이 나무만 보고 만든다.
// 등록된 타입에서 나무를 만드는 것은 따로 있고, 시험은 손으로 만든다.
//
// children: Struct는 멤버, Array·Set·Optional·StaticArray는 원소 하나, Map은 키와 값이다.
//
// 가리키는 것(이름, 지정자, enum schema, 컨테이너 연산, children)은 NetSchema를 만드는 동안만
// 유효하면 된다. enum schema와 컨테이너 연산은 예외로, NetSchema가 사는 동안 유효해야 한다.
//
// 사용 예:
//   const NetValueShape shapes[] = {
//       {.id = ChargeId, .name = "charge", .kind = ValueKind::Int32, .net = &ChargeNet}};
struct NetValueShape {
    Guid id{};
    StringView name{};
    ValueKind kind = ValueKind::Opaque;
    // enum·struct의 타입 ID, 참조의 기대 타입이다. 해시에 들어간다.
    TypeId type{};
    NetMathType math = NetMathType::None;
    const FieldNetMeta* net = nullptr;
    const EnumSchema* enumeration = nullptr;
    const RuntimeContainerOps* container = nullptr;
    // StaticArray의 원소 수다.
    uint32 elementCount = 0;
    // 리플렉션이 정한 컨테이너의 원소 수 상한(MaxElements)이다. 0이면 없다. NetMaxCount가 이보다 클
    // 수 없고, 기본 상한보다 작으면 이것이 상한이다.
    uint32 maxElements = 0;
    // 강한 참조(ObjectRef) 필드·멤버를 쓴다. 컨테이너의 원소는 컨테이너 연산이 쓴다.
    RuntimeReferenceAssignFunction assignReference = nullptr;
    // struct 멤버의 주소를 구한다. struct의 children에만 필요하다.
    void* (*address)(void* structValue) noexcept = nullptr;
    Span<const NetValueShape> children{};
};

} // namespace rocks::net
