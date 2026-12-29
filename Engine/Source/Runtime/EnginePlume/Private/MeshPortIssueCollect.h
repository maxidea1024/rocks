#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Plume/PlumePortIssueFunction.h>
#include <Plume/PlumePortIssueKindDesc.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EnginePlume/SkeletalMeshPortIssueKind.h>
#include <EnginePlume/StaticMeshPortIssueKind.h>

namespace rocks {

struct PlumePortIssue;
struct PlumePortIssueContext;

namespace detail {

// 메시 포트의 문제 수집과 고침이다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.3절). StaticMesh는 StaticMeshPortIssues를,
// SkeletalMesh는 SkeletalMeshPortIssues를 메시 없이 감싼다(설정 항목만 — 메시 내용 항목은 PU16
// 미리보기가 메시와 함께 부른다, PUD413).
Result<void> CollectStaticMeshPortIssues(const PlumePortIssueContext& context,
                                         Array<PlumePortIssue>& out) noexcept;
Result<void> CollectSkeletalMeshPortIssues(const PlumePortIssueContext& context,
                                           Array<PlumePortIssue>& out) noexcept;
// DefaultMeshUnused 고침: defaultMesh를 비운다(UE "Clear Default Mesh").
Result<void> FixStaticMeshDefaultMeshUnused(const PlumePortIssueContext& context,
                                            const PlumePortIssue& issue) noexcept;
Result<void> FixSkeletalMeshDefaultMeshUnused(const PlumePortIssueContext& context,
                                              const PlumePortIssue& issue) noexcept;

// 종류 테이블이다(9.20.10·9.21.9절 — UE 글, SamplingRegionsUnusable은 Rocks 추가 글).
inline constexpr PlumePortIssueKindDesc StaticMeshIssueKinds[] = {
    {static_cast<uint32>(StaticMeshPortIssueKind::NoMesh),
     PlumePortIssueSeverity::Warning,
     {"Plume.StaticMeshPort.NoMeshAssignedErrorSummary", "No mesh assigned warning"},
     {"Plume.StaticMeshPort.NoMeshAssignedError",
      "This Data Interface should be assigned a static mesh to operate correctly."},
     nullptr},
    {static_cast<uint32>(StaticMeshPortIssueKind::DefaultMeshUnused),
     PlumePortIssueSeverity::Warning,
     {"Plume.StaticMeshPort.DefaultSourceAndDefaultMeshSummary",
      "Potentially unused Default Mesh set!"},
     {"Plume.StaticMeshPort.DefaultSourceAndDefaultMesh",
      "Default Mesh is set but Source Mode is set to Default.  Verify you have not left it set "
      "incorrectly to avoid unused meshes being referenced."},
     &FixStaticMeshDefaultMeshUnused},
};

inline constexpr PlumePortIssueKindDesc SkeletalMeshIssueKinds[] = {
    {static_cast<uint32>(SkeletalMeshPortIssueKind::ClothingSampling),
     PlumePortIssueSeverity::Info,
     {"Plume.SkeletalMeshPort.UsingClothSummary",
      "Active clothing assets found.  Results may be incorrect."},
     {"Plume.SkeletalMeshPort.UsingClothNeedsProjectSetting",
      "Sampling from clothing regions on mesh '{0} will be incorrect.  Please enable reading from "
      "deformed geometry is disabled in project settings."},
     nullptr},
    {static_cast<uint32>(SkeletalMeshPortIssueKind::MissingSamplingRegions),
     PlumePortIssueSeverity::Warning,
     {"Plume.SkeletalMeshPort.MissingSamplingRegionsSummary", "Invalid Sampling Regions"},
     {"Plume.SkeletalMeshPort.MissingSamplingRegions",
      "The following regions were not found '{0}'"},
     nullptr},
    {static_cast<uint32>(SkeletalMeshPortIssueKind::SamplingRegionsUnusable),
     PlumePortIssueSeverity::Warning,
     {"Plume.SkeletalMeshPort.UnusableSamplingRegionsSummary", "Unusable Sampling Regions"},
     {"Plume.SkeletalMeshPort.UnusableSamplingRegions",
      "Sampling regions {0} cannot be used together: they use different LODs or select no "
      "triangles."},
     nullptr},
    {static_cast<uint32>(SkeletalMeshPortIssueKind::NoMesh),
     PlumePortIssueSeverity::Warning,
     {"Plume.SkeletalMeshPort.NoMeshAssignedErrorSummary", "No mesh assigned warning"},
     {"Plume.SkeletalMeshPort.NoMeshAssignedError",
      "This Data Interface should be assigned a skeletal mesh to operate correctly."},
     nullptr},
    {static_cast<uint32>(SkeletalMeshPortIssueKind::DefaultMeshUnused),
     PlumePortIssueSeverity::Warning,
     {"Plume.SkeletalMeshPort.DefaultSourceAndDefaultMeshSummary",
      "Potentially unused Default Mesh set!"},
     {"Plume.SkeletalMeshPort.DefaultSourceAndDefaultMesh",
      "Default Mesh is set but Source Mode is set to Default.  Verify you have not left it set "
      "incorrectly to avoid unused meshes being referenced."},
     &FixSkeletalMeshDefaultMeshUnused},
    {static_cast<uint32>(SkeletalMeshPortIssueKind::FilteredBonesLodOut),
     PlumePortIssueSeverity::Warning,
     {"Plume.SkeletalMeshPort.BonesLODOutErrorSummary",
      "Filtered bones may not animate in all LODs."},
     {"Plume.SkeletalMeshPort.BonesLODOutError",
      "Filtered Bones may not animate in all LODs, this can lead to incorrect results when "
      "animating at those LOD levels.\n{0}"},
     nullptr},
};

} // namespace detail

} // namespace rocks

#endif
