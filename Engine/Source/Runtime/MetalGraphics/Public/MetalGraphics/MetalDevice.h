#pragma once

#include <Graphics/Device.h>

namespace rocks::graphics {

// Metal 장치를 만든다(설계: Docs/Design/MacPlatform.ko.md MD7, ShaderSystem 7.2절 Metal 전개).
// macOS Apple silicon(Apple7 GPU family 이상)의 기본 장치(MTLCreateSystemDefaultDevice)를 쓴다.
//
// 실패:
// - macOS가 아니면 Unsupported다.
// - Metal 장치가 없거나 Apple7 family가 아니면 Unsupported다(CookSampling Metal·Mac 열의 보장 —
//   BC 압축, 16비트 정규화 필터 등 — 을 지킬 수 없다).
// - 그 밖의 API 실패는 DependencyFailed, 할당 실패는 OutOfMemory다.
// - report가 있으면 실패한 단계와 설명을 적는다(성공이면 code만 None으로 둔다).
//
// 사용 예:
//   DeviceCreateReport report;
//   auto created = graphics::CreateMetalDevice(allocator, {}, &report);
//
// 구현 규약:
// - 프레임은 command buffer 하나에 기록하고 EndFrame이 업로드 command buffer → 프레임 command
//   buffer 순으로 commit한다(D3D11·D3D12와 같은 GX8 순서). 각 command buffer 끝에 MTLSharedEvent
//   값을 신호하며 그 값이 fence 값이다.
// - 버퍼는 Shared 저장소(Apple silicon 통합 메모리)이고 초기 데이터는 생성 호출이 바로 쓴다.
//   텍스처는 Private 저장소이고 초기 픽셀·갱신은 업로드 ring(Shared MTLBuffer)에서 blit으로 올린다.
// - 스왑체인은 창 내용 view의 CAMetalLayer다. Srgb 색 공간의 layer는 BGRA8Unorm_sRGB라(Metal
//   layer는 RGBA8 순서를 받지 않는다) 파이프라인 색 형식 RGBA8UnormSrgb는 스왑체인 패스에서
//   BGRA8Unorm_sRGB 변형으로 그린다.
// - 셰이더는 쿠킹된 metallib(METAL_SM5, CreateShader)다. 그리기 상수는 buffer 0(set*Bytes), 정점
//   stream n은 buffer 30 - n, 자원은 셰이더 layout의 Metal 인덱스다.
// - 래스터 앞면은 화면 반시계(MTLWindingCounterClockwise)이고 PipelineDesc::cullMode를 따른다.
// - compute는 아직 없다(DeviceFeatures::computeShaders 거짓 — Metal dispatch는 thread group 크기가
//   필요한데 셰이더 layout v5에 그 값이 없다).
ROCKS_METALGRAPHICS_API Result<UniquePtr<Device>>
CreateMetalDevice(Allocator& allocator, const DeviceDesc& desc,
                  DeviceCreateReport* report = nullptr) noexcept;

} // namespace rocks::graphics
