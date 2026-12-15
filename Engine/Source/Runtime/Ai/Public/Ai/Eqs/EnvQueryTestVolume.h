#pragma once

#include <Ai/Eqs/EnvQueryTest.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// item이 Volume 안인지 보는 시험이다(UE UEnvQueryTest_Volume — Docs/Design/AiRuntime 12.6절).
// Volume은 volumeContext의 Actor, 없으면 World의 volumeClass Actor다. bounds 상자 안(경계 제외)이고
// doComplexVolumeTest면 형상 안이어야 참이다.
//
// 사용 예:
//   volume.volumeClass = TypeIdOf<PhysicsVolume>();
//   volume.doComplexVolumeTest = true;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryTestVolume final : public EnvQueryTest {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryTestVolume(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeTest>>
    CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept override;

    // Volume Actor를 내는 context다(UE VolumeContext — 비면 volumeClass).
    ROCKS_PROPERTY(Edit, Category = "Volume", Help = "Context providing the volumes.")
    Guid volumeContext;
    // World에서 찾을 Volume 파생 형식이다(UE VolumeClass — volumeContext가 없을 때).
    ROCKS_PROPERTY(Edit, Category = "Volume", Help = "Volume class to look for.")
    Guid volumeClass;
    // 참이면 bounds 상자 안 점을 형상으로 다시 본다(UE bDoComplexVolumeTest).
    ROCKS_PROPERTY(Edit, Category = "Volume", Help = "Test the volume shape, not only bounds.")
    bool doComplexVolumeTest = false;
    // Volume이 없으면 시험을 건너뛴다(UE bSkipTestIfNoVolumes).
    ROCKS_PROPERTY(Edit, Category = "Volume", Help = "Skip the test when there are no volumes.")
    bool skipTestIfNoVolumes = false;
};

} // namespace rocks
