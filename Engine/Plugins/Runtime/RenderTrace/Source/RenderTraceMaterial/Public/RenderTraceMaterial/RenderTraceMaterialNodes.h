#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialNodeModule.h>

// RenderTrace 플러그인의 머티리얼 노드다(Docs/Design/MaterialSystem 21.4절). 표면의 한 점에서
// 물리 재질마다의 값을 내고, 렌더러가 값이 가장 큰 재질을 고른다.
namespace rocks {

inline constexpr StringView RenderTracePhysicalMaterialOutputNodeType =
    "RenderTrace.PhysicalMaterialOutput";
// 이 노드의 추가 출력 이름이다. 지형의 출력 "PhysicalMaterial"과 다르다: 그 이름은 지형 셰이더를
// 켠다.
inline constexpr StringView RenderTracePhysicalMaterialOutputName = "RenderTracePhysicalMaterial";

// 노드 묶음이다. RegisterMaterialNodes에 넘긴다. 모듈을 올린 프로그램에서는 모듈 객체가 이미
// 등록했으므로 부르지 않는다. 시험은 자기 MaterialNodeLibrary에 등록할 때 쓴다.
//
// 사용 예:
//   auto registered = material::RegisterMaterialNodes(RenderTraceMaterialNodes(), library);
ROCKS_RENDERTRACEMATERIAL_API material::MaterialNodeModuleDesc
RenderTraceMaterialNodes(ModuleLease lease = {}) noexcept;

} // namespace rocks
