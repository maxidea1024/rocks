#pragma once

#include <Core/Containers/Span.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialLoweringTable.h>
#include <MaterialSchema/MaterialCustomOutputKind.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/MaterialNodeRegistration.h>

namespace rocks::material {

// 모듈 하나가 내놓는 머티리얼 노드다(RegisterMaterialNodes의 인자).
struct MaterialNodeModuleDesc {
    // 진단에 쓰는 이름이다(보통 모듈 이름).
    StringView name;
    // 노드 정의 배열들이다.
    Span<const Span<const MaterialNodeDefinition>> definitions;
    // 정의 가운데 사용자 출력 노드의 출력이다.
    Span<const MaterialCustomOutputKind> customOutputs;
    // 정의마다의 lowering이다. 비우면 정의가 모두 사용자 출력 노드이거나 PrerequisiteMissing
    // 상태여야 한다.
    const MaterialLoweringTable* lowerings = nullptr;
    // 정의와 함수가 있는 모듈을 붙들어 두는 lease다. 실행 파일에 정적으로 링크한 모듈은 비운다.
    ModuleLease lease;
};

// 모듈의 머티리얼 노드를 등록한다(Docs/Design/Terrain 14.6.1절). 모듈 Startup에서 부르고 돌려받은
// 등록을 Shutdown에서 놓는다. 첫 쿠킹 pass 전에 끝낸다: 노드를 하나라도 등록하면 모든 머티리얼의
// 쿠킹 키가 바뀌므로, 머티리얼을 쿠킹하는 프로그램은 같은 모듈을 올려야 같은 키를 얻는다.
//
// 오류(실패하면 아무것도 등록되지 않는다):
// - InvalidArgument: MaterialNodeLibrary::Register의 정의·사용자 출력 검사, 상태가 Implemented인
//   정의에 lowering도 사용자 출력도 없음, 둘 다 있음(출력 노드의 lowering은 불리지 않는다), 정의에
//   없는 종류의 lowering, 같은 종류의 lowering 둘, 함수가 비었음, eagerInputs가 정적 입력 핀이
//   아니거나 lazyInputs 없이 있음, outputChecks의 종류가 사용자 출력이 아니거나 두 번 있거나 함수가
//   비었음.
// - AlreadyExists: 다른 모듈이나 엔진 노드에 같은 종류 이름이나 사용자 출력 이름이 있음.
// - 할당 실패.
//
// 사용 예:
//   constexpr Span<const MaterialNodeDefinition> MyNodeLists[] = {MyNodes};
//   MaterialNodeModuleDesc desc;
//   desc.name = "MyModule";
//   desc.definitions = MyNodeLists;
//   desc.lowerings = &MyLowerings;
//   auto registered = RegisterMaterialNodes(Move(desc));
//
// 스레드: 모듈을 올리고 내리는 스레드에서 부른다. library는 시험이 따로 만든 라이브러리를 줄 때만
// 바꾼다.
ROCKS_MATERIALCOMPILER_API Result<MaterialNodeRegistration>
RegisterMaterialNodes(MaterialNodeModuleDesc desc,
                      MaterialNodeLibrary& library = MaterialNodeLibrary::Get()) noexcept;

} // namespace rocks::material
