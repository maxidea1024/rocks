#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Result.h>

// UiDemo 갤러리의 글꼴 견본 에셋을 쓰는 명령이다(Docs/Design/Font 14.7절). context는
// commandlet_host::AssetCommandContext*다. 사용법 오류 2, 실행 실패 1(진단은 표준 오류에
// `ui-gallery-content: <코드>: <대상>: <설명>` 한 줄), 성공 0이다.
//   ui-gallery-content [--project=<dir>] [--replace] [--wait=<초>]
//       저장소의 시험 글꼴 파일 셋을 고정 id의 FontFace로 임포트하고(원본은 엔진 원본 루트로
//       기록한다), 그것을 조합한 Font(ui::GalleryFontPath)를 만들어 저장한다. 성공하면 쓴 순서대로
//       에셋마다 `<경로> <AssetId>` 한 줄이다. 경로 검사, --replace, 되돌리기는
//       RunSampleContentCommand와 같다. 임포트는 문맥의 `font_face` 임포터를 쓴다.
//
// 사용 예(형식을 바꿔 에셋을 다시 만들 때):
//   RocksCommandlet ui-gallery-content --project=Programs/UiDemo/GalleryContent --replace
namespace rocks::commandlet_host {

inline constexpr StringView UiGalleryContentCommandName = "ui-gallery-content";

ROCKS_UISAMPLECONTENT_API Result<int32>
RunUiGalleryContentCommand(void* context, Span<const StringView> args,
                           CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
