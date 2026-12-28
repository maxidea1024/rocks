#include <Gameplay/PlayerController.h>

#include <Core/Diagnostics/Log.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/ServerCommandHandler.h>
#include <World/World.h>

// 접속한 사람이 보낸 콘솔 줄과 그 답이다(Docs/Design/GameNetworking 8.18절).
namespace rocks {
namespace {

// 로그 기록 하나는 값이 길면 자른다. 줄이 이보다 길면 나누어 적는다.
constexpr usize MaxShownBytes = 1000;

} // namespace

void PlayerController::RunServerCommand(StringView line) noexcept {
    auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    ServerCommandHandler* handler =
        gameplay != nullptr ? gameplay->GetServerCommandHandler() : nullptr;
    if (handler == nullptr) {
        // 혼자 도는 게임의 콘솔은 줄을 바로 돌리므로 게임 코드가 부른 것이다.
        Log::Warning(LogGameplay, "A console line for the server was dropped because this game is "
                                  "not a server. Run it on the console instead");
        return;
    }

    handler->OnServerCommand(Handle(), line);
}

void PlayerController::ShowServerReply(StringView text) noexcept {
    usize start = 0;
    while (start < text.ByteCount()) {
        usize end = start;
        while (end < text.ByteCount() && text.Data()[end] != '\n') {
            ++end;
        }

        StringView line = text.SliceBytes(start, end - start);
        do {
            const StringView shown = line.LeftBytesAtCodePoint(MaxShownBytes);
            Log::Info(LogGameplay, "[server] {Line}", shown);
            line = line.SliceBytes(shown.ByteCount(), line.ByteCount() - shown.ByteCount());
        } while (!line.IsEmpty());

        start = end + 1;
    }
}

} // namespace rocks
