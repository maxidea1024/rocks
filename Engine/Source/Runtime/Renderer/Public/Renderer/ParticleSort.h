#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Platform/PlatformMath.h>

// 입자 정렬 키와 정렬이다(Docs/Design/Renderer 53.13절 5.3 — UE NiagaraRenderer.cpp
// FParticleOrderAsUint). 키 오름차순이 그리는 순서다. 같은 키는 입자 번호 순이라 결과가 늘 같다.
namespace rocks::render {

struct ParticleSortEntry {
    uint32 key = 0;
    uint32 index = 0;
};

// 유한하지 않은 값의 키다(맨 뒤).
inline constexpr uint32 ParticleSortLastKey = 0xFFFF'FFFFu;

// 실수 순서를 지키는 정수 키다. ascending이 거짓이면 큰 값이 먼저다.
ROCKS_RENDERER_API uint32 MakeParticleSortKey(float value, bool ascending) noexcept;

// entries를 키 오름차순으로 정렬한다. entries는 index 오름차순으로 들어온다(같은 키의 순서를
// 지킨다). scratch는 entries와 같은 크기의 작업 자리다. radix면 기수 정렬, 아니면 비교 정렬이고
// 결과는 같다.
ROCKS_RENDERER_API void SortParticles(Span<ParticleSortEntry> entries,
                                      Span<ParticleSortEntry> scratch, bool radix) noexcept;

} // namespace rocks::render
