#pragma once

#include <Core/Text/StringView.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// User 객체 리더가 찾을 binding 하나다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md
// 10.17.5절).
// - name: "User." 이름이다(비면 없음 — 경고 없음).
// - type: 기대 객체 타입이다(메시는 PlumeTypes::StaticMesh, 머티리얼은 PlumeTypes::Material).
//
// 사용 예:
//   const PlumeUserObjectBinding binding{"User.Rock", PlumeTypes::StaticMesh};
//
// 수명: name은 PlumeUserObjectReader::Build가 끝날 때까지만 유효하면 된다(리더가 복사한다).
struct PlumeUserObjectBinding {
    StringView name;
    PlumeTypeId type;
};

} // namespace rocks
