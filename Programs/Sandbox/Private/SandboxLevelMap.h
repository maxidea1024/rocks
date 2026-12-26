#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Gameplay/GameInstanceClient.h>
#include <LevelAssets/LevelAdopt.h>
#include <World/World.h>

namespace sandbox {

// 쿠킹한 레벨 패키지를 기본 맵으로 여는 설명이다(`--map <패키지 경로>` — Docs/Design/EngineRuntime
// 21.5절). 게임 실행 파일과 같은 길이다: World Subsystem은 적재한 모듈의 것을 모두 쓰고
// (GameInstanceConfig::moduleSubsystems), 주 Level은 LevelLoader가 동기로 준비한다. 맵의
// WorldSettings가 GameDirector를 정하지 않으면 config의 기본 Director가 남는다.
//
// 사용 예:
//   SandboxLevelMap map(allocator, "/Game/Maps/CornellBox");
//   map.Apply(game.config);   // map은 GameInstanceClient보다 오래 산다
//
// 게임 스레드 전용이다. path는 이 객체보다 오래 살아야 한다.
class SandboxLevelMap {
public:
    SandboxLevelMap(rocks::Allocator& allocator, rocks::StringView path) noexcept
        : allocator_(allocator), path_(path) {
    }

    // config가 이 객체를 가리키므로 복사하지 않는다.
    SandboxLevelMap(const SandboxLevelMap&) = delete;
    SandboxLevelMap& operator=(const SandboxLevelMap&) = delete;

    // config의 기본 맵과 World Subsystem 고르기를 이 레벨로 바꾼다. 다른 칸은 그대로다.
    void Apply(rocks::GameInstanceConfig& config) noexcept;

private:
    // MapDesc::prepare·populate다. context는 이 객체다. 실패는 Error 로그를 남긴다.
    static rocks::Result<rocks::PreparedLevel> Prepare(rocks::World& world, void* context) noexcept;
    static rocks::Result<void> Populate(rocks::World& world, rocks::PreparedLevel* prepared,
                                        void* context) noexcept;

    rocks::Allocator& allocator_;
    rocks::StringView path_;
};

} // namespace sandbox
