#pragma once

#include "EngineShaderProbe.h"

#include "SandboxShaders.h"

#include <Graphics/Device.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 엔진 셰이더 SL1 probe의 장치 연결이다(Docs/Design/EngineShaders 14.6절 2항): CS 전용
// API(ComputeDispatch· WaveOperations) compute probe와 텍스처를 읽는 유틸리티 PS probe.
// EngineShaderSelfTest.cpp가 SL0 probe 뒤에 부른다.
namespace sandbox::engine_shaders {

// ProbeCommon.rsh ProbeConstants의 C++ 판이다(96 byte — 레이아웃 표는 SandboxShaders.h
// ProbeConstantLayouts).
struct alignas(16) ProbeConstants {
    rocks::shader::ShaderUint4 control;
    rocks::shader::ShaderFloat4 parameters;
    rocks::shader::ShaderFloat4x4 values;
};

// CS probe가 쓰는 버퍼와 그 쓰기 view다.
struct StorageBuffer {
    rocks::graphics::BufferHandle buffer;
    rocks::graphics::BufferViewHandle view;
};

void Release(rocks::graphics::Device& device, StorageBuffer& storage) noexcept;

// 0으로 시작하는 쓰기 버퍼와 그 쓰기 view(구조화, indirect면 raw)를 만든다.
bool CreateStorage(rocks::graphics::Device& device, Allocator& allocator, uint32 bytes,
                   uint32 stride, bool indirect, StorageBuffer& out) noexcept;

// 활성 집합의 (타입, 퍼뮤테이션) compute 파이프라인이다(쓰기 버퍼 slot 0 = writable, 읽기 버퍼 slot
// 0 = readable — 비었으면 없음).
rocks::Result<rocks::graphics::PipelineHandle>
ComputePipeline(rocks::graphics::Device& device, const shaders::ShaderTypeDesc& type,
                uint32 permutation, rocks::StringView writable,
                rocks::StringView readable = {}) noexcept;

Span<const rocks::uint8> ConstantBytes(const ProbeConstants& constants) noexcept;

bool ReadWords(rocks::graphics::Device& device, rocks::graphics::BufferHandle buffer,
               Array<uint32>& words, usize count) noexcept;

void PrintDeviceError(rocks::graphics::Device& device) noexcept;

// ComputeProbes.rsf CS probe(ComputeDispatch 함수·감싼 dispatch·간접 인자·그룹 연산 두 경로)를
// 돌리고 CPU 기준과 대조한다.
void RunComputeProbes(ProbeContext& context, rocks::graphics::Device& device) noexcept;

// WorkDistributionProbes.rsf(웨이브 안에서 일 나누기)를 돌리고 일마다 한 번씩 간 스레드를 CPU
// 계산과 대조한다.
void RunWorkDistributionProbes(ProbeContext& context, rocks::graphics::Device& device) noexcept;

// LayeredSurfaceProbes.rsf(화소 데이터 묶기·풀기 왕복)를 돌리고 단어 수·머리·상태를 CPU 계산과
// 대조한다.
void RunLayeredSurfaceProbes(ProbeContext& context, rocks::graphics::Device& device) noexcept;

// LayeredOperatorProbes.rsf(연산 트리의 마디와 closure 자리)와 LayeredConversionProbes.rsf(셰이딩
// 모델 표면 → 화소 데이터)를 돌리고 미리 푼 값과 대조한다.
void RunLayeredTableProbes(ProbeContext& context, rocks::graphics::Device& device) noexcept;

// ParticleSpriteProbes.rsf(sprite 입자의 기저·UV·cutout·모서리 이동)를 돌리고 UE 정의의 double
// 기준과 대조한다.
void RunParticleSpriteProbes(ProbeContext& context, rocks::graphics::Device& device) noexcept;

// ParticleRibbonProbes.rsf(ribbon 입자의 위치·축·법선·정점 번호·UV)를 돌리고 UE 정의의 double
// 기준과 대조한다.
void RunParticleRibbonProbes(ProbeContext& context, rocks::graphics::Device& device) noexcept;
// ParticleMeshProbes.rsf(mesh 입자의 변환 — facing·고정 축·offset 공간·시뮬레이션 공간의 모든
// 조합)를 돌리고 UE 정의의 double 기준과 대조한다(Docs/Design/Renderer 53.13c절 6).
void RunParticleMeshProbes(ProbeContext& context, rocks::graphics::Device& device) noexcept;

// SuperResolutionProbes.rsf(temporal super resolution의 부호화·색 공간·표본 가중)를 돌리고 double
// 기준과 대조한다(Docs/Design/Renderer 54.2절 11항).
void RunSuperResolutionProbes(ProbeContext& context, rocks::graphics::Device& device) noexcept;

// UtilityProbes.rsf PS probe(Catmull–Rom 5 tap·정수 bilinear·texel 중심·LUT 표본)를 돌리고
// 대조한다.
void RunUtilityProbes(ProbeContext& context, rocks::graphics::Device& device) noexcept;

// A03 SL1 PS probe(LUT 좌표·SDR 부호화·색 지도·구분 색 — EngineShaderReferenceColorUtility.cpp)다.
void RunColorUtilityProbes(ProbeContext& context) noexcept;

} // namespace sandbox::engine_shaders
