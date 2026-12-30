#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderToonProfileDesc.h>
#include <RenderData/RenderVolumeLightmapDesc.h>
#include <RenderData/ViewDesc.h>

// 장면 TN(Toon 셰이딩 — Docs/Design/ToonShading TO5)이다. 원점 카메라가 +X의 벽 하나를 본다. 벽은
// 화면을 가득 채우고 프레임마다 머티리얼, 광원, toon profile 값을 바꾼다. 같은 프레임들을 네 가지로
// 그린다(ToonSceneRun).
// - 직접광(확산 계단, 하이라이트, 광원 둘의 확산 합치기)과 반사 계단은 CPU 식과 같다.
// - 그림자 안은 빗금 texture의 두 진하기만 보인다.
// - 볼륨 라이트맵이 태양을 가려도 같은 두 진하기다(Renderer 30.6.6절).
// - 다층 저장과 Forward+는 GBuffer 저장과 같은 색이다.
namespace sandbox {

inline constexpr rocks::IntVec2 ToonSceneSize(256, 256);

enum class ToonSceneFrame : rocks::uint8 {
    // 하늘빛만 있는 비금속 벽이다. 뒤 프레임에서 빼면 직접광만 남는다.
    SkyLit,
    // 하늘빛만 있는 금속 벽이다(확산 없음 — 반사만 보인다).
    SkyMetal,
    // 그림자 없는 directional과 point가 비춘다.
    LightsLit,
    // 상자가 directional을 가린다. 빗금이 확산에 곱해진다.
    ShadowHatch,
    // 같은 장면에서 빗금을 거친 그림자를 ramp 자리에 곱한다.
    ShadowRamp,
    // 상자 대신 볼륨 라이트맵의 태양 가림(0)이 벽 전체를 가린다. 나머지는 ShadowHatch와 같다.
    ShadowVolume,
    Count
};

enum class ToonSceneRun : rocks::uint8 {
    GBuffer,
    // GBuffer 저장에 확산 합치기와 반사 계단을 켠 것이다.
    Options,
    Layered,
    ForwardPlus,
    Count
};

inline constexpr rocks::uint32 ToonSceneFrameCount =
    static_cast<rocks::uint32>(ToonSceneFrame::Count);
inline constexpr rocks::uint32 ToonSceneRunCount = static_cast<rocks::uint32>(ToonSceneRun::Count);
// 하늘 capture가 끝난 뒤의 프레임만 읽는다.
inline constexpr rocks::uint32 ToonSceneWarmFrames = 2;
// 앞의 둘은 LightsLit, 셋째는 그림자 프레임의 광원이다.
inline constexpr rocks::uint32 ToonSceneOpenLightCount = 2;
inline constexpr rocks::uint32 ToonSceneShadowLight = ToonSceneOpenLightCount;
// 빗금 texture의 한 변이다. 폭 64인 atlas 타일의 테두리 안쪽과 같다.
inline constexpr rocks::uint32 ToonSceneHatchingSize = 62;

rocks::render::ViewDesc MakeToonSceneView(rocks::render::RenderPath path) noexcept;
rocks::render::RenderLightDesc ToonSceneLight(rocks::uint32 index) noexcept;
// cube mesh(한 변 100 cm)의 local → world다.
rocks::Mat4d ToonSceneWallTransform() noexcept;
rocks::Mat4d ToonSceneOccluderTransform() noexcept;

// ShadowVolume의 그림자 광원이다. 구운 조명이 유효한 Stationary이고 CSM이 없다.
rocks::render::RenderLightDesc ToonSceneBakedLight() noexcept;

// 벽을 덮는 벽돌 하나짜리 볼륨 라이트맵이다. 구운 빛이 없고 태양은 모두 가린다. Desc가 이 객체의
// byte와 상태를 가리키므로 볼륨을 쓰는 프레임이 끝날 때까지 산다.
class ToonSceneVolume {
public:
    rocks::render::RenderVolumeLightmapDesc Desc() noexcept;

    bool IsReady() const noexcept {
        return status_.State() == rocks::render::RenderVolumeLightmapState::Ready;
    }

private:
    static constexpr rocks::int32 BrickSize = 4;
    static constexpr rocks::int32 PaddedSize = BrickSize + 1;
    static constexpr rocks::usize TexelCount =
        static_cast<rocks::usize>(PaddedSize) * static_cast<rocks::usize>(PaddedSize * PaddedSize);

    rocks::uint8 indirection_[4] = {0, 0, 0, 1};
    // 색 층들이 같이 쓰는 0이다. ambient가 0이라 조도도 0이다.
    rocks::uint8 zeros_[TexelCount * 4] = {};
    rocks::render::RenderVolumeLightmapStatus status_;
};

// 그 프레임에 그림자 광원이 있는가다.
bool ToonSceneFrameHasShadow(ToonSceneFrame frame) noexcept;
rocks::render::RenderToonProfileSettings ToonSceneSettings(ToonSceneFrame frame) noexcept;
// 에셋의 ramp에서 반사 계단 ramp만 시험 값(두 단계)으로 바꾼다. 오류: 할당 실패면 거짓이다.
bool BuildToonSceneRamp(rocks::Span<const rocks::render::RenderToonRampSample> asset,
                        rocks::Array<rocks::render::RenderToonRampSample>& out) noexcept;
// 빗금 texture(RGBA8, ToonSceneHatchingSize 한 변)다. 가장 진한 채널은 왼쪽 반과 오른쪽 반이
// 다르다.
bool BuildToonSceneHatching(rocks::Array<rocks::uint8>& out) noexcept;

using ToonSceneCheck = void (*)(bool, const char*) noexcept;

// 실행 하나의 장면 색(RGBA16F, ToonSceneSize)을 ToonSceneFrame 순서로 담는다. 그 저장이 없는
// 장치에서는 빈 배열이다.
struct ToonSceneImages {
    explicit ToonSceneImages(rocks::Allocator& allocator) noexcept
        : frames{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)} {
        static_assert(ToonSceneFrameCount == 6, "ToonSceneImages initializes one image per frame");
    }

    rocks::Array<rocks::uint8> frames[ToonSceneFrameCount];
    // ShadowVolume의 view가 구운 그림자를 읽었는가다. 읽지 않으면 그 프레임에는 그림자가 없다.
    bool readsMasks = false;
};

// 그 장치가 그릴 수 있는 저장이다. gbuffer가 거짓이면(렌더 타깃이 다섯보다 적어 GBuffer D가 없는
// 형식 — Renderer 결정 RN4) Deferred는 Toon을 그리지 않으므로 Forward+만 그린다.
struct ToonSceneStorages {
    bool gbuffer = false;
    bool layered = false;
};

// 그 실행을 그리는가다.
bool ToonSceneRunDrawn(ToonSceneRun run, const ToonSceneStorages& storages) noexcept;

// images는 ToonSceneRun 순서다. 그리지 않은 실행은 보지 않는다. GBuffer 실행이 없으면 Forward+를
// CPU 식과 직접 견준다. ramp는 BuildToonSceneRamp의 결과다.
void CheckToonScene(rocks::Span<const rocks::render::RenderToonRampSample> ramp,
                    const ToonSceneImages* const (&images)[ToonSceneRunCount],
                    const ToonSceneStorages& storages, ToonSceneCheck check) noexcept;

} // namespace sandbox
