// 지형 명령의 출력(Docs/Design/Terrain 8.9.8절 명령줄).
#include "TerrainCommandReport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Localization/Text.h>
#include <Localization/TextContext.h>

namespace rocks {

Result<void> TerrainCommandReport::NoteText(const Text& text) const noexcept {
    const auto shown = ResolveText(text, TextContextSnapshot::Source());
    return shown ? Line(CommandletStream::Error, "{}", shown.Value().value.View())
                 : Result<void>::Failure(shown.Error());
}

Result<int32> TerrainCommandReport::FailedText(const Text& text) const noexcept {
    return Ended(NoteText(text), Failure);
}

Result<int32> TerrainCommandReport::Misused(const TerrainCommandUsage& wrong,
                                            StringView usage) const noexcept {
    if (auto printed = Line(CommandletStream::Error, "{} ({})", wrong.reason, wrong.argument);
        !printed) {
        return Result<int32>::Failure(printed.Error());
    }

    return Ended(output_.write(output_.context, CommandletStream::Error, usage), WrongUsage);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
