#pragma once

#include <Core/Memory/Allocator.h>

// AssetTextSource 모듈 안에서 함께 쓰는 allocator다. 공개 API가 아니다.
namespace rocks::detail {

// 모듈이 소유한 기본 allocator다(공개 API에 allocator 인자를 두지 않는다). 본문을 푸는 임시
// Registry·Stage·노드 표가 쓴다(모은 문구 문자열은 문구 allocator TextAllocator가 가진다). 프로세스
// 수명이고 어느 스레드에서든 쓸 수 있다.
Allocator& AssetTextSourceAllocator() noexcept;

} // namespace rocks::detail
