#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 녹음 대본 명령 둘이다(Docs/Design/AudioSystem 3.59.5절, UE UExportDialogueScriptCommandlet·
// UImportLocalizedDialogueCommandlet). DialogueLine의 글자를 성우에게 줄 CSV로 내보내고, 녹음한
// 파일을 SoundClip으로 들여 대사 줄에 잇는다. context는 commandlet_host::AssetCommandContext*다.
// 사용법 오류 2, 실패가 하나라도 있으면 1, 없으면 0이다.
//
//   dialogue-script-export --culture=<tag> --out=<file.csv> [--under=<논리 폴더>]
//                          [--project=<dir>] [--wait=<초>]
//       그 언어의 대본 하나를 쓴다. 말하는 이와 글자가 같은 문맥은 한 줄이다. `recording` 열이
//       녹음 파일 이름(확장자 없음)이고 끝 12자리 코드가 녹음 단위를 가린다. 줄이나 목소리를
//       하나라도 열지 못하면 파일을 쓰지 않는다. 잠금을 잡지 않는다.
//   dialogue-script-import --culture=<tag> --audio=<folder> [--under=<논리 폴더>]
//                          [--clip-folder=<논리 폴더>] [--project=<dir>] [--wait=<초>]
//       폴더의 녹음 파일을 이름 끝 코드로 짝지어 들인다. 원문 언어(en)는 clip을 만들어 줄에 잇고,
//       다른 언어는 그 clip의 언어별 판(/Game/Localized/<언어>/…)을 만든다. 내용이 바뀐 파일만
//       다시 들인다.
//
// 사용 예:
//   RocksCommandlet dialogue-script-export --culture=ko --out=Script_ko.csv --project=MyGame
//   RocksCommandlet dialogue-script-import --culture=ko --audio=Recordings/ko --project=MyGame
namespace rocks::commandlet_host {

inline constexpr StringView DialogueScriptExportName = "dialogue-script-export";
inline constexpr StringView DialogueScriptImportName = "dialogue-script-import";

ROCKS_DIALOGUETOOLS_API Result<int32>
RunDialogueScriptExportCommand(void* context, Span<const StringView> args,
                               CommandletOutput& output) noexcept;

ROCKS_DIALOGUETOOLS_API Result<int32>
RunDialogueScriptImportCommand(void* context, Span<const StringView> args,
                               CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
