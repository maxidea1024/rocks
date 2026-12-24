#pragma once

#include <AssetRuntime/Package.h>
#include <AudioAssets/Modulation/ControlModulatorData.h>
#include <Object/ObjectAccessContext.h>

// 모듈레이터 기반이다(Docs/Design/AudioSystem 3.53.2절, UE USoundModulatorBase). 하위는 ControlBus·
// ControlGenerator(ControlLfo·ControlAdEnvelope)·ControlPatch다. 사운드·분류·재생·출력 버스의
// 대상과 patch 입력이 가리킨다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
//
// 사용 예:
//   auto ref = bus.MakeRef(allocator, registry, registry.OwnerAccess());
//   if (!ref) { return ref.Error(); }
//   audio.SetGlobalControlBusValue(ref.Value(), 0.5f, 1.0f);
namespace rocks {

class ObjectRegistry;

ROCKS_CLASS(Abstract)
class ROCKS_AUDIOASSETS_API ControlModulator : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlModulator(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 스냅숏과 엔진 명령(ReleaseControlModulator 등)이 쓰는 키다. 에셋 id에서 나오므로 같은
    // 에셋이면 다시 읽어도 같다(3.60c.4절).
    uint64 Key() const noexcept;

    // 값 스냅숏이다(serial = 새 생성 번호, 하위 참조도 스냅숏으로 평탄화한다). allocator는 스레드
    // 안전하고 엔진(제어 쪽)보다 오래 살아야 한다(제어 쪽이 마지막 참조를 놓는다 — 프레임·스택
    // allocator 금지). 오류: 범위 밖 값·참조 대상을 찾지 못함 InvalidArgument, 개수 초과
    // CapacityExceeded, 할당 실패.
    Result<ControlModulatorRef> MakeRef(Allocator& allocator, ObjectRegistry& registry,
                                        const ObjectAccessContext& access) const noexcept;

protected:
    // 종류별 값을 채운다(key·serial·이름은 MakeRef가 채운다).
    virtual Result<void> FillModulator(ControlModulatorData& out, Allocator& allocator,
                                       ObjectRegistry& registry,
                                       const ObjectAccessContext& access) const noexcept = 0;
};

} // namespace rocks
