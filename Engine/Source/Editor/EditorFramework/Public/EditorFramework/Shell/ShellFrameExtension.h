#pragma once

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 기능 모듈이 셸 프레임마다 할 일이다(Docs/Design/AudioSystem 3.60.5절 — UE FTickableEditorObject).
// 셸이 붙어 있는 동안(Attach부터 Detach까지)만 부른다. 셸이 끝난 뒤에는 부르지 않는다.
//
// - owner: 등록한 쪽 이름이다(등록을 놓을 때까지 산다 — 모듈 상수).
// - update: 셸 프레임 갱신에서 Tryout 뒤에 부른다.
// - needsFrames: 참이면 셸이 유휴 대기를 줄여 다음 프레임을 바로 돌린다. 없으면 줄이지 않는다.
// - detach: 셸에서 떨어지기 직전에 한 번 부른다(프로젝트 바꾸기·종료·토큰 놓기). 셸 에셋 세션은
//   아직 살아 있다. 그것을 쓰는 일을 여기서 끝낸다. 없어도 된다. 그 뒤 셸이 다시 붙으면 update가
//   다시 온다.
// - lease: 등록한 모듈의 코드 lease다.
//
// 세 함수 안에서 프레임 확장을 등록하거나 놓지 않는다. 소유 스레드에서만 부른다.
//
// 사용 예(기능 모듈 Startup):
//   auto token = shell->Extensions().RegisterFrameExtension(
//       {.owner = "EditorAudio",
//        .update = Delegate<void()>::CreateRaw(&player_, &SoundPreviewPlayer::Tick),
//        .needsFrames = Delegate<bool()>::CreateRaw(&player_, &SoundPreviewPlayer::NeedsFrames),
//        .detach = Delegate<void()>::CreateRaw(&player_, &SoundPreviewPlayer::CloseSession),
//        .lease = context.Lease()});
struct ShellFrameExtension {
    StringView owner{};
    Delegate<void()> update{};
    Delegate<bool()> needsFrames{};
    Delegate<void()> detach{};
    ModuleLease lease{};
};

} // namespace rocks::editor
