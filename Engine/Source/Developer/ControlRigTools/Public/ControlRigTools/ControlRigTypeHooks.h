#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

// 컨트롤 rig의 Build 의존을 등록한다(Docs/Design/ControlRig 16.7절): 함수를 가져오는 rig들이다.
// 함수는 컴파일할 때 펼치므로 그 에셋이 바뀌면 부르는 rig를 다시 쿠킹한다. state는 쓰지 않는다.
//
// 오류: table의 등록 오류, 할당 실패. 실패하면 이번에 더한 것을 되돌린다.
ROCKS_CONTROLRIGTOOLS_API Result<void>
RegisterControlRigTypeHooks(void* state, AssetTypeHookTable& table,
                            Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
