#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 폴더 아래 바뀐 콘텐츠를 저장하는 셸 서비스다(Docs/Design/RocksStrata 36장 36.3절 13 — UE
// FPathContextMenu::ExecuteSaveFolder, PanelContext::saving). 폴더는 논리 경로("/Game/Props")이고,
// 그 아래 dirty 에셋 패키지(열린 에셋 편집)와 dirty 레벨(레벨 패키지 경로가 그 아래)이 대상이다.
// 읽기 전용 레벨은 대상이 아니다(주 메뉴 Save가 꺼지는 것과 같다).
//
// 사용 예(Asset Browser 폴더 메뉴 Save All):
//   const StringView folders[] = {"/Game/Props"};
//   if (saving->HasDirtyUnder(folders)) { (void)saving->SaveUnder(folders); }
//
// 수명: 셸이 패널보다 먼저 만들고 나중에 부순다(패널은 포인터를 쥐어도 된다). folders는 부르는
// 동안만 읽는다. UI 스레드 전용이다.
class ShellContentSaving {
public:
    virtual ~ShellContentSaving() noexcept = default;

    // folders 아래 저장할 dirty 패키지가 하나라도 있는지다. 목록을 얻지 못하면 Warning과 참이다
    // (눌러서 오류를 보게 한다).
    virtual bool HasDirtyUnder(Span<const StringView> folders) const noexcept = 0;
    // folders 아래 dirty 에셋 패키지를 차례로 저장한 뒤 dirty 레벨을 저장한다. 모두 저장하면
    // 참이다. 첫 실패에서 멈추고 오류 대화상자를 띄운 뒤 거짓이다(앞에서 저장한 것은 저장된 채다
    // — 에셋 저장이 실패하면 레벨은 저장하지 않는다). 저장할 것이 없으면 참이다. 그 아래 dirty
    // 레벨이 읽기 전용이면 저장하지 않고 Warning을 남긴다(결과에는 들지 않는다).
    virtual bool SaveUnder(Span<const StringView> folders) noexcept = 0;
};

} // namespace rocks::editor
