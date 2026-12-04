#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

// 렌더러 RS4 인스턴스 간추리기 self-test다(Docs/Design/Renderer 27.8절). 합성 표지(일부만 보임)로
// 선택 → 배타 scan → 쓰기 → 간접 인자 pass를 엔진 셰이더로 돌리고 목록·인자를 읽어 CPU 기대와
// 대조한다(엔진 셰이더만 — GLES 포함 모든 장치).
namespace sandbox {

rocks::uint32 RunInstanceCullingChecks(const char* name, rocks::graphics::Device& device,
                                       rocks::Allocator& allocator) noexcept;

} // namespace sandbox
