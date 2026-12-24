#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeAttributeBinding.h>
#include <Plume/PlumeRendererMaterialParameters.h>
#include <Plume/PlumeRendererSourceMode.h>

namespace rocks {

// 렌더러 속성 클래스들이 함께 쓰는 binding 이름 모으기다(Docs/Design/Plume/10-Renderers/
// 10.12-Pu6SpriteRenderer.ko.md 10.12.4절, 10.14-Pu7RibbonMeshLight.ko.md 10.14.3절). 모두
// 오류는 OutOfMemory다.

// binding 하나를 풀어 묶였으면 out 끝에 더한다.
Result<void> PlumeAddBoundAttribute(const PlumeAttributeBinding& binding,
                                    PlumeRendererSourceMode mode, StringView emitterName,
                                    Array<String>& out) noexcept;

// 원 binding의 이전 binding을 풀어 묶였으면 out 끝에 더한다(PUD198).
Result<void> PlumeAddPreviousAttribute(const PlumeAttributeBinding& source,
                                       PlumeRendererSourceMode mode, StringView emitterName,
                                       Array<String>& out) noexcept;

// 머티리얼 attribute binding 이름을 out 끝에 더한다("Emitter." 별칭은 emitterName으로 푼다 — UE
// ResolvedNiagaraVariable). 빈 이름은 건너뛴다.
Result<void> PlumeAddMaterialAttributeNames(const PlumeRendererMaterialParameters& parameters,
                                            StringView emitterName, Array<String>& out) noexcept;

// 완전한 이름 하나를 out 끝에 더한다(예: "Particles.UniqueID").
Result<void> PlumeAddAttributeName(StringView name, Array<String>& out) noexcept;

} // namespace rocks
