#pragma once

#include <Core/Text/StringView.h>

namespace rocks::exchange_detail {

// Control Rig 임포트가 에셋에 적는 태그다(Docs/Design/UnrealExchange 28.5절).
inline constexpr StringView RigResultTag = "UnrealExchange.RigResult";
inline constexpr StringView RigResultConverted = "Converted";
inline constexpr StringView RigResultDisabled = "Disabled";
// 결과 번호의 차례다.
inline constexpr StringView RigResultValues[] = {RigResultConverted, RigResultDisabled};

// 임포트를 마친 그래프의 해시(HashRigGraph)다.
inline constexpr StringView RigGraphTag = "UnrealExchange.RigGraph";
// "<옮긴 노드 수>/<전체 노드 수>"다. 노드가 없으면 태그도 없다.
inline constexpr StringView RigNodesTag = "UnrealExchange.RigNodes";
inline constexpr StringView RigNodesSeparator = "/";
// 옮기지 못한 UE 노드의 타입이다. 종류마다 하나다.
inline constexpr StringView UntranslatedRigNodeTag = "UnrealExchange.UntranslatedRigNode";

} // namespace rocks::exchange_detail
