#pragma once

#include "MaterialFlatPreview.h"
#include "MaterialSettingsOpener.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks::editor {

struct AssetEditorPreviewArgs;

// 셸 서비스로 평면 미리보기의 재료를 만든다(Docs/Design/MaterialEditor 12.5c절). 셸 렌더가 없는
// 실행(시험·원격 도구)이면 CanDraw가 거짓이고 까닭을 로그로 남긴다. openSettings는 재료보다 오래
// 산다(없으면 메뉴의 Settings 줄이 없다). material은 로그에 쓴다. 오류: 할당 실패.
//
// 사용 예:
//   auto flat = MakeShellFlatServices(allocator, args.preview, openSettings, asset);
//   if (!flat) { return Result<void>::Failure(flat.Error()); }
//   (void)preview->Build(args, preferences, {.flat = Move(flat.Value())});
Result<MaterialFlatServices> MakeShellFlatServices(Allocator& allocator,
                                                   const AssetEditorPreviewArgs& preview,
                                                   const MaterialSettingsOpener* openSettings,
                                                   AssetId material) noexcept;

} // namespace rocks::editor
