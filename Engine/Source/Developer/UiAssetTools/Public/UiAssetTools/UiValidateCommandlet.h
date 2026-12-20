#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Result.h>

// WidgetAsset 검증 명령이다(Docs/Design/UiToolkit/51-Ut5Completion/51.09-Ug5Design.ko.md "검증
// 명령"). context는 commandlet_host::AssetCommandContext*다. 사용법 오류 2, 실패한 에셋이 있으면 1,
// 없으면 0이다.
//   validate --ui [--project=<dir>] [--wait=<초>] [<경로>...]
//       프로젝트를 읽기로 연다(쓰기 잠금 없음). 경로가 없으면 색인의 모든 WidgetAsset(파생 형식
//       포함), 있으면 그 패키지들을 WidgetAsset::Compile로 검사한다(이벤트 카탈로그 없이 — 이벤트
//       결합이 있는 에셋은 건너뛰었다는 줄을 쓴다). Compile은 EditorPackageWidgetAssetSource로 만든
//       WidgetTemplateLibrary가 하므로 목록 엔트리 에셋도 풀어 검사한다(RUI1020·RUI1021 — 53.7.3절,
//       엔트리의 이벤트 결합 때문에 엔트리를 못 만들면 그 화면도 건너뛴다). 실패마다 표준 오류에
//       `validate: RUI<코드>: <경로>: <이름>[: slot <이름>][: widget <guid>][: field
//       <guid>]`(RUI1020·RUI1021이면 뒤에 `: error <ErrorCode>[: entry RUI<코드> <이름>]`, 코드가
//       없는 실패는 `validate: <ErrorCode>: <경로>: the widget asset does not compile`) 한 줄, 끝에
//       표준 출력으로 `validate: <n> widget assets, <m> failed[, <k> skipped]` 한 줄이다.
//
// 사용 예:
//   RocksCommandlet validate --ui --project=Programs/Sandbox/TestContent
namespace rocks::commandlet_host {

ROCKS_UIASSETTOOLS_API Result<int32>
RunUiValidateCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
