#pragma once

#include <Core/Result.h>
#include <Core/Containers/Span.h>
#include <MaterialRuntime/MaterialConstantInputs.h>
#include <MaterialRuntime/MaterialConstantWorkspace.h>
#include <MaterialRuntime/MaterialRenderState.h>
#include <MaterialSchema/MaterialArtifact.h>

// 머티리얼 런타임 계산이다(Docs/Design/MaterialSystem 9.4절 MS4a). 렌더 lane이 쿠킹 artifact에서
// 렌더 상태·상수 블록 float·텍스처 slot 대상을 만든다. 장치·상수 블록 할당·업로드는 렌더러 몫이다.
//
// 사용 예(렌더 lane — 파라미터 version이 바뀐 때):
//   MaterialRenderState state;
//   if (!MakeMaterialRenderState(artifact, state)) { /* CorruptData — 기본 머티리얼 */ }
//   Array<float> floats(allocator);   // state.floatVectors * 4
//   EvaluateMaterialConstants(artifact, {material.parameters.View(), extents, profileRows, 0},
//                             workspace, floats);
namespace rocks::material {

// artifact의 렌더 상태다. 오류: traits 손상 CorruptData.
ROCKS_MATERIALRUNTIME_API Result<void> MakeMaterialRenderState(const MaterialArtifact& artifact,
                                                               MaterialRenderState& out) noexcept;

// 상수 프로그램을 실행해 out(float4 floatVectors개 = floatVectors × 4 float, 상수 블록 byte
// 그대로)을 채운다(UE preshader 연산 의미 — 9.4절 MS4a). out에서 slot이 덮지 않는 칸은 0이다. 오류:
// out 크기가 floatVectors × 4가 아니거나 텍스처 크기 수가 slot 수와 다르거나 SubsurfaceProfile
// 번호가 inputs.subsurfaceProfileRows 밖이면 InvalidArgument, 명령·slot·표 번호 위반 CorruptData,
// workspace 할당 실패(실패하면 out 내용은 정해지지 않는다). 같은 입력이면 같은 byte다.
ROCKS_MATERIALRUNTIME_API Result<void>
EvaluateMaterialConstants(const MaterialArtifact& artifact, const MaterialConstantInputs& inputs,
                          MaterialConstantWorkspace& workspace, Span<float> out) noexcept;

// 텍스처 slot이 가리키는 Material::referencedTextures 번호다. 파라미터 slot이면 그 파라미터의 기본
// 텍스처(MaterialParameterInfo::texture — 인스턴스 override는 MS6), 아니면 slot의 texture다.
// slot이 범위 밖이거나 대상이 없으면 NoMaterialReference(렌더러는 Error 로그와 기본 텍스처).
ROCKS_MATERIALRUNTIME_API uint32
MaterialTextureReference(const MaterialArtifact& artifact,
                         Span<const MaterialParameterInfo> parameters, usize slot) noexcept;

} // namespace rocks::material
