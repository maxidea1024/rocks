#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Config/ConfigContext.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Terrain/TerrainAllocator.h>

// render target 콘솔 명령을 콘솔에 적는 시험 도우미다(Docs/Design/Terrain 17.8절).
namespace rocks::test::terrain_editor::target_support {

// 콘솔에 쓴 글이다.
class CommandSink final : public rocks::config::ConsoleSink {
public:
    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text{TerrainAllocator()};
};

// line을 콘솔에 적고 답을 answer에 준다.
inline bool ExecuteTargetLine(rocks::config::ConfigContext& context, StringView line,
                              String& answer) noexcept {
    auto sink = SharedPtr<CommandSink>::TryMake(TerrainAllocator());
    return sink && context.ExecuteConsoleLine(line, sink.Value()) && context.Sync() &&
           answer.TryAssign(sink.Value()->text.View());
}

} // namespace rocks::test::terrain_editor::target_support

#endif // ROCKS_WITH_EDITOR_DATA
