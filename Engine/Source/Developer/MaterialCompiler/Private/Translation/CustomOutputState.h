#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialLoweringEntry.h>
#include <MaterialSchema/MaterialCustomOutputKind.h>

namespace rocks::material::detail {

// 머티리얼 캐시 출력 노드 종류다. 번역하지 않으므로 출력 종류에는 없지만 뿌리 노드다.
inline constexpr StringView CustomOutputCacheType = "Material.MaterialCacheOutput";

// 번역 한 번에서 사용자 출력 종류 하나의 상태다. 앞의 BuiltinMaterialCustomOutputs().Size()개가
// 엔진 노드의 종류(테이블 순)이고 나머지는 등록한 종류(종류 이름 순)다.
struct CustomOutputState {
    const MaterialCustomOutputKind* kind = nullptr;
    // 종류 이름이다. 문서에 없는 종류면 빈 이름이다.
    Name type;
    MaterialLoweringFn check = nullptr;
    // 출력 수다. 입력 수가 변하는 종류는 노드를 번역할 때 정한다.
    uint32 count = 0;
    bool registered = false;
    // 그래프에 이 종류의 노드가 있는가다.
    bool present = false;
};

} // namespace rocks::material::detail
