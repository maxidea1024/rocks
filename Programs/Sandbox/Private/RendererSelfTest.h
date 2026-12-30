#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 렌더러 RS0a2d self-test(Docs/Design/Renderer 22.9.2절·22.11절, Sandbox --renderer-self-test)를
// 실제 장치로 확인한다. 1부(RS0a2d1): Renderer(장면·GPU Scene·view·묶음)와 RendererGpu(depth
// prepass)로 내장 Cube·Plane 인스턴스를 그리고, 깊이 readback이 CPU 광선-상자(평면) 깊이와 같은지
// 본다 — 회전· 비균일 scale·음수 행렬식(Front 컬)·2^24 cm 밖 큰 월드·뒤를 향한 Plane 컬링·여러
// 묶음(instanceListOffset ≠ 0)·직교 view, 검증 계층 오류 0. 활성 엔진 셰이더
// 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunRendererChecks(const char* name, rocks::graphics::Device& device,
                                rocks::Allocator& allocator) noexcept;

} // namespace sandbox
