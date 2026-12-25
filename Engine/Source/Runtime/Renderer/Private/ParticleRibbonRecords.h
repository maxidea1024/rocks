#pragma once

#include "ParticleRecordWriter.h"

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderRibbonBatch.h>

// ribbon 묶음의 검사와 레코드·표 쓰기다(Docs/Design/Renderer 53.13b절 FU13b). 배치는
// Shared/ParticleRibbonRecordLayout.h다.
namespace rocks::render::particle_records {

// 계약을 어긴 까닭이다(옳으면 nullptr). 값 배열 범위는 RibbonAttributesFit이 따로 본다.
const char* RibbonViolation(const RenderParticleBatch& batch) noexcept;

// 모든 속성이 값 배열 안에 있는가다.
bool RibbonAttributesFit(const RenderParticleBatch& batch, usize floatCount,
                         usize halfCount) noexcept;

// 묶음의 표(순서·접선·리본·단면)가 차지하는 dword 수다.
usize RibbonTableWords(const RenderRibbonBatch& ribbon) noexcept;

// 구간 수(그리는 나눔은 이 수 × 나눔 수)다.
uint32 RibbonSegmentCount(const RenderRibbonBatch& ribbon) noexcept;

// words의 recordElement에 레코드를, tableStart(dword)부터 표를 쓴다.
void WriteRibbon(const RenderParticleBatch& batch, const ValueStarts& starts, uint32* words,
                 uint32 recordElement, uint32 tableStart) noexcept;

// 카메라에서 본 순서가 되도록 그 리본의 구간을 거꾸로 놓는가다(UE
// FRibbonMultiRibbonInfo::UseInvertOrder).
bool RibbonInvertsOrder(const RenderRibbonInfo& info, RenderRibbonDrawDirection direction,
                        const Vec3d& viewOrigin) noexcept;

// 구간 목록이다: 나눔 수, 그 뒤 구간 시작 순 번호 RibbonSegmentCount개. invert면 리본마다 순서를
// 정한다.
void WriteRibbonSegments(const RenderRibbonBatch& ribbon, uint32 subSegments, bool invert,
                         const Vec3d& viewOrigin, uint32* out) noexcept;

} // namespace rocks::render::particle_records
