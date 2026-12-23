#include "SaveGameSettings.h"

#include <Config/ConfigContext.h>
#include <SaveGame/SaveGameSubsystem.h>

// `save.*` 설정의 정의와 등록, 저장 폴더 결정이다(Docs/Design/SaveGame.ko.md SV-D8).
namespace rocks {

namespace save_game_detail {

constinit BootCVar<String> DirectoryVar =
    cvar::Boot("save.directory", "")
        .Help("Save game folder. Empty means <user data>/<project name>/SaveGames in Release "
              "builds and <project>/Saved/SaveGames in other builds. Fixed after startup.");

} // namespace save_game_detail

namespace {

Result<void> AppendParts(String& out, StringView first, StringView second,
                         StringView third) noexcept {
    const StringView parts[] = {first, second, third};
    for (const StringView part : parts) {
        if (auto appended = out.TryAppend(part); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> RegisterSaveGameSettings(config::ConfigContext& context) noexcept {
    // 콘솔 이름 영역 `save`를 더한다. 이미 있으면(두 번째 등록) 그대로 쓴다.
    if (auto region = context.RegisterConsoleRegion("save");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(save_game_detail::DirectoryVar);
}

Result<void> ResolveSaveDirectory(const SaveDirectoryInputs& inputs, String& out) noexcept {
    out.Clear();
    if (!inputs.configured.IsEmpty()) {
        return out.TryAppend(inputs.configured);
    }

    if (!inputs.release && !inputs.projectDirectory.IsEmpty()) {
        return AppendParts(out, inputs.projectDirectory, "/Saved", "/SaveGames");
    }

    // 이름이 없으면 다른 프로그램의 저장과 섞이므로 정하지 않는다.
    if (inputs.userDataDirectory.IsEmpty() || inputs.applicationName.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto appended = AppendParts(out, inputs.userDataDirectory, "/", inputs.applicationName);
        !appended) {
        return appended;
    }

    return out.TryAppend("/SaveGames");
}

} // namespace rocks
