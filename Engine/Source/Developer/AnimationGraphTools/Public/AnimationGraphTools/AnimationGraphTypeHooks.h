#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

// 애니메이션 그래프의 Build 의존을 등록한다(Docs/Design/AnimationGraph 13.7·13.10절): 클립의 가산
// 종류와 블렌드의 축 수를 컴파일이 읽으므로 그 에셋이 바뀌면 그래프를 다시 쿠킹한다. state는 쓰지
// 않는다.
//
// 오류: table의 등록 오류, 할당 실패. 실패하면 이번에 더한 것을 되돌린다.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
RegisterAnimationGraphTypeHooks(void* state, AssetTypeHookTable& table,
                                Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
