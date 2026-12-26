#pragma once

namespace rocks {

class GameInstanceClient;

} // namespace rocks

namespace rocks::editor {

struct TryoutViewPoint;

// 폰 없이 구경만 하던 첫 로컬 플레이어를 게임에 들인다(Docs/Design/RocksStrata 54.6절 — UE
// ToggleBetweenPIEandSIE가 처음 잡을 때 부르는 SpawnPlayerFromSimulate). at은 놓은 화면이 보던
// 자리다. 들였으면 참이고, 구경만 하는 플레이어가 아니거나 GameDirector가 없으면 무동작이다. 폰을
// 만드는 것은 게임 코드이므로 세션 안(ShellTryout::RunInSession)에서 부른다.
bool StartTryoutSpectator(GameInstanceClient& client, const TryoutViewPoint& at) noexcept;

} // namespace rocks::editor
