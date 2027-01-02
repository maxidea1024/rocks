#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

class EditorAssetSession;
class EditorLevelSession;
class EditorWorldServices;
class ShellSceneRendering;

// 기능 모듈의 명령이 쓰는 셸 재료다(Docs/Design/RocksStrata 55.3절). 창을 띄우는 셸과 같은 재료로
// 연 세션이고, 레벨은 아직 열려 있지 않다. 가리키는 것은 명령이 끝날 때까지 산다.
//
// 사용 예:
//   if (auto printed = context.Print(CommandletStream::Error, "my-command: no level\n"); !printed)
//   {
//       return Result<int32>::Failure(printed.Error());
//   }
struct ShellCommandletContext {
    Allocator& allocator;
    EditorAssetSession& assets;
    // 명령이 연 레벨은 셸이 버리고 닫는다. 남길 것은 명령이 저장한다.
    EditorLevelSession& levels;
    EditorWorldServices& worldServices;
    CommandletOutput& output;
    // 장면 렌더 서비스다(CommandletExtension::needsScene이 아니면 null). 프레임 루프가 없으므로
    // 그리기를 기다리는 동안 Advance를 부른다.
    ShellSceneRendering* scenes = nullptr;
    // 호스트가 준 멈춤 요청 함수다(CommandletExtension::stopsOnRequest가 아니면 null). 명령은
    // IsStopRequested로 묻는다.
    bool (*isStopRequested)() noexcept = nullptr;

    // 사용자가 Ctrl-C로 멈추라고 했는지다. 한 번 참이면 끝까지 참이다. 아무 스레드에서나 부를 수
    // 있다. 오래 도는 명령은 일 하나를 끝낼 때마다 묻고, 참이면 저장하던 것을 마치고 끝낸다. 두
    // 번째 Ctrl-C는 프로세스를 바로 끝내므로, 언제 끊겨도 저장된 파일이 온전해야 한다.
    //
    // 사용 예:
    //   for (const Work& work : works) {
    //       if (context.IsStopRequested()) {
    //           return Result<int32>::Success(CommandletCancelledExitCode);
    //       }
    //       Run(work);
    //   }
    bool IsStopRequested() const noexcept {
        return isStopRequested != nullptr && isStopRequested();
    }

    // 서식 결과를 stream에 쓴다. 줄바꿈은 format에 적는다. 오류: 할당 실패, 출력 실패. 명령은 이
    // 오류를 그대로 돌려준다.
    template <typename... Args>
    Result<void> Print(CommandletStream stream, StringView format,
                       const Args&... args) const noexcept {
        constexpr usize LineBytes = 256;
        StringBuilder<LineBytes> line(allocator);
        if (auto formatted = line.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        return output.write(output.context, stream, line.View());
    }
};

} // namespace rocks::editor
