#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderVolumeLightmapDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/SkyLight.h>
#include <Renderer/VolumeLightmapSamples.h>
#include <Renderer/VolumetricFog.h>
#include <Renderer/VolumetricFogGrid.h>
#include <StaticLighting/Volume/VolumeLightmapSample.h>
#include <StaticLighting/Volume/VolumeLightmapView.h>

#include "MaterialSceneDecals.h"
#include "MaterialSceneParticleCommon.h"
#include "MaterialSceneStoredColor.h"

// 장면 VL(볼륨 라이트맵 정책 — Docs/Design/Renderer 30.6.10절 RS7e4c)이다. 카메라가 볼륨 안의 판
// 셋(M_LitConstant)을 본다. 왼쪽 위는 표지 없는 물체, 오른쪽 위는 볼륨에서 한 점 그림자를 읽는
// 물체, 왼쪽 아래는 라이트맵을 가진 물체다. 볼륨 값은 위치에 선형이라 벽돌이나 층을 잘못 읽으면
// 드러나고, 화소마다 CPU 조회(StaticLighting/Volume/SampleVolumeLightmap.h)와 대조한다.
//
// 태양은 대조하지 않는 프레임에서 직접광을 구운 표시를 달아 아무것도 더하지 않는다. 화면 밖의 구운
// 상자는 spot이 오른쪽 위 판에 닿지 못하게 막는다.
namespace sandbox {

enum class VolumeLightmapSceneFrame : rocks::uint8 {
    // 바탕을 올렸지만 켜지 않았다.
    Off,
    // 바탕을 켜고 조각을 올린다.
    On,
    // 조각을 켠다.
    PartOn,
    // 표본 구를 함께 그린다(Docs/Design/Ignis 14.19.5절). 뒤의 것은 다른 노출이다.
    PartSamples,
    PartSamplesExposed,
    // 조각을 끈다.
    PartOff,
    // 바탕만 있을 때의 표본 구다.
    Samples,
    // 확산이 구워진 하늘이다. 나머지 하늘 프레임의 기준이다.
    SkyBaked,
    // 모든 화소에 가림 없이 더하는 하늘이다.
    SkyDynamic,
    // 저품질·고품질 라이트맵의 Stationary 하늘이다. 볼륨 화소는 둘 다 가림을 곱해 더한다.
    SkyLowQuality,
    SkyHighQuality,
    // 가려지지 않은 태양이다.
    SunFull,
    // 채널 0을 받은 Stationary 태양이다.
    SunMasked,
    // 채널 1을 받은 Stationary 태양이다. 볼륨에는 채널 0의 가림만 있다.
    SunOtherChannel,
    // 그림자 없는 spot과 구운 상자에 막힌 Stationary spot이다.
    SpotFull,
    SpotBlocked,
    // 광원 없이 볼륨 안개만 켠다(30.7.3절 RS7e5a). 등방과 앞쪽 산란, 앞쪽 산란에 다른 노출이다.
    Fog,
    FogForward,
    FogExposed,
    // SkyDynamic, SkyHighQuality, SunMasked, SunOtherChannel에 안개를 켠다.
    FogSkyDynamic,
    FogSkyOccluded,
    FogSunMasked,
    FogSunOtherChannel,
    // 표지 없는 판만 남고 SunMasked의 태양이 있다.
    UnmarkedOnly,
    // 바탕을 끈다. 뒤의 것은 안개를 켠다.
    Disabled,
    FogDisabled,
    // 바탕을 다시 켜고, 표지 없는 판을 같은 자리의 메시 입자로 바꾼다. 태양은 UnmarkedOnly와 같다
    // (30.7.13절 RS7e5f).
    MeshParticle,
    // 표지 없는 판이 그림자를 드리우는 이동 물체이고, 구운 상자가 태양을 모두 가린다. 차례로 그
    // 판의 preshadow가 온전함, 옅음, 없음이다(30.6.6절 "볼륨이 메우는 몫").
    PreshadowFull,
    PreshadowFaded,
    PreshadowGone,
    // 표지 없는 판을 볼륨 밖으로 옮긴다. 태양의 가림은 1이다.
    OutsideVolume,
    Count
};

inline constexpr rocks::uint32 VolumeLightmapSceneFrameCount =
    static_cast<rocks::uint32>(VolumeLightmapSceneFrame::Count);

enum class VolumeLightmapScenePlate : rocks::uint8 {
    Unmarked,
    SingleSample,
    Lightmapped,
    Count
};

inline constexpr rocks::uint32 VolumeLightmapScenePlateCount =
    static_cast<rocks::uint32>(VolumeLightmapScenePlate::Count);

// preshadow 프레임에서 그 판이 받은 preshadow의 fade다. 만들지 않았으면 0이다.
struct VolumeLightmapScenePreshadows {
    double full = 0.0;
    double faded = 0.0;
    double gone = 0.0;
};

// 장면의 바탕이나 조각이다. 값은 볼륨 안 위치에 선형이고 바탕과 조각이 서로 다르다.
//
// 사용 예:
//   VolumeLightmapSceneVolume base(allocator);
//   if (base.Build(origin, false)) { changes = {id, base.Desc()}; }
class VolumeLightmapSceneVolume {
public:
    explicit VolumeLightmapSceneVolume(rocks::Allocator& allocator) noexcept;

    // origin은 카메라 자리다. 할당에 실패하면 거짓이다.
    bool Build(const rocks::Vec3d& origin, bool isPart) noexcept;
    // 상태는 이 객체에 게시된다. 이 객체보다 오래 쓰지 않는다.
    rocks::render::RenderVolumeLightmapDesc Desc() noexcept;
    // CPU 조회의 입력이다. 조각은 Covers인 자리에서만 뜻이 있다.
    rocks::VolumeLightmapView View() const noexcept;
    // position(cm)의 칸을 이 볼륨의 벽돌이 덮는가다.
    bool Covers(const rocks::Vec3d& position) const noexcept;

    bool IsReady() const noexcept {
        return status_.State() == rocks::render::RenderVolumeLightmapState::Ready;
    }

private:
    bool AppendBrick(const rocks::IntVec3& firstCell, rocks::int32 cellCount,
                     rocks::uint32 brick) noexcept;

    rocks::Vec3d origin_;
    bool isPart_ = false;
    rocks::IntVec3 atlas_;
    rocks::Array<rocks::uint8> indirection_;
    rocks::Array<rocks::IntVec3> positions_;
    rocks::Array<rocks::uint8> ambient_;
    // 색 층 일곱을 이어 붙인 byte다.
    rocks::Array<rocks::uint8> colors_;
    rocks::Array<rocks::uint8> shadowing_;
    rocks::render::RenderVolumeLightmapStatus status_;
};

rocks::render::ViewDesc MakeVolumeLightmapSceneView(rocks::render::RenderPath path,
                                                    VolumeLightmapSceneFrame frame,
                                                    const rocks::Vec3d& origin) noexcept;
// 표본 구의 설정이다. Forward+에서는 벽돌 크기가, Deferred에서는 화면의 최소 크기가 구의 크기를
// 정한다. 뒤의 것은 방향 없는 값이 섞인다.
rocks::render::VolumeLightmapSampleSettings
VolumeLightmapSceneSampleSettings(rocks::render::RenderPath path) noexcept;
// 볼륨 안개 설정이다. jitter와 history가 없어 froxel 중심을 읽는다.
rocks::render::VolumetricFogSettings VolumeLightmapSceneFogSettings() noexcept;
// 안개 프레임이 아니면 안개가 없다. 안개의 높이는 장면의 원점이다.
rocks::render::RenderHeightFogDesc VolumeLightmapSceneFog(VolumeLightmapSceneFrame frame,
                                                          const rocks::Vec3d& origin) noexcept;
// 판과 막는 상자(cube 메시)다.
rocks::Mat4d VolumeLightmapScenePlateTransform(VolumeLightmapScenePlate plate,
                                               const rocks::Vec3d& origin) noexcept;
// 표지 없는 판의 자리에 메시 입자 하나를 두는 물체와 그 입자다. 할당하지 못하면 거짓이다.
rocks::render::RenderInstanceDesc
VolumeLightmapSceneParticleObject(const rocks::Vec3d& origin) noexcept;
bool BuildVolumeLightmapSceneParticle(rocks::render::RenderInstanceId object,
                                      rocks::render::RenderMaterialId material,
                                      rocks::render::RenderMeshId mesh, const rocks::Vec3d& origin,
                                      ParticleSceneFrame& frame) noexcept;
rocks::Mat4d VolumeLightmapSceneBlocker(const rocks::Vec3d& origin) noexcept;
// 태양과 표지 없는 판 사이의 상자(cube 메시)다. 카메라 뒤에 있어 화면에 보이지 않는다.
rocks::Mat4d VolumeLightmapSceneSunBlocker(const rocks::Vec3d& origin) noexcept;
// OutsideVolume 프레임의 판이다. 표지 없는 판과 같은 화소를 덮는다.
rocks::Mat4d VolumeLightmapSceneOutsidePlate(const rocks::Vec3d& origin) noexcept;
// preshadow 프레임의 그림자 설정이다. settings에서 물체별 그림자의 사라지는 기준만 바꾼다.
rocks::render::ShadowSettings
VolumeLightmapSceneShadowSettings(VolumeLightmapSceneFrame frame,
                                  rocks::render::ShadowSettings settings) noexcept;
rocks::render::RenderLightDesc VolumeLightmapSceneLight(VolumeLightmapSceneFrame frame,
                                                        const rocks::Vec3d& origin) noexcept;
// 하늘 프레임이 아니면 sky light가 없다.
rocks::render::RenderSkyLightDesc VolumeLightmapSceneSky(VolumeLightmapSceneFrame frame) noexcept;

// 판에서 대조하는 화면 화소([first, last))다. 판의 가장자리는 뺀다.
struct VolumeLightmapScenePixels {
    rocks::IntVec2 first;
    rocks::IntVec2 last;
};

// 장면의 값과 CPU 기준이다(장면 BT — MaterialSceneBakedTranslucency.h — 도 쓴다).
VolumeLightmapScenePixels VolumeLightmapScenePlatePixels(VolumeLightmapScenePlate plate) noexcept;
// 화소 중심의 광선이 닿는 판의 점(카메라 기준 cm)이다.
rocks::Vec3d VolumeLightmapScenePlatePoint(VolumeLightmapScenePlate plate,
                                           const rocks::IntVec2& pixel) noexcept;
// 볼륨 표본이 판(법선 −X)에 주는 조도 ÷ π다. SH의 앞 bandCount개 band(1–3)만 푼다.
rocks::Vec3d VolumeLightmapSceneIrradiance(const rocks::VolumeLightmapSample& sample,
                                           rocks::uint32 bandCount) noexcept;
// 장면이 읽어 온 하늘 조도 SH다(RendererGpu::LatestSkyLight). capture를 거르는 pass가 아래 반구의
// 경계를 흐려, 비스듬한 방향의 값이 이상적인 반구의 식과 몇 %까지 다르다.
struct VolumeLightmapSceneSkySh {
    rocks::Vec4d packed[rocks::render::SkyIrradianceElementCount];
};

// 하늘 가림을 곱한 확산 ÷ 곱하지 않은 확산이다. ignoresNormal이면 bent normal로만 조회한다.
double VolumeLightmapSceneSkyRatio(const rocks::VolumeLightmapSample& sample,
                                   const VolumeLightmapSceneSkySh& sky,
                                   bool ignoresNormal) noexcept;
// 가림 없는 하늘이 판에 주는 조도 ÷ π와, 반사 섞기가 나누는 하늘의 평균 밝기다.
rocks::Vec3d VolumeLightmapSceneSkyIrradiance() noexcept;
double VolumeLightmapSceneSkyBrightness() noexcept;

// frames는 프레임마다의 장면 색(RGBA16F, SpecifiedCaptureSceneSize)이다. readsMasks는 그 view가
// 구운 mask를 읽었는가다(RenderViewResult::readsStaticShadows). storage는 표면을 저장한 방식이다.
// 저장한 확산색으로 비춘 빛은 StoredDiffuse로 되돌린다. sky는 하늘 프레임의 조도다.
void CheckVolumeLightmapScene(const rocks::Array<rocks::Array<rocks::uint8>>& frames,
                              const VolumeLightmapSceneVolume& base,
                              const VolumeLightmapSceneVolume& part,
                              const VolumeLightmapSceneSkySh& sky,
                              const VolumeLightmapScenePreshadows& preshadows,
                              const rocks::Vec3d& origin, SurfaceStorage storage, bool readsMasks,
                              DecalCheck check) noexcept;

// 표본 구 프레임의 모든 화소를 CPU로 그린 구와 대조한다. 구가 없는 화소는 구를 그리지 않은
// 프레임과 같아야 한다.
void CheckVolumeLightmapSceneSamples(const rocks::Array<rocks::Array<rocks::uint8>>& frames,
                                     const VolumeLightmapSceneVolume& base,
                                     const VolumeLightmapSceneVolume& part,
                                     const rocks::Vec3d& origin, rocks::render::RenderPath path,
                                     DecalCheck check) noexcept;

// 안개 프레임의 화소를 CPU 열 적분과 대조한다. volume은 안개 프레임 view의 격자다.
void CheckVolumeLightmapSceneFog(const rocks::Array<rocks::Array<rocks::uint8>>& frames,
                                 const VolumeLightmapSceneVolume& base,
                                 const rocks::render::VolumetricFogView& volume,
                                 const rocks::Vec3d& origin, bool readsMasks,
                                 DecalCheck check) noexcept;

} // namespace sandbox
