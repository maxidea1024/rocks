#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

class ProjectRebuild;

// ProjectRebuild::Pump가 부르는 쪽이다(셸 다시 빌드 창). 부르는 동안 ProjectRebuild의
// Start·Cancel을 부르지 않는다.
class ProjectRebuildListener {
public:
    virtual ~ProjectRebuildListener() = default;

    // 빌드 도구 출력 한 줄이다(줄 끝 LF·CR 없음). truncated면 줄이 MaxLineBytes를 넘어 잘렸다.
    // line은 이 호출 동안만 유효하다.
    virtual void OnOutputLine(StringView line, bool truncated) noexcept = 0;

    // 빌드가 끝났다(Succeeded·Failed·Cancelled). rebuild에서 결과를 읽는다.
    virtual void OnFinished(const ProjectRebuild& rebuild) noexcept = 0;
};

} // namespace rocks::editor
