#pragma once

#include <IgnisCore/Scene/BakeSurfaceImage.h>
#include <IgnisCore/Scene/BakeSurfaceSampling.h>

// 표면 채널 하나의 형식 규칙이다(BakeSurfaceImage 주석). 읽기와 장면 검사가 함께 쓴다.
namespace rocks::bake_surface_check {

// 있는 채널의 값 개수다. 격자 한 변이 BakeInstanceGridMaxSize보다 크면 거짓이다(넘침도 막는다).
bool ValueCount(uint32 size, uint8 components, BakeSurfaceSampling sampling, uint64& out) noexcept;

// 채널이 있음(present)과 성분 수·길이·유한 값 규칙에 맞는지다. present가 거짓이면 size·components가
// 0이고 values가 비어야 한다.
bool ImageValid(const BakeSurfaceImage& image, bool present, uint8 components,
                BakeSurfaceSampling sampling) noexcept;

} // namespace rocks::bake_surface_check
