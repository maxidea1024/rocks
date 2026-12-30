#pragma once

#include "../Import/TerrainExportProblem.h"
#include "../Tools/TerrainToolKind.h"
#include "../Tools/TerrainToolMode.h"
#include "TerrainEditBlock.h"

#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/Spline/TerrainSplineLayerIssueKind.h>
#include <TerrainTools/Spline/TerrainSplineMeshIssueKind.h>
#include <TerrainTools/World/TerrainResizeRefusal.h>
#include <TerrainTools/World/TerrainTargetLayerRefusal.h>

namespace rocks {

// 지형 편집 모드가 화면에 보이는 글이다(Docs/Design/Terrain 7.9.4절). 패널과 메시지 창이 함께 쓴다.

// 도구를 쓸 수 없는 까닭이다. None이면 빈 글이다.
Text TerrainEditBlockText(TerrainEditBlock block) noexcept;

// 읽는 동안 높이 파일의 크기가 달라져 새 지형의 크기를 다시 골랐다.
Text TerrainNewSizeChangedText() noexcept;
// 새 지형을 만들지 못했다.
Text TerrainNewFailedText() noexcept;
// 새 지형의 칠 layer에 파일만 있고 layer info가 없다(UE).
Text TerrainNewLayerFileNoInfoText() noexcept;

// 지형의 component 크기를 바꿀 수 없는 까닭이다(8.9.8절). None이거나, 바꾼 값이 없을 뿐인
// SameSize면 빈 글이다.
Text TerrainResizeRefusalText(TerrainResizeRefusal refusal) noexcept;
// 바꾸다 실패했다는 글이다.
Text TerrainResizeFailedText() noexcept;
// 월드 스트리밍을 켠 레벨의 지형에 region이 없을 때의 글이다.
Text TerrainNoRegionsText() noexcept;

// 지형에 spline layer가 없어 spline이 지형을 바꾸지 않는다(8.12.6절).
Text TerrainSplinesNoLayerText() noexcept;
// 마지막 spline 갱신이 실패했다.
Text TerrainSplinesFailedText() noexcept;
// spline이 칠 layer 하나를 제대로 칠하지 못한 까닭이다. layer는 그 이름이다.
Text TerrainSplineIssueText(TerrainSplineLayerIssueKind kind, StringView layer) noexcept;
// 마지막 spline 메시 갱신이 실패했다(8.13.6절).
Text TerrainSplineMeshesFailedText() noexcept;
// spline이 메시를 제대로 놓지 못한 까닭이다.
Text TerrainSplineMeshIssueText(TerrainSplineMeshIssueKind kind) noexcept;

// 화면에 보일 파일 이름이다. 이름이 없으면 path 전체다.
StringView TerrainFileDisplayName(StringView path) noexcept;

// 높이와 weight 파일의 알림이다(8.9.8절, 8.10.6절). file은 폴더를 뺀 첫 파일 이름이고, count가 둘
// 이상이면 이름 대신 수를 보인다.
Text TerrainExportingText(StringView file, usize count = 1) noexcept;
Text TerrainExportedText(StringView file, usize count = 1) noexcept;
Text TerrainExportFailedText() noexcept;
// 다 썼지만 앞서 더 크게 나눠 쓴 타일이 폴더에 남아 있다. file은 그 첫 이름이다.
Text TerrainExportLeftoverText(StringView file) noexcept;
// 고른 파일들을 쓸 수 없는 까닭이다. None이면 빈 글이다.
Text TerrainExportProblemText(TerrainExportProblem problem) noexcept;
// 복사본을 내보낼 파일을 묻는 동안 복사본이 바뀌었다.
Text TerrainRegionExportChangedText() noexcept;
Text TerrainImportedText(StringView file, usize count = 1) noexcept;
// count개 파일의 값이 지형의 값과 모두 같다.
Text TerrainImportUnchangedText(usize count = 1) noexcept;
Text TerrainImportFailedText() noexcept;
// 값은 들어갔지만 edit layer를 합치지 못해 화면이 아직 옛 모양이다.
Text TerrainImportNotMergedText() noexcept;
// 파일을 읽는 중이다.
Text TerrainReadingText() noexcept;
// 체크한 것 가운데 파일을 정하지 않은 것이 있다.
Text TerrainTransferMissingFileText() noexcept;
// Import를 누른 뒤 파일을 읽는 동안 고른 파일이나 칠 layer가 달라졌다.
Text TerrainImportChangedText() noexcept;
// 파일의 크기가 함께 가져올 다른 파일(other)과 다르다.
Text TerrainImportMismatchText(const TerrainFileSize& file, const TerrainFileSize& other) noexcept;
// 상자로 가져올 칠 layer를 체크했는데 높이나 그 layer의 파일을 정하지 않았다.
Text TerrainRegionMissingFileText() noexcept;
// 여러 파일 가운데 file의 까닭이다.
Text TerrainFileReasonText(StringView file, Text&& reason) noexcept;
// 칠 layer에 layer info가 없어 파일을 쓸 수 없다(UE).
Text TerrainLayerFileNoInfoText() noexcept;
// 파일이 놓인 자리에 component가 없다.
Text TerrainImportOutsideText() noexcept;
// 읽은 뒤에 파일의 크기가 바뀌었다.
Text TerrainImportSizeChangedText() noexcept;
// 파일과 지형의 크기가 다른데 계속할지 묻는 글이다(UE).
Text TerrainImportSizeQuestion(const TerrainFileSize& file,
                               const TerrainFileSize& terrain) noexcept;

// 칠 layer의 이름이나 layer info를 거부한 까닭이다(8.10.4절). None이면 빈 글이다.
Text TerrainTargetLayerRefusalText(TerrainTargetLayerRefusal refusal) noexcept;
// 칠 layer 목록을 바꾸지 못했다.
Text TerrainLayerFailedText() noexcept;
// layer info를 만들지 못했다.
Text TerrainLayerInfoFailedText() noexcept;
// 고른 layer info의 이름이 layer의 이름과 다르다(UE).
Text TerrainLayerInfoMismatchText() noexcept;
// 머티리얼에 목록에 없는 칠 layer가 없다.
Text TerrainNoMaterialLayersText() noexcept;
// 자동으로 채울 layer info가 folder에 없다.
Text TerrainAutoFillNothingText(StringView folder) noexcept;
// 자동으로 채울 layer가 없다. 모두 layer info가 있다.
Text TerrainAutoFillAssignedText() noexcept;
// 다른 편집이 끝나지 않아 칠 layer 목록을 바꿀 수 없다.
Text TerrainLayerBusyText() noexcept;
// 자동으로 채우다가 일부 layer를 채우지 못했다.
Text TerrainAutoFillPartialText() noexcept;

// count개의 패치가 edit layer에 붙지 않았다(15.11절).
Text TerrainUnassignedPatchesText(usize count) noexcept;
// 붙이려고 했지만 count개가 붙지 않았다.
Text TerrainUnfixedPatchesText(usize count) noexcept;
// 붙지 않은 패치를 붙이는 단추의 글과 툴팁이다.
Text TerrainFixPatchesText() noexcept;
Text TerrainFixPatchesToolTip() noexcept;

// 도구의 이름과 한 줄 설명이다(UE 도구 막대의 이름과 툴팁).
Text TerrainToolName(TerrainToolKind kind) noexcept;
Text TerrainToolDescription(TerrainToolKind kind) noexcept;

// 탭의 이름과 한 줄 설명이다.
Text TerrainToolModeName(TerrainToolMode mode) noexcept;
Text TerrainToolModeDescription(TerrainToolMode mode) noexcept;

} // namespace rocks
