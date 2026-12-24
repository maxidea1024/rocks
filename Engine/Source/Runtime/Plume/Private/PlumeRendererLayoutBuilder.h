#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeAttributeBinding.h>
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
// 지운다. 오류: OutOfMemory.
Result<void> PlumeLayoutPlace(const PlumeAttributeBinding& binding, PlumeRendererSourceMode mode,
                              StringView emitterName, const PlumeDataSetLayout& particles,
                              const PlumeLayoutTypes& allowed, PlumeLayoutPlacement& out) noexcept;

// 완전한 입자 이름 name을 particles에서 allowed 타입 열로 찾는다(binding 없는 고정 이름 —
// Particles.UniqueID). 결과는 NotFound·WrongType·Placed다. 오류: OutOfMemory.
Result<void> PlumeLayoutPlaceName(StringView name, const PlumeDataSetLayout& particles,
                                  const PlumeLayoutTypes& allowed,
                                  PlumeLayoutPlacement& out) noexcept;

} // namespace rocks
