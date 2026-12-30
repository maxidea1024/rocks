#pragma once

#include <Core/Containers/Span.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialCustomOutputKind.h>
#include <MaterialSchema/MaterialNodeDefinition.h>

namespace rocks::material {

struct MaterialLoweringTable;

// 노드를 등록하는 묶음 하나다(Docs/Design/Terrain 14.6.1절): 모듈 하나가 내놓는 노드 정의와 그
// 사용자 출력, lowering 테이블이다. MaterialNodeLibrary가 갖는다.
//
// 수명: 이름과 배열은 등록한 모듈의 정적 data다. lease가 그 모듈을 메모리에 붙들어 둔다(정적으로
// 링크한 모듈은 빈 lease다).
struct MaterialNodeGroup {
    // 진단에 쓰는 이름이다(보통 모듈 이름).
    StringView name;
    // 정의 배열들이다. 원소의 주소가 정의의 정체다(같은 정의를 두 배열에 넣지 않는다).
    Span<const Span<const MaterialNodeDefinition>> definitions;
    // 정의 가운데 사용자 출력 노드의 출력이다.
    Span<const MaterialCustomOutputKind> customOutputs;
    // 노드를 IR로 내리는 함수 테이블이다. 내용은 MaterialCompiler만 안다. null이면 이 묶음의
    // lowering은 MaterialCompiler 내장 테이블에 있다(엔진 노드 묶음).
    const MaterialLoweringTable* lowerings = nullptr;
    ModuleLease lease;
};

} // namespace rocks::material
