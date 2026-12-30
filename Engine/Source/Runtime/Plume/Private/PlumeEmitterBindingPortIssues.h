#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Plume/PlumeEmitterPropertiesIssueKind.h>
#include <Plume/PlumeParticleReadIssueKind.h>
#include <Plume/PlumePortIssueKindDesc.h>

namespace rocks {

struct PlumePortIssue;
struct PlumePortIssueContext;

namespace detail {

#if ROCKS_WITH_EDITOR_DATA

// 이미터 결합 포트(EmitterProperties·ParticleRead)의 문제 수집과 고침이다(Docs/Design/Plume/
// 09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md 9.23.3절).
Result<void> CollectEmitterPropertiesPortIssues(const PlumePortIssueContext& context,
                                                Array<PlumePortIssue>& out) noexcept;
Result<void> CollectParticleReadPortIssues(const PlumePortIssueContext& context,
                                           Array<PlumePortIssue>& out) noexcept;
// NeedsPersistentIds 고침: 원천 이미터 판의 persistentIds를 켠다(UE bRequiresPersistentIDs).
Result<void> FixParticleReadPersistentIds(const PlumePortIssueContext& context,
                                          const PlumePortIssue& issue) noexcept;

inline constexpr PlumePortIssueFixFunction ParticleReadPersistentIdsFix =
    &FixParticleReadPersistentIds;

#else

inline constexpr PlumePortIssueFixFunction ParticleReadPersistentIdsFix = nullptr;

#endif

// 종류 테이블이다(9.23.3절). 글은 UE GetFeedback 글이다. 속성 두 항목은 UE 글이 인자 둘(속성·
// 함수)이라 detail 하나("속성", "함수")에 맞춰 고쳤다.
inline constexpr PlumePortIssueKindDesc EmitterPropertiesIssueKinds[] = {
    {static_cast<uint32>(PlumeEmitterPropertiesIssueKind::SourceEmitterNotFound),
     PlumePortIssueSeverity::Warning,
     {"Plume.EmitterPropertiesPort.SourceEmitterNotFoundSummary",
      "Source emitter '{0}' could not be found"},
     {"Plume.EmitterPropertiesPort.SourceEmitterNotFound", "Source emitter was not found."},
     nullptr},
};

inline constexpr PlumePortIssueKindDesc ParticleReadIssueKinds[] = {
    {static_cast<uint32>(PlumeParticleReadIssueKind::SourceEmitterNotFound),
     PlumePortIssueSeverity::Warning,
     {"Plume.ParticleReadPort.SourceEmitterNotFoundSummary",
      "Source emitter '{0}' could not be found"},
     {"Plume.ParticleReadPort.SourceEmitterNotFound", "Source emitter was not found."},
     nullptr},
    {static_cast<uint32>(PlumeParticleReadIssueKind::AttributeTypeMismatch),
     PlumePortIssueSeverity::Info,
     {"Plume.ParticleReadPort.SourceEmitterTypeMismatchErrorSummary",
      "Source Emitter has the attribute, but its type isn't compatible with the function, and "
      "will not succeed (attribute, function: {0})."},
     {"Plume.ParticleReadPort.SourceEmitterTypeMismatchError",
      "Source Emitter has the attribute, but its type isn't compatible with the function, and "
      "will not succeed (attribute, function: {0})."},
     nullptr},
    {static_cast<uint32>(PlumeParticleReadIssueKind::AttributeMissing),
     PlumePortIssueSeverity::Info,
     {"Plume.ParticleReadPort.SourceEmitterNameMismatchErrorSummary",
      "Source Emitter does not have the attribute referenced by the function, and will not "
      "succeed (attribute, function: {0})."},
     {"Plume.ParticleReadPort.SourceEmitterNameMismatchError",
      "Source Emitter does not have the attribute referenced by the function, and will not "
      "succeed (attribute, function: {0})."},
     nullptr},
    {static_cast<uint32>(PlumeParticleReadIssueKind::NeedsPersistentIds),
     PlumePortIssueSeverity::Error,
     {"Plume.ParticleReadPort.SourceEmitterNeedsPersistenIDErrorSummary",
      "Source emitter needs persistent id's set."},
     {"Plume.ParticleReadPort.SourceEmitterNeedsPersistenIDError",
      "Source Emitter Needs PersistentIDs set."},
     ParticleReadPersistentIdsFix},
};

} // namespace detail

} // namespace rocks
