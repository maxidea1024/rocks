#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Plume/PlumePortIssueKindDesc.h>
#include <Plume/PlumeRendererInfoIssueKind.h>

namespace rocks {

struct PlumePortIssue;
struct PlumePortIssueContext;

namespace detail {

#if ROCKS_WITH_EDITOR_DATA

// 렌더러 정보 포트 문제 수집이다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.3절 — PlumeRendererInfoIssues를 감싼다, 첫 해당 하나).
Result<void> CollectRendererInfoPortIssues(const PlumePortIssueContext& context,
                                           Array<PlumePortIssue>& out) noexcept;
// RendererDisabled 고침: 고른 렌더러를 켠다(UE SetIsEnabled(true)).
Result<void> FixRendererInfoDisabled(const PlumePortIssueContext& context,
                                     const PlumePortIssue& issue) noexcept;
// RendererOrphaned 고침: 포트 렌더러 참조를 비운다(UE "Clear Sprite Renderer"·"Clear Mesh
// Renderer").
Result<void> FixSpriteRendererInfoOrphaned(const PlumePortIssueContext& context,
                                           const PlumePortIssue& issue) noexcept;
Result<void> FixMeshRendererInfoOrphaned(const PlumePortIssueContext& context,
                                         const PlumePortIssue& issue) noexcept;

inline constexpr PlumePortIssueFixFunction RendererInfoDisabledFix = &FixRendererInfoDisabled;
inline constexpr PlumePortIssueFixFunction SpriteRendererInfoOrphanedFix =
    &FixSpriteRendererInfoOrphaned;
inline constexpr PlumePortIssueFixFunction MeshRendererInfoOrphanedFix =
    &FixMeshRendererInfoOrphaned;

#else

inline constexpr PlumePortIssueFixFunction RendererInfoDisabledFix = nullptr;
inline constexpr PlumePortIssueFixFunction SpriteRendererInfoOrphanedFix = nullptr;
inline constexpr PlumePortIssueFixFunction MeshRendererInfoOrphanedFix = nullptr;

#endif

constexpr uint32 RendererInfoIssueKindNumber(PlumeRendererInfoIssueKind kind) noexcept {
    return static_cast<uint32>(kind);
}

// 종류 테이블이다(9.23.3절). 글은 UE GetFeedback 글이고(NoRenderer·RendererDisabled·
// RendererOrphaned — 모두 Warning), Rocks 추가 둘(BrokenReference — 실행이 실패,
// RendererOutsideSystem — 쿠킹이 실패)은 Error다.
inline constexpr PlumePortIssueKindDesc SpriteRendererInfoIssueKinds[] = {
    {RendererInfoIssueKindNumber(PlumeRendererInfoIssueKind::NoRenderer),
     PlumePortIssueSeverity::Warning,
     {"Plume.SpriteRendererInfoPort.NoRendererSelectedWarningSummary",
      "No Sprite Renderer selected"},
     {"Plume.SpriteRendererInfoPort.NoRendererSelectedWarning",
      "A Sprite Renderer applied to an emitter in this system is expected to be selected here"},
     nullptr},
    {RendererInfoIssueKindNumber(PlumeRendererInfoIssueKind::BrokenReference),
     PlumePortIssueSeverity::Error,
     {"Plume.SpriteRendererInfoPort.BrokenReferenceErrorSummary",
      "Sprite Renderer reference is broken"},
     {"Plume.SpriteRendererInfoPort.BrokenReferenceError",
      "The selected Sprite Renderer no longer exists, so the port functions will fail"},
     nullptr},
    {RendererInfoIssueKindNumber(PlumeRendererInfoIssueKind::RendererDisabled),
     PlumePortIssueSeverity::Warning,
     {"Plume.SpriteRendererInfoPort.RendererDisabledWarningSummary", "Sprite Renderer is disabled"},
     {"Plume.SpriteRendererInfoPort.RendererDisabledWarning",
      "The selected Sprite Renderer is disabled"},
     RendererInfoDisabledFix},
    {RendererInfoIssueKindNumber(PlumeRendererInfoIssueKind::RendererOrphaned),
     PlumePortIssueSeverity::Warning,
     {"Plume.SpriteRendererInfoPort.OrphanedRendererWarningSummary",
      "Sprite Renderer is orphaned and no longer valid"},
     {"Plume.SpriteRendererInfoPort.OrphanedRendererWarning",
      "The selected Sprite Renderer is invalid"},
     SpriteRendererInfoOrphanedFix},
    {RendererInfoIssueKindNumber(PlumeRendererInfoIssueKind::RendererOutsideSystem),
     PlumePortIssueSeverity::Error,
     {"Plume.SpriteRendererInfoPort.RendererOutsideSystemErrorSummary",
      "Sprite Renderer is not in this system"},
     {"Plume.SpriteRendererInfoPort.RendererOutsideSystemError",
      "The selected Sprite Renderer does not belong to an enabled emitter of this system, so "
      "cooking will fail"},
     nullptr},
};

inline constexpr PlumePortIssueKindDesc MeshRendererInfoIssueKinds[] = {
    {RendererInfoIssueKindNumber(PlumeRendererInfoIssueKind::NoRenderer),
     PlumePortIssueSeverity::Warning,
     {"Plume.MeshRendererInfoPort.NoRendererSelectedWarningSummary", "No Mesh Renderer selected"},
     {"Plume.MeshRendererInfoPort.NoRendererSelectedWarning",
      "A Mesh Renderer applied to an emitter in this system is expected to be selected here"},
     nullptr},
    {RendererInfoIssueKindNumber(PlumeRendererInfoIssueKind::BrokenReference),
     PlumePortIssueSeverity::Error,
     {"Plume.MeshRendererInfoPort.BrokenReferenceErrorSummary",
      "Mesh Renderer reference is broken"},
     {"Plume.MeshRendererInfoPort.BrokenReferenceError",
      "The selected Mesh Renderer no longer exists, so the port functions will fail"},
     nullptr},
    {RendererInfoIssueKindNumber(PlumeRendererInfoIssueKind::RendererDisabled),
     PlumePortIssueSeverity::Warning,
     {"Plume.MeshRendererInfoPort.RendererDisabledWarningSummary", "Mesh Renderer is disabled"},
     {"Plume.MeshRendererInfoPort.RendererDisabledWarning",
      "The selected Mesh Renderer is disabled"},
     RendererInfoDisabledFix},
    {RendererInfoIssueKindNumber(PlumeRendererInfoIssueKind::RendererOrphaned),
     PlumePortIssueSeverity::Warning,
     {"Plume.MeshRendererInfoPort.OrphanedRendererWarningSummary",
      "Mesh Renderer is orphaned and no longer valid"},
     {"Plume.MeshRendererInfoPort.OrphanedRendererWarning",
      "The selected Mesh Renderer is invalid"},
     MeshRendererInfoOrphanedFix},
    {RendererInfoIssueKindNumber(PlumeRendererInfoIssueKind::RendererOutsideSystem),
     PlumePortIssueSeverity::Error,
     {"Plume.MeshRendererInfoPort.RendererOutsideSystemErrorSummary",
      "Mesh Renderer is not in this system"},
     {"Plume.MeshRendererInfoPort.RendererOutsideSystemError",
      "The selected Mesh Renderer does not belong to an enabled emitter of this system, so "
      "cooking will fail"},
     nullptr},
};

} // namespace detail

} // namespace rocks
