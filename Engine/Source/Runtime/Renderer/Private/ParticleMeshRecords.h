#pragma once

#include "ParticleRecordWriter.h"

#include <Base/Types.h>
#include <Core/Math/Matrix4.h>
#include <RenderData/RenderMeshParticleBatch.h>

namespace rocks::render {

class RenderMaterialTable;
class RenderMeshTable;

} // namespace rocks::render

// mesh 묶음의 검사와 레코드 쓰기다(Docs/Design/Renderer 53.13c절 FU13c). 배치는
// Shared/ParticleMeshRecordLayout.h다.
namespace rocks::render::particle_records {

// 계약을 어긴 까닭이다(옳으면 nullptr). 값 배열 범위는 MeshAttributesFit이 따로 본다.
// materialOverrides는 RenderParticleFrame::materialOverrides의 수다.
const char* MeshViolation(const RenderParticleBatch& batch, const RenderMeshTable& meshes,
                          const RenderMaterialTable& materials, usize materialOverrides) noexcept;

// 모든 속성이 값 배열 안에 있는가다.
bool MeshAttributesFit(const RenderParticleBatch& batch, usize floatCount,
                       usize halfCount) noexcept;

// record(uint32 ParticleMeshRecordUint4Count × 4개)에 레코드를 쓴다. localToWorld는 물체의 현재
// 행렬이다.
void WriteMeshRecord(const RenderParticleBatch& batch, const ValueStarts& starts,
                     const Mat4d& localToWorld, uint32* record) noexcept;

} // namespace rocks::render::particle_records
