#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 바뀐 콘텐츠를 저장하는 셸 서비스다(Docs/Design/RocksStrata 36장 36.3절 13·23 — UE
// FPathContextMenu::ExecuteSaveFolder·FEditorFileUtils::SaveDirtyPackages, PanelContext::saving).
// 폴더는 논리 경로("/Game/Props")이고, 그 아래 dirty 에셋 패키지(열린 에셋 편집)와 dirty 레벨(레벨
// 패키지 경로가 그 아래)이 대상이다. 읽기 전용 레벨은 대상이 아니다(주 메뉴 Save가 꺼지는 것과
// 같다).
//
// 사용 예(Asset Browser 폴더 메뉴 Save All, Advanced Copy Here 앞 저장 물음):
//   const StringView folders[] = {"/Game/Props"};
//   if (saving->HasDirtyUnder(folders)) { (void)saving->SaveUnder(folders); }
//   saving->ConfirmSaveDirty(ShellContentSaving::Continuation::CreateLambda([] { /* 계획 */ }));
//
// 수명: 셸이 패널보다 먼저 만들고 나중에 부순다(패널은 포인터를 쥐어도 된다). folders는 부르는
// 동안만 읽는다. UI 스레드 전용이다.
class ShellContentSaving {
public:
    // 저장 물음 답 뒤에 할 일이다.
    using Continuation = Delegate<void()>;

    virtual ~ShellContentSaving() noexcept = default;

    // folders 아래 저장할 dirty 패키지가 하나라도 있는지다. 목록을 얻지 못하면 Warning과 참이다
    // (눌러서 오류를 보게 한다).
    virtual bool HasDirtyUnder(Span<const StringView> folders) const noexcept = 0;
    // folders 아래 dirty 에셋 패키지를 차례로 저장한 뒤 dirty 레벨을 저장한다. 모두 저장하면
    // 참이다. 첫 실패에서 멈추고 오류 대화상자를 띄운 뒤 거짓이다(앞에서 저장한 것은 저장된 채다
    // — 에셋 저장이 실패하면 레벨은 저장하지 않는다). 저장할 것이 없으면 참이다. 그 아래 dirty
    // 레벨이 읽기 전용이면 저장하지 않고 Warning을 남긴다(결과에는 들지 않는다). 끊긴 참조 때문에
    // 저장이 거부된 에셋은 나머지와 레벨을 저장한 뒤 한 번에 묻고 거짓이다(RocksStrata 60장).
    virtual bool SaveUnder(Span<const StringView> folders) noexcept = 0;
    // assets 가운데 바뀐 에셋 패키지를 차례로 저장한다(식생 팔레트의 Save처럼 에셋을 보이는 패널의
    // 저장). 바뀌지 않았거나 열리지 않은 것은 건너뛴다. 모두 저장했거나 저장할 것이 없으면 참이다.
    // 실패와 끊긴 참조는 SaveUnder와 같다. 레벨은 대상이 아니다.
    //
    // 사용 예:
    //   const AssetId chosen[] = {asset};
    //   (void)saving->SaveAssets(chosen);
    virtual bool SaveAssets(Span<const AssetId> assets) noexcept = 0;
    // 바뀐 레벨·에셋 패키지가 있으면 저장 물음(레벨 물음 → Save Content — 나가기의 저장 물음과
    // 같다)을 거쳐 next를 부른다(Save면 저장 뒤, Don't Save면 저장하지 않고 — 바뀐 것은 메모리에
    // 남는다). 바뀐 것이 없으면 바로 부른다. 어느 물음이든 Cancel이면, 다른 저장 물음이 이미 열려
    // 있으면 (Info), 물음을 띄울 수 없으면(Error) 부르지 않는다.
    virtual void ConfirmSaveDirty(Continuation&& next) noexcept = 0;
};

} // namespace rocks::editor
