#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

class AssetKindRegistry;
class EditorAssetSession;
class EditorNotifications;

// 에셋을 열 편집기가 없는 까닭이다(Docs/Design/TextureGraph 10.6절). Asset Browser와 Reference
// Viewer가 알림과 꺼진 Edit 항목의 툴팁에 같이 쓴다. path는 에셋의 논리 경로다.
//
// - 꺼지거나 없는 플러그인의 타입: 플러그인과 할 일(MissingPluginText).
// - 편집을 받지 않는 종류: UE CanOpenEditorForAsset의 문구.
// - 그 밖의 모르는 타입: 편집기가 없다는 것만. UE에는 이 경우가 없다(속성 편집기를 연다).
//
// 사용 예:
//   if (!kinds.CanOpen(type)) {
//       NotifyAssetEditorMissing(allocator, notifications,
//                                AssetEditorMissingText(session, &kinds, type, path), path);
//   }
Text AssetEditorMissingText(EditorAssetSession& session, const AssetKindRegistry* kinds,
                            TypeId type, StringView path) noexcept;

// reason을 실패 알림으로 보인다(UE OpenEditorForAsset). notifications가 null이면 로그에 남긴다.
void NotifyAssetEditorMissing(Allocator& allocator, EditorNotifications* notifications,
                              Text&& reason, StringView path) noexcept;

} // namespace rocks::editor
