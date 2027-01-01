#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

// 켜 둔 에디터의 화면을 밖의 스크립트가 찍게 한다(`--capture-requests=<폴더>` — Docs/Design/
// RocksStrata 16.16절). 화면이 아니라 GPU에서 읽으므로 원격 접속이 끊겼거나 화면이 잠겨 있어도 되고
// 창을 앞으로 가져오지 않는다. UI 스레드에서만 쓴다.
//
// 스크립트는 폴더에 `capture.request`를 둔다. 내용은 찍을 이름이다. 에디터는 열린 창마다
// `<이름>-<번호>.ppm`을 쓴 뒤 그 파일을 지운다. 지워지면 끝난 것이다. 0번이 주 창이다.
//
// 사용 예:
//   ShellCaptureRequests captures(allocator);
//   windows.SetFrameUpdate(... captures.Tick(windows); ...);
class ShellCaptureRequests {
public:
    explicit ShellCaptureRequests(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    // 요청 파일이 있으면 창을 모두 찍어 ShellOutputFolder()에 둔다. 아직 그리지 않은 창이 있으면
    // 요청을 남겨 두고 다음 프레임에 다시 찍는다. 끝내 그려지지 않은 창은 빼고 Warning을 남긴다.
    // Step의 맨 앞(프레임 갱신)에서 부른다.
    void Tick(ui::UiWindowSet& windows) noexcept;

private:
    Allocator* allocator_;
    uint32 waited_ = 0;
};

// 요청 파일의 글에서 앞뒤 빈칸을 뺀 이름이다. 글자·숫자·'-'·'_'만 되고 64자까지다(파일 이름이
// 되므로 다른 폴더를 가리킬 수 없다). 아니면 InvalidArgument다.
Result<StringView> ParseCaptureRequest(StringView text) noexcept;

} // namespace rocks::editor
