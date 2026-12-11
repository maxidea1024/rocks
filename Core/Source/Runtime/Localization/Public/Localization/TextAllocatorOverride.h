#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks {

// 시험 전용이다: 이 범위 동안 호출 스레드의 문구 allocator를 바꾼다(Docs/Design/Localization
// 4.8절). 실패를 주입하는 allocator로 Text·catalog·해석의 할당 실패 경로를 시험할 때 쓴다. 다른
// 스레드의 Text 생성에는 영향이 없다(thread-local).
//
// 바꾼 동안의 실패 처리: 문구 allocator의 할당 실패는 원래 Fatal이지만, 이 범위 안에서는 실패를
// 돌려준다 — Result를 돌려주는 함수(Localized·CatalogSnapshot::Create·ResolveText)는 그 오류를,
// Text를 돌려주는 함수(FromValue·Integer·Format)는 비어 있는 Text를 돌려준다.
//
// 수명: 범위 안에서 만든 노드·String은 바꾼 allocator에 있고, 노드가 자기 allocator를 기억하므로
// 범위가 끝난 뒤(다른 범위 안에서도) 쓰고 풀 수 있다. 다만 그 allocator가 파괴되기 전에 모두 풀어야
// 한다(allocator를 시험이 소유하므로). 시험은 끝에서 그 allocator의 live 할당이 0인지 확인한다.
// 중첩할 수 있다(안쪽 범위가 끝나면 바깥 allocator로 돌아간다). 다른 스레드로 넘기지 않는다.
//
// 사용 예:
//   NFailAllocator failing(system, 3);
//   {
//       ScopedTextAllocatorOverride scope(failing);
//       Text made = Text::FromValue(name);     // 세 번째 할당부터 실패하면 비어 있음
//   }
class ROCKS_LOCALIZATION_API ScopedTextAllocatorOverride {
public:
    explicit ScopedTextAllocatorOverride(Allocator& allocator) noexcept;
    ~ScopedTextAllocatorOverride() noexcept;

    ScopedTextAllocatorOverride(const ScopedTextAllocatorOverride&) = delete;
    ScopedTextAllocatorOverride& operator=(const ScopedTextAllocatorOverride&) = delete;

private:
    Allocator* previous_ = nullptr;
};

} // namespace rocks
