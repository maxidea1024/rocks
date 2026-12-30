#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <UnrealExchange/ExchangeImportRun.h>

namespace rocks::exchange_detail {

// 이번 실행이 임포트한 머티리얼과 Control Rig의 결과를 모은 줄들을 out에 붙인다
// (Docs/Design/UnrealExchange 10.2절). 임포터가 에셋에 적은 태그를 색인에서 읽는다. 그런 에셋이
// 없으면 붙이지 않는다. command는 줄의 머리다. 오류: 할당 실패.
//
//   asset-import-unreal: materials: 12 translated, 3 baked, 1 default
//   asset-import-unreal: control rigs: 4 converted, 1 disabled
//   asset-import-unreal: control rig nodes: 511 of 514 converted
//   asset-import-unreal: control rig node not converted: /Script/ControlRig.RigUnit_A (2 rigs)
//
// 마지막 줄은 노드의 종류마다 하나이고 그것이 든 rig가 많은 것부터다.
Result<void> AppendResultSummary(StringBuilderBase& out, StringView command,
                                 const ExchangeImportResult& result, const AssetIndex& index,
                                 Allocator& allocator) noexcept;

} // namespace rocks::exchange_detail
