#pragma once

#include <Base/Types.h>

namespace rocks {

// 포트 class의 선언 제한 bit다(Docs/Design/Plume/09-DataPorts/09.14-Pu8f3RendererInfoPorts.ko.md
// 9.14.4절 — 포트 서술 classFlags, UE ENiagaraTypeRegistryFlags에서 AllowUserVariable·
// AllowSystemVariable을 뺀 타입). 켠 bit의 선언·이름공간을 시스템 컴파일이 오류로 막는다(PUD298).
// - NoUserParameter: 이 class 타입의 User 선언을 받지 않는다(컴포넌트가 바깥에서 참조를 바꾸면 안
//   되는 포트 — 렌더러 정보 포트).
// - NoSystemParameter: 이 class 타입 값을 System. 이름에 쓰거나 입자 스크립트가 System. 이름으로
//   읽지 못한다(sprite 렌더러 정보 포트).
// - ReadsOwnerEmitterAttributes: 이미터 자기 그래프가 이 class 포트를 쓰면 그 이미터의 입자 속성을
//   다듬지 않는다(UE HasInternalAttributeReads(Owner, Provider)가 Owner == Provider일 때 참인 class
//   — Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.6절, Export 포트).
enum class PlumePortClassFlags : uint8 {
    None = 0,
    NoUserParameter = 1u << 0,
    NoSystemParameter = 1u << 1,
    ReadsOwnerEmitterAttributes = 1u << 2,
};

// 아는 bit 전부다(포트 등록이 모르는 bit를 거절한다).
inline constexpr uint8 PlumePortKnownClassFlags = 0x07;

constexpr PlumePortClassFlags operator|(PlumePortClassFlags left,
                                        PlumePortClassFlags right) noexcept {
    return static_cast<PlumePortClassFlags>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

constexpr PlumePortClassFlags operator&(PlumePortClassFlags left,
                                        PlumePortClassFlags right) noexcept {
    return static_cast<PlumePortClassFlags>(static_cast<uint8>(left) & static_cast<uint8>(right));
}

// value에 flag가 켜져 있는지다.
constexpr bool HasPlumePortClassFlag(PlumePortClassFlags value, PlumePortClassFlags flag) noexcept {
    return (value & flag) != PlumePortClassFlags::None;
}

} // namespace rocks
