#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/Object.h>
#include <Object/SoftObjectRef.h>
#include <Plume/IPlumeParticleCallbackHandler.h>
#include <Plume/PlumeBasicParticleData.h>
#include <Plume/PlumeSystem.h>

namespace rocks {

// 시험 handler가 받은 호출 기록 상한이다(앞 PlumeFixtureExportLogCapacity번만 남긴다).
inline constexpr usize PlumeFixtureExportLogCapacity = 8;

// Export 포트 handler 시험 객체다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md
// 9.15.11절). 받은 호출을 기록하고, hook이 있으면 호출마다 부른다(handler 안에서 효과 API를 부르는
// 시험).
// - calls: 받은 호출 수, total: 받은 입자 수 합.
// - counts·first: 호출마다(앞 PlumeFixtureExportLogCapacity번) 입자 수와 첫 입자.
// - lastSystem·lastOffset: 마지막 호출의 시스템 자산과 위치 offset.
//
// 사용 예:
//   auto* handler = Pointer<PlumeFixtureExportHandler>(registry, handle);
//   CHECK(handler->calls == 1);
//
// 스레드: 시험 스레드 하나.
ROCKS_CLASS()
class ROCKS_PLUMETESTFIXTURES_API PlumeFixtureExportHandler final
    : public Object,
      public IPlumeParticleCallbackHandler {
    ROCKS_GENERATED_BODY()

public:
    void ReceiveParticleData(const Array<PlumeBasicParticleData>& data,
                             const SoftObjectRef<PlumeSystem>& system,
                             const Vec3d& simulationPositionOffset) noexcept override;

    ROCKS_NATIVE() int32 calls = 0;
    ROCKS_NATIVE() usize total = 0;
    ROCKS_NATIVE() usize counts[PlumeFixtureExportLogCapacity] = {};
    ROCKS_NATIVE() PlumeBasicParticleData first[PlumeFixtureExportLogCapacity] = {};
    ROCKS_NATIVE() AssetId lastSystem;
    ROCKS_NATIVE() Vec3d lastOffset = Vec3d::Zero();
    // 호출마다 부르는 시험 hook이다(null이면 부르지 않는다). context는 시험이 넣은 값이다.
    ROCKS_NATIVE()
    void (*hook)(PlumeFixtureExportHandler& handler, void* context) noexcept = nullptr;
    ROCKS_NATIVE() void* hookContext = nullptr;
};

} // namespace rocks
