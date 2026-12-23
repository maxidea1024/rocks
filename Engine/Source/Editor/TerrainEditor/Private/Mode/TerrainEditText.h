#pragma once

#include "../Tools/TerrainToolKind.h"
#include "../Tools/TerrainToolMode.h"
#include "TerrainEditBlock.h"
#include "TerrainNewNotice.h"

#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/World/TerrainResizeRefusal.h>
#include <TerrainTools/World/TerrainTargetLayerRefusal.h>

namespace rocks {

// 지형 편집 모드가 화면에 보이는 글이다(Docs/Design/Terrain 7.9.4절). 패널과 메시지 창이 함께 쓴다.

// 도구를 쓸 수 없는 까닭이다. None이면 빈 글이다.
Text TerrainEditBlockText(TerrainEditBlock block) noexcept;

// 새 지형을 만들지 못한 까닭이다. None이면 빈 글이다.
Text TerrainNewNoticeText(TerrainNewNotice notice) noexcept;

// 지형의 component 크기를 바꿀 수 없는 까닭이다(8.9.8절). None이거나, 바꾼 값이 없을 뿐인
// SameSize면 빈 글이다.
Text TerrainResizeRefusalText(TerrainResizeRefusal refusal) noexcept;
// 바꾸다 실패했다는 글이다.
Text TerrainResizeFailedText() noexcept;

// 화면에 보일 파일 이름이다. 이름이 없으면 path 전체다.
StringView TerrainFileDisplayName(StringView path) noexcept;

// 높이 파일의 알림이다(8.9.8절). file은 폴더를 뺀 파일 이름이다.
Text TerrainExportingText(StringView file) noexcept;
Text TerrainExportedText(StringView file) noexcept;
Text TerrainExportFailedText() noexcept;
// 내보낼 파일의 확장자가 쓸 수 있는 형식이 아니다.
Text TerrainExportFormatText() noexcept;
Text TerrainImportedText(StringView file) noexcept;
// 파일의 값이 지형의 값과 모두 같다.
Text TerrainImportUnchangedText() noexcept;
Text TerrainImportFailedText() noexcept;
// 높이는 들어갔지만 edit layer를 합치지 못해 화면이 아직 옛 모양이다.
Text TerrainImportNotMergedText() noexcept;
// 높이 파일을 읽는 중이다.
Text TerrainReadingText() noexcept;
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

// 도구의 이름과 한 줄 설명이다(UE 도구 막대의 이름과 툴팁).
Text TerrainToolName(TerrainToolKind kind) noexcept;
Text TerrainToolDescription(TerrainToolKind kind) noexcept;

// 탭의 이름과 한 줄 설명이다.
Text TerrainToolModeName(TerrainToolMode mode) noexcept;
Text TerrainToolModeDescription(TerrainToolMode mode) noexcept;

} // namespace rocks
