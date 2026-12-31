#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Result.h>

// 엔진 기본 글꼴 에셋을 쓰는 명령이다(Docs/Design/Font 15.3절). context는
// commandlet_host::AssetCommandContext*다. 사용법 오류 2, 실행 실패 1(진단은 표준 오류에
// `engine-font-content: <코드>: <대상>: <설명>` 한 줄), 성공 0이다.
//   engine-font-content [--replace] [--wait=<초>]
//       저장소의 글꼴 파일을 고정 id의 FontFace로 임포트하고, 그것을 조합한 Font(EngineFontPath)와
//       ICU 자료 에셋(TextLibraryDataPath)을 엔진 콘텐츠에 쓴다. 프로젝트는 필요 없고 엔진의 쓰기
//       잠금을 잡는다. 성공하면 쓴 순서대로 에셋마다 `<경로> <AssetId>` 한 줄이다. 경로 검사,
//       --replace, 되돌리기는 RunSampleContentCommand와 같다. 임포트는 문맥의 `font_face` 임포터를
//       쓴다.
//
// 사용 예(글꼴이나 ICU 자료를 새 판으로 바꾼 뒤):
//   RocksCommandlet engine-font-content --replace
namespace rocks::commandlet_host {

inline constexpr StringView EngineFontContentCommandName = "engine-font-content";

ROCKS_UISAMPLECONTENT_API Result<int32>
RunEngineFontContentCommand(void* context, Span<const StringView> args,
                            CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
