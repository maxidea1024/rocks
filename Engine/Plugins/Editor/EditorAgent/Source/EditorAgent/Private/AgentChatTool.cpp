#include "AgentChatTool.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace {

void Replace(String& target, String& news) noexcept {
    if (!news.IsEmpty()) {
        target = Move(news);
    }
}

Result<void> SetCut(String& target, StringView text, usize limit, bool& cut) noexcept {
    const StringView kept = text.LeftBytesAtCodePoint(limit);
    cut = kept.ByteCount() < text.ByteCount();
    return target.TryAssign(kept);
}

} // namespace

Result<void> AgentChatTool::SetInput(StringView text) noexcept {
    return SetCut(input, text, MaxInputBytes, inputCut);
}

Result<void> AgentChatTool::SetOutput(StringView text) noexcept {
    return SetCut(output, text, MaxOutputBytes, outputCut);
}

void AgentChatTool::Merge(AgentChatTool&& news) noexcept {
    inputCut = news.input.IsEmpty() ? inputCut : news.inputCut;
    outputCut = news.output.IsEmpty() ? outputCut : news.outputCut;
    // 에디터의 도구는 이름으로 하는 일을 짓는다. 뒤에 온 제목이 그것을 덮지 않게 한다.
    if (kind != AgentChatToolKind::Level) {
        Replace(name, news.name);
        Replace(title, news.title);
    }

    Replace(subject, news.subject);
    Replace(input, news.input);
    Replace(output, news.output);
    if (activity.ByteCount() + news.activity.ByteCount() <= MaxActivityBytes) {
        // 자리가 없으면 화면에 덜 보일 뿐이다.
        static_cast<void>(activity.TryAppend(news.activity.View()));
    }

    if (!news.files.IsEmpty()) {
        files = Move(news.files);
    }

    count = news.count != 0 ? news.count : count;
    if (news.kind != AgentChatToolKind::Other && kind != AgentChatToolKind::Level) {
        kind = news.kind;
    }

    state = news.tellsState ? news.state : state;
}

} // namespace rocks::editor
