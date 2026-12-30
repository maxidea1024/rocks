#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/Allocator.h>

// EditorAssetSourceHost 모듈 안에서 함께 쓰는 것이다. 공개 API가 아니다.
namespace rocks::detail {

// 원천 호스트 로그 범주다(Docs/Design/RocksStrata 39.3절 2).
inline constexpr LogCategory LogEditorAssetSourceHost{"EditorAssetSourceHost"};

// 모듈이 소유한 기본 allocator다(공개 API에 allocator 인자를 두지 않는다). 프로세스 수명이고
// 어느 스레드에서든 쓸 수 있다(원천 scheduler의 scratch이기도 하다).
Allocator& EditorAssetSourceHostAllocator() noexcept;

} // namespace rocks::detail
