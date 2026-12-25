#pragma once

#include <Core/Result.h>
#include <World/World.h>

// 컴포넌트 에셋을 읽는 World를 만드는 시험 도구다(Docs/Design/EngineRuntime 33장). 정의를 cpp에
// 두어, EngineAssets에 의존하지 않는 ScriptAudio의 시험도 쓴다(그 시험은 World를 직접 만든다).
//
// 사용 예:
//   subsystems[2] = engine_audio_test::ComponentAssetSubsystemType();
//   ... world->Initialize() ...
//   REQUIRE(engine_audio_test::BindComponentAssets(*world, manager));
namespace rocks {

class AssetManager;

namespace engine_audio_test {

// ComponentAssetLoader의 등록 항목이다(WorldDesc::subsystems에 넣는다).
WorldSubsystemType ComponentAssetSubsystemType() noexcept;
// 초기화한 world의 ComponentAssetLoader를 manager에 묶는다. 오류: 등록 항목 없이 만든 World는
// NotFound, 나머지는 ComponentAssetLoader::BindManager와 같다.
Result<void> BindComponentAssets(World& world, AssetManager& manager) noexcept;

} // namespace engine_audio_test
} // namespace rocks
