#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeAttributeBinding.h>
#include <Plume/PlumeRendererParameterBinding.h>
#include <Plume/PlumeRendererSourceMode.h>

#include "PlumeLayoutPlacement.h"
#include "PlumeLayoutTypes.h"

namespace rocks {

class PlumeDataSetLayout;

// 렌더러 layout들이 함께 쓰는 열 찾기다(Docs/Design/Plume/10-Renderers/
// 10.14-Pu7RibbonMeshLight.ko.md 10.14.5절 — Sprite·Ribbon·Mesh·Light). 경고 문구는 렌더러마다
// 다르므로 부르는 쪽이 낸다.
//
// binding을 mode·emitterName으로 풀어 particles에서 allowed 타입 열을 찾는다. 다시 쓰면 앞 결과를
// 지운다. 입자가 아닌 이름(Parameter)이면 type은 binding 타입 이름을 등록표에서 찾은 것이다(없으면
// 빈 타입). 오류: OutOfMemory, 엔진 타입 등록 오류(PlumeTypeRegistry::Find).
Result<void> PlumeLayoutPlace(const PlumeAttributeBinding& binding, PlumeRendererSourceMode mode,
                              StringView emitterName, const PlumeDataSetLayout& particles,
                              const PlumeLayoutTypes& allowed, PlumeLayoutPlacement& out) noexcept;

// 완전한 입자 이름 name을 particles에서 allowed 타입 열로 찾는다(binding 없는 고정 이름 —
// Particles.UniqueID). 결과는 NotFound·WrongType·Placed다. 오류: OutOfMemory.
Result<void> PlumeLayoutPlaceName(StringView name, const PlumeDataSetLayout& particles,
                                  const PlumeLayoutTypes& allowed,
                                  PlumeLayoutPlacement& out) noexcept;

// placement(Parameter)의 이름·타입을 slot 매개변수 원소로 out 끝에 옮긴다. 오류: OutOfMemory.
Result<void> PlumeLayoutPushParameter(PlumeLayoutPlacement& placement, uint32 slot,
                                      Array<PlumeRendererParameterBinding>& out) noexcept;

// 매개변수 원소를 비운다(slot 0·빈 이름·빈 타입 — layout Reset의 enabled binding).
void PlumeLayoutClearParameter(PlumeRendererParameterBinding& out) noexcept;

// 렌더러 enabled binding을 푼다(Docs/Design/Plume/10-Renderers/10.16-Pu7cLightGather.ko.md
// 10.16.5절). 입자가 아닌 이름이면 out에 이름·타입을 두고(slot 0), 묶이지 않았거나 입자 이름이면
// out 이름을 비운다(입자 binding은 렌더러 단위 판정이 아니라 무시 — 10.12.5절). 오류:
// PlumeLayoutPlace와 같다.
Result<void> PlumeLayoutPlaceEnabled(const PlumeAttributeBinding& binding,
                                     PlumeRendererSourceMode mode, StringView emitterName,
                                     const PlumeDataSetLayout& particles,
                                     PlumeLayoutPlacement& placement,
                                     PlumeRendererParameterBinding& out) noexcept;

} // namespace rocks
