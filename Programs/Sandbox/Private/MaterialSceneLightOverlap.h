#pragma once

#include "MaterialSceneDecals.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <RenderData/RenderOverlapLight.h>
#include <RenderData/ViewDesc.h>

// 장면 LM의 마지막 프레임들이다: 편집 보기 모드 Stationary Light
// Overlap(Docs/Design/Ignis 14.19.4절). 카메라는 원점에서 +X를 보고, 300 cm 앞에 정면으로 놓인 벽
// 둘이 있다.
namespace sandbox {

// 벽 앞의 광원들이다: directional 하나와 겹친 point 다섯(다섯째는 채널이 없다), 채널이 있는 spot,
// 채널이 없는 rect.
rocks::Span<const rocks::render::RenderOverlapLight> LightOverlapSceneLights() noexcept;
// 겹침 프레임의 노출 전 배율이다. 장면 색에는 곱해지고 화면에서는 상쇄된다.
inline constexpr float LightOverlapPreExposure = 2.0f;

// 광원 목록이 없다는 렌더러 Warning을 세고, 받은 기록은 모두 stderr로 낸다. 바로 출력하는 LogSystem
// (LogSystemConfig::ForTool)에 단다. LogSystem보다 먼저 선언한다.
class LightOverlapWarningSink final : public rocks::RuntimeLogSink {
public:
    rocks::Result<void> Write(const rocks::LogEvent& event) noexcept override;
    rocks::Result<void> Flush() noexcept override;

    rocks::uint32 Warnings() const noexcept {
        return warnings_;
    }

private:
    rocks::StderrLogSink output_;
    rocks::uint32 warnings_ = 0;
};

// 벽 안의 화소마다 월드 위치에서 센 광원 수의 색과 견준다. empty와 emptyAgain은 목록이 없는 두
// 프레임이고 overlap은 목록이 있는 프레임이다. drawn은 같은 물체를 그린 Lightmap Density
// 프레임이라 마스크의 구멍만 검정이다. warnings는 목록이 없는 두 프레임의 Warning 수, hasHoles는
// 구멍이 있는 머티리얼을 놓았는가다.
void CheckLightOverlapScene(const rocks::Array<rocks::uint8>& empty,
                            const rocks::Array<rocks::uint8>& emptyAgain,
                            const rocks::Array<rocks::uint8>& overlap,
                            const rocks::Array<rocks::uint8>& drawn, rocks::uint32 warnings,
                            bool hasHoles, DecalCheck check) noexcept;

// 장면 LO(먼 원점의 겹침 보기 — RunLightOverlapScene)의 한 프레임에는 장면이 둘 있고, 둘째에는
// 광원 목록이 없다. 둘째 프레임에서는 첫째 장면의 목록도 거둔다.
inline constexpr rocks::uint32 LightOverlapFarFrameCount = 2;
inline constexpr rocks::uint32 LightOverlapFarSceneCount = 2;
// float의 한 칸이 화소보다 큰 카메라 자리다.
rocks::Vec3d LightOverlapFarOrigin() noexcept;
// 버퍼(SpecifiedCaptureSceneSize)의 왼쪽 위에서 떨어진 사각형만 그리는 view다.
rocks::render::ViewDesc MakeLightOverlapFarView(rocks::render::RenderPath path) noexcept;
// 광원을 카메라와 함께 옮긴 목록이다. 할당에 실패하면 거짓이다.
bool AppendLightOverlapFarLights(rocks::Array<rocks::render::RenderOverlapLight>& out) noexcept;
// images는 프레임마다 장면 둘의 장면 색이다. warnings는 두 프레임의 Warning 수다.
void CheckLightOverlapFarScene(const rocks::Array<rocks::Array<rocks::uint8>>& images,
                               rocks::uint32 warnings, DecalCheck check) noexcept;

} // namespace sandbox
