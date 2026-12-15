#pragma once

#include <Core/Commandlet/Commandlet.h>

// 레벨 componentData 행 명령이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.3절 열기 5 —
// 형이 바뀐 행의 복구). context는 AssetCommandContext*다(commandlet_host::Run이 건다). 사용법 오류
// 2, 실행 실패 1(진단은 표준 오류에 `<명령>: <코드>: <대상>: <설명>` 한 줄), 성공 0이다. 공통 옵션
// --project=<dir>·--wait=<초>.
//   level-data-drop <level path|AssetId> --mismatched
//       열기 대조에 실패하는 행(노드 없음·타입 다름·read hook 없음·bulk 읽기 실패·hook 실패)을 모두
//       버리고 저장한다(쓰기 잠금). 버린 행마다 표준 출력에 `<entity> '<path>'` 한 줄, 끝에
//       `level-data-drop: dropped <수> rows from <level>`. 버릴 행이 없으면 저장하지 않는다. 이
//       프로세스가 등록하지 않은 형의 객체에 붙은 행은 대조하지 못해 남기고, 그 수를 표준 오류에
//       `level-data-drop: <level>: warning UncheckedRows: <수> rows ...` 한 줄로 알린다(종료 코드는
//       그대로).
//   level-data-drop <level path|AssetId> --entity=<Guid> --path=<subPath>
//       그 행 하나를 버리고 저장한다(--path=는 빈 값이면 Actor 자신 — 생략할 수 없다).
namespace rocks::commandlet_host {

ROCKS_ASSETCOMMANDLETS_API Result<int32> RunLevelDataDropCommand(void* context,
                                                                 Span<const StringView> args,
                                                                 CommandletOutput& output) noexcept;

} // namespace rocks::commandlet_host
