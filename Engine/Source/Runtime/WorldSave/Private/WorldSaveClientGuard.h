#pragma once

#include <Core/Result.h>
#include <World/World.h>

namespace rocks {

// 클라이언트 World에만 만든다. 서버에 접속하면 상태는 서버가 정하므로, 전에 맡긴
// WorldSaveEngineSubsystem::Restore를 버리고 경고한다. 그대로 두면 접속을 끊고 처음 여는 World가
// 엉뚱하게 가져간다(Docs/Design/SaveGame.ko.md 7.1절 SV-D34).
class WorldSaveClientGuard final : public WorldSubsystem {
public:
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
};

} // namespace rocks
