#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Gameplay/Camera/CameraModifier.h>
#include <Gameplay/Camera/Shakes/CameraShake.h>
#include <Gameplay/Camera/Shakes/CameraShakeDefinition.h>

namespace rocks {

// 재생 중인 camera shake들을 view에 거는 modifier다(UE UCameraModifier_CameraShake —
// Docs/Design/EngineRuntime 37.8.4절). CameraDirector가 OnFrameworkPostAwake에 스스로 더한다
// (priority 127). shake는 시작 순서대로 적용되고 끝나면 파괴된다. modifier alpha가 0 이하면
// shake가 멈춘다(UE와 같다).
//
// 보통은 CameraDirector의 StartCameraShake 등을 쓴다(직접 불러도 그 호출 중 제거는 파괴가 뒤로 —
// IsInUse). 이 클래스는 난수 seed·활성 수 조회에 쓴다. 사용자 패턴 Start·Update·Stop·Teardown
// 안에서 다시 시작·정지해도 되고, 그 사이 즉시 정지한 shake는 가장 바깥 호출이 끝날 때 정리된다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAY_API CameraShakeModifier final : public CameraModifier {
public:
    // 처음 offset 난수의 기본 seed다(37.7절 16항 — 재현 가능).
    static constexpr uint64 DefaultRandomSeed = 0x5eedca3e5a4eull;

    explicit CameraShakeModifier(Allocator& allocator) noexcept
        : allocator_(&allocator), shakes_(allocator), random_(DefaultRandomSeed) {
    }

    // 정의로 시작한다(UE AddCameraShake). singleInstance이고 같은 정의가 재생 중이면 그것을
    // 재시작하고 그 handle을 돌려준다. 오류: 빈 정의·비유한 값(InvalidArgument), 할당 실패.
    Result<CameraShakeHandle> Start(const CameraShakeDefinition& definition,
                                    const CameraShakeStartParams& params) noexcept;

    // 사용자 패턴으로 시작한다(single instance에 걸리지 않는다). 오류: null·비유한 값
    // (InvalidArgument), 할당 실패.
    Result<CameraShakeHandle> StartPattern(UniquePtr<CameraShakePattern> root,
                                           const CameraShakeStartParams& params) noexcept;

    // 멈춘다(UE RemoveCameraShake·RemoveAllCameraShakesOfClass·RemoveAllCameraShakes).
    // immediately면 정리·제거(갱신 중이면 갱신 뒤), 아니면 blend out. 낡은 handle은 무시한다.
    void Stop(CameraShakeHandle handle, bool immediately) noexcept;
    void StopAllOf(const CameraShakeDefinition& definition, bool immediately) noexcept;
    void StopAll(bool immediately) noexcept;
    // 원천이 source인 shake만 멈춘다(definition이 있으면 그 정의만 — 37.12.3절). source가 null이면
    // 아무것도 하지 않는다.
    void StopAllFromSource(const CameraShakeDefinition* definition, ObjectHandle source,
                           bool immediately) noexcept;

    // 재생 중인지다(blend out 중은 참, 즉시 정지해 정리를 기다리면 거짓).
    bool IsActive(CameraShakeHandle handle) const noexcept;

    // 재생 중인 shake의 배율을 바꾼다(UE ShakeScale 쓰기). 오류: 낡은 handle(StaleHandle),
    // 비유한(InvalidArgument).
    Result<void> SetScale(CameraShakeHandle handle, double scale) noexcept;

    // 목록의 shake 수다(끝났지만 정리 전인 것 포함).
    usize ActiveCount() const noexcept {
        return shakes_.Size();
    }

    // 시작 순서의 index번째 shake다(index < ActiveCount — 다음 정리·정지까지 유효).
    const CameraShake& ActiveShakeAt(usize index) const noexcept {
        return *shakes_[index];
    }

    // 처음 offset 난수를 다시 seed한다.
    void SetRandomSeed(uint64 seed) noexcept {
        random_.Seed(seed);
    }

protected:
    bool OnModifyCamera(double deltaSeconds, CameraView& view) noexcept override;
    // 사용자 패턴 코드로 들어간 호출이 진행 중이면 참이다(그동안 제거돼도 파괴는 뒤로).
    bool IsInUse() const noexcept override {
        return depth_ > 0;
    }

private:
    Result<CameraShakeHandle> Add(UniquePtr<CameraShakePattern> root,
                                  const CameraShakeDefinition* definition,
                                  const CameraShakeStartParams& params) noexcept;
    void StopAt(usize index, bool immediately) noexcept;
    void RemoveFinished() noexcept;
    // 사용자 패턴 코드로 들어가는 호출의 깊이다 — 0보다 크면 제거를 미룬다.
    void Enter() noexcept {
        ++depth_;
    }

    void Leave() noexcept;

    Allocator* allocator_;
    Array<UniquePtr<CameraShake>> shakes_;
    RandomStream random_;
    uint64 nextHandle_ = 1;
    uint32 depth_ = 0;
};

} // namespace rocks
