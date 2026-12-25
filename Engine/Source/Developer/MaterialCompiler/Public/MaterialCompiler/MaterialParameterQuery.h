#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialListedParameter.h>
#include <MaterialCompiler/MaterialTranslationInput.h>

// 머티리얼의 파라미터를 번역하지 않고 모은다(Docs/Design/MaterialEditor 15.4절).
namespace rocks::material {

// input 그래프와 부르는 함수·레이어의 파라미터 노드를 out에 담는다(out을 비우고 채운다, 노드 순).
// 번역과 같은 방법으로 펼치므로 함수 안의 파라미터는 호출마다 하나이고, 출처가 번역의 출처와 같다.
// 이름이 없는 파라미터와 속성을 읽지 못하는 노드는 뺀다. MaterialSample 안의 static 파라미터는
// 인스턴스가 바꿀 수 없어서 뺀다.
//
// reachesResult는 활성 출력 핀과 custom 출력 노드에서 거슬러 정한다. StaticSwitchParameter와
// StaticSwitch는 지금 값의 쪽만 따라간다(input.staticParameters를 먼저 본다). 품질·기능·pass로
// 고르는 스위치는 모든 쪽을 따라간다. StaticSwitch의 Value에 그런 스위치가 이어져 있으면
// input.target에서의 값을 쓴다. 숨긴 레이어와 끈 호출의 파라미터도 모으되 닿지 않는다. 그래프에
// 오류가 있어도 모은다. 레이어 구성이 틀렸으면 그 안을 모두 닿는 것으로 본다. 접힌 그래프를 풀지
// 못했으면 모두 닿는 것으로 본다.
//
// 사용 예:
//   Array<MaterialListedParameter> parameters(allocator);
//   if (auto listed = ListMaterialParameters(allocator, input, parameters); !listed) { ... }
//
// 수명: out의 포인터는 input의 문서와 원본 공급이 살아 있는 동안 쓴다.
// 오류: 문서 도메인이 다르거나 출력 노드가 없으면 InvalidArgument, 할당 실패. 실패하면 out은 빈다.
ROCKS_MATERIALCOMPILER_API Result<void>
ListMaterialParameters(Allocator& allocator, const MaterialTranslationInput& input,
                       Array<MaterialListedParameter>& out) noexcept;

} // namespace rocks::material
