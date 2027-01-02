#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/VirtualShadowClipmap.h>
#include <Renderer/VirtualShadowProjection.h>
#include <Renderer/VirtualShadowSettings.h>

namespace rocks::render {

struct RenderLightDesc;

// 모든 화면이 함께 쓰는 맵(지역 광원)의 화면 번호다.
inline constexpr uint32 VirtualShadowAllViews = NumericLimits<uint32>::Max();

// 이번 프레임에 읽지 않는 광원의 페이지를 이만큼의 프레임 동안 남겨 둔다.
inline constexpr uint32 VirtualShadowIdleLightFrames = 10;

// 광원이 멈춘 뒤 움직임(VirtualShadowMapList::Movement)이 1에서 0이 될 때까지의 프레임 수다(UE
// r.Shadow.Scene.LightActiveFrameCount).
inline constexpr uint32 VirtualShadowMovementFrames = 10;

// 광원이 쉬지 않고 이만큼의 프레임째 바뀌면 정적 층을 쓰지 않는다. 캐시할 것이 없다.
inline constexpr uint32 VirtualShadowUncachedChanges = 3;

// 이번 프레임의 맵 하나다(Docs/Design/VirtualShadows 2.4절). 자리는 모두 uint 단위다.
struct VirtualShadowMap {
    VirtualShadowProjection projection;
    // 방향광의 단계다. 지역 광원이면 clipmap이 거짓이고 level은 쓰지 않는다.
    bool clipmap = false;
    int32 level = 0;
    // 지역 광원의 감쇠 반경(cm)이다.
    double radius = 0.0;
    // 지역 광원의 맵이 갖는 가장 또렷한 mip이다. 방향광은 0이다.
    uint32 firstMip = 0;
    // 방향광: 다음 단계의 페이지 = (이 단계의 페이지 >> 1) + nextOffset. stepsLeft는 뒤에 남은 단계
    // 수다.
    IntVec2 nextOffset;
    uint32 stepsLeft = 0;
    // 이 맵을 쓰는 화면이다.
    uint32 view = VirtualShadowAllViews;
    // 화소가 읽을 단계나 mip을 고르는 치우침이다(SetDetailBias).
    double detailBias = 0.0;
    // 끄는 거리의 제곱이 이보다 작은 물체는 WPO 없이 그린다(SetWorldOffsetShift). 0이면
    // 카메라까지의 거리로 끈다.
    double worldOffsetRange = 0.0;
    // 동적 층에 그리는 물체의 먼 끝의 깊이다(SetDynamicDepthEnd). 0이면 맵의 깊이 범위가 끝이다.
    double dynamicDepthEnd = 0.0;
    // 화면 화소로 페이지를 요청하지 않는다(SetCoarseOnly).
    bool coarseOnly = false;
    // 거짓이면 모든 물체를 읽는 층(동적 층)에 바로 그린다. 쉬지 않고 움직이는 광원이다.
    bool usesStaticLayer = true;
    // 바뀐 물체와 늘 변하는 물체를 바로 다시 그리지 않는다(IsFrozen). 두 층은 함께만 유효하다.
    bool frozen = false;
    // 이번 프레임에 아무 화면도 읽지 않는다(KeepIdle). 페이지를 요청하지도 그리지도 않고, 바뀐
    // 물체가 버리게 하는 것만 받는다. view는 VirtualShadowAllViews다.
    bool idle = false;
    // 방향광의 각반지름의 sin이다(VirtualShadowSourceSine). 받는 곳 mask를 켜는 폭을 정한다.
    double sourceSine = 0.0;
    // 페이지 표, 플래그 피라미드, 받는 곳 mask 피라미드의 시작 자리다. mask가 없으면
    // VirtualShadowNone이다.
    uint32 table = 0;
    uint32 pageFlags = 0;
    uint32 mask = 0;
};

// 지난 프레임의 맵 번호를 지금 것으로 옮기는 항목이다. map이 VirtualShadowNone이면 그 맵의 페이지를
// 놓는다.
struct VirtualShadowMapRemap {
    uint32 map = 0;
    IntVec2 shift;
};

// 이번 표를 만들기 전에 도는 pass가 지난 프레임의 표에서 방향광을 읽는 방법이다
// (Docs/Design/VirtualShadows 8.4절).
struct VirtualShadowPreviousMaps {
    // 지난 표에서의 첫 맵 번호다(FirstReadMap과 같은 셈). 지난 프레임에 이 화면이 이 광원을 읽지
    // 않았으면 VirtualShadowNone이다.
    uint32 firstReadMap = NumericLimits<uint32>::Max();
    // 지난 표의 끝에 있는 맵 자료의 원점을 잰 카메라다.
    Vec3d camera;
    // 이번 프레임의 첫 화면이 페이지를 새로 준 뒤에도 거친 페이지의 내용이 그대로인가다. 첫
    // 화면보다 먼저 읽을 때는 보지 않는다. 그 뒤에 읽는 화면은 참일 때만 읽는다.
    bool survivesFirstRun = false;

    bool IsNone() const noexcept {
        return firstReadMap == NumericLimits<uint32>::Max();
    }
};

// 지난 프레임의 목록에 있지만 이번에 더하지 않은 광원이다(VirtualShadowMapList::FindMissing).
struct VirtualShadowMissingLight {
    uint64 lightKey = 0;
    // 방향광은 그것을 읽던 화면의 key, 지역 광원은 0이다.
    uint64 viewKey = 0;
    // 목록이 KeepIdle에서 다시 찾는 번호다.
    uint32 previous = 0;
};

// 한 프레임의 가상 그림자 맵을 모으고 번호와 버퍼의 자리를 정한다. 광원(방향광은 광원과 화면)마다
// 지난 프레임의 투영을 기억해, 내용을 이어 쓸 수 있는 맵이면 페이지를 옮길 방법을 낸다(4.2절).
//
// 사용 예(프레임마다):
//   maps.Begin(settings);
//   const uint32 lamp = maps.AddLocalLight(lampKey, lampDesc, finestMip, distance).Value();
//   const uint32 sun = maps.AddClipmap(sunKey, viewIndex, viewKey, sunDesc, camera).Value();
//   (void)maps.FindMissing(missing);                    // 화면을 벗어난 광원이다
//   for (const VirtualShadowMissingLight& light : missing) {
//       ... 장면에 살아 있으면 maps.KeepIdle(light, desc) ...
//   }
//   if (auto done = maps.Finish(); !done) { ... }
//   const uint32 firstSunMap = maps.FirstMap(sun);
//
// 지역 광원을 모두 더한 뒤에 방향광을 더한다. 같은 광원(방향광은 광원과 화면)을 한 프레임에 두 번
// 더하지 않는다. 더하지 않고 KeepIdle도 부르지 않은 광원의 기억은 그 프레임에 사라진다.
//
// 광원이 얼마나 자주 바뀌는지도 센다(9.5절). 바뀌었다는 것은 지역 광원은 종류, 위치, 방향, 원뿔,
// 반경, 조명 채널이고 방향광은 방향과 조명 채널이다. 쉬지 않고 바뀌는 광원의 맵은 usesStaticLayer가
// 거짓이다.
//
// 화면에서 아주 작아 마지막 mip만 읽는 지역 광원은 물체의 변화를 미룬다(13.4절). 미룬 것이 있는
// 광원은 프레임마다 VirtualShadowSettings::maxSmallLightUpdates개씩, 오래 밀린 것부터 새로 그린다.
//
// 사용 예(Finish 뒤):
//   if (maps.Redraws(light)) { ... 그 광원의 두 층을 모두 버린다 ... }
//   if (maps.IsFrozen(light) && 바뀐 물체가 닿는다) { maps.Defer(light); }
//   if (늘 변하는 물체가 닿는다) { maps.Defer(light); }
//
// 오류가 나면 그 프레임의 목록은 쓰지 않는다. 다음 Begin부터 다시 쓸 수 있고 지난 페이지는 모두
// 놓인다.
//
// 스레드: 한 스레드에서 쓴다.
class VirtualShadowMapList {
public:
    ROCKS_RENDERER_API explicit VirtualShadowMapList(Allocator& allocator) noexcept;
    VirtualShadowMapList(const VirtualShadowMapList&) = delete;
    VirtualShadowMapList& operator=(const VirtualShadowMapList&) = delete;

    ROCKS_RENDERER_API void Begin(const VirtualShadowSettings& settings) noexcept;

    // 광원의 최근 움직임이다: 지난 프레임과 달라졌으면 1이고, 그 뒤 VirtualShadowMovementFrames
    // 동안 0까지 준다. 목록에 없던 광원은 0이다. 해상도 치우침(VirtualShadowSettingBias)이 쓴다.
    // Begin과, 그 광원을 더하기 사이에 부른다. viewKey는 지역 광원이면 0이다.
    ROCKS_RENDERER_API double Movement(uint64 lightKey, uint64 viewKey,
                                       const RenderLightDesc& light) const noexcept;

    // 지역 광원 하나를 더하고 목록에서의 번호를 준다. finestMip은 화면들이 읽을 수 있는 가장
    // 또렷한 mip(VirtualShadowFinestMip의 최솟값)이고 distance는 가장 가까운 카메라까지의
    // 거리(cm)다. poolBias는 finestMip 가운데 풀이 차서 성기게 한
    // 몫(VirtualShadowPoolPressure::Bias) 이다. 이 몫 때문에 마지막 mip만 읽게 된 광원의 변화는
    // 미루지 않는다. 오류: 방향광이거나 방향광 뒤에 더하면 InvalidArgument, 할당 실패면
    // OutOfMemory다.
    ROCKS_RENDERER_API Result<uint32> AddLocalLight(uint64 lightKey, const RenderLightDesc& light,
                                                    double finestMip, double distance,
                                                    double poolBias = 0.0) noexcept;

    // 방향광 하나를 화면 view의 clipmap으로 더하고 목록에서의 번호를 준다. viewKey는 프레임이
    // 바뀌어도 같은 화면을 가리키는 값이다. 오류: 방향광이 아니면 InvalidArgument, 할당 실패면
    // OutOfMemory다.
    ROCKS_RENDERER_API Result<uint32> AddClipmap(uint64 lightKey, uint32 view, uint64 viewKey,
                                                 const RenderLightDesc& light,
                                                 const Vec3d& camera) noexcept;

    // 화소가 단계나 mip을 고를 때 더할 치우침이다(0이 기본). light는 Add가 준 번호다. 원근 화면의
    // 방향광은 VirtualShadowClipmapBias, 지역 광원은 설정 + 전역의 합이다. 직교 화면의 방향광은
    // 설정 + 화면 + 전역의 합이고, 셰이더가 그 값의 내림과 점을 담는 단계 가운데 성긴 쪽을 쓴다.
    ROCKS_RENDERER_API void SetDetailBias(uint32 light, double bias) noexcept;

    // 원근 화면의 방향광에서 WPO를 거리로 끄는 물체의 층을 단계마다 정한다(9.7절). light는
    // AddClipmap이 준 번호, shift는 VirtualShadowWorldOffsetShift다. 부르지 않으면 이런 물체는 늘
    // 동적 층에 그린다.
    ROCKS_RENDERER_API void SetWorldOffsetShift(uint32 light, int32 shift) noexcept;

    // 방향광의 단계마다, 그 단계를 읽는 표면들보다 광원에서 먼 물체를 동적 층에 그리지 않게
    // 한다(VirtualShadowDynamicDepthEnd). light는 AddClipmap이 준 번호다. bias는 원근 화면이면
    // SetDetailBias에 준 값, 직교 화면이면 0이다. 부르지 않으면 깊이로 거르지 않는다.
    ROCKS_RENDERER_API void SetDynamicDepthEnd(uint32 light, double bias) noexcept;

    // 화면이 이 광원의 그림자를 맵에서 읽지 않는다(광선 추적 그림자). 안개와 반투명이 읽을 거친
    // 페이지만 둔다.
    ROCKS_RENDERER_API void SetCoarseOnly(uint32 light) noexcept;

    // 이 프레임에 마지막으로 그리는 화면의 카메라다. 표의 끝에는 그 화면의 맵 자료가 남고, 다음
    // 프레임의 Previous가 이 값을 준다. 화면이 있으면 Finish 전에 부른다.
    ROCKS_RENDERER_API void SetLastCamera(const Vec3d& camera) noexcept;

    // 지난 목록에 있지만 이번에 더하지 않은 광원을 out 끝에 더한다. 쓸 광원을 모두 더한 뒤에
    // 부른다. 오류: 할당 실패면 OutOfMemory다.
    ROCKS_RENDERER_API Result<void>
    FindMissing(Array<VirtualShadowMissingLight>& out) const noexcept;

    // 더하지 않은 광원을 쉬는 광원으로 남긴다. 곧 다시 보일 때 그려 둔 페이지를 이어 쓴다. light는
    // 그 광원의 지금 값이다. VirtualShadowIdleLightFrames보다 오래 쉬었거나, 광원이 바뀌었거나,
    // 정적 층을 쓰지 않던 광원이거나, 미룬 변화가 있으면(Defer) 남기지 않고 거짓을 준다. 오류:
    // Finish 뒤에 부르면 InvalidArgument, 할당 실패면 OutOfMemory다.
    ROCKS_RENDERER_API Result<bool> KeepIdle(const VirtualShadowMissingLight& missing,
                                             const RenderLightDesc& light) noexcept;

    // 번호와 자리를 정한다. 쉬는 광원은 더한 광원의 뒤에 온다. 표가 상한을 넘으면 오래 쉰 광원부터
    // 놓고, 그래도 넘으면 먼 광원부터 성기게 한다.
    ROCKS_RENDERER_API Result<void> Finish() noexcept;

    // 아래는 Finish 뒤에 읽는다. light는 Add가 준 번호이고, 그 뒤 LightCount까지의 번호는 쉬는
    // 광원이다. 방향광은 단계마다, 지역 광원은 면마다 맵 하나가 이어진다.
    uint32 LightCount() const noexcept {
        return static_cast<uint32>(lights_.Size());
    }

    // 방향광은 그것을 읽는(쉬면 읽던) 화면의 key, 지역 광원은 0이다.
    ROCKS_RENDERER_API uint64 ViewKey(uint32 light) const noexcept;
    ROCKS_RENDERER_API uint32 FirstMap(uint32 light) const noexcept;
    ROCKS_RENDERER_API uint32 MapCount(uint32 light) const noexcept;
    // 그림자를 읽는 셰이더에 주는 첫 맵 번호다. 그 셰이더들은 맵 자료를 페이지 표의 끝에서 읽으므로
    // (Docs/Design/VirtualShadows 8.3절) 번호가 표의 크기만큼 뒤에서 시작한다. 페이지를 관리하고
    // 그리는 pass에는 FirstMap을 쓴다.
    //
    // 사용 예:
    //   cells[ForwardLightShadowRow].y = ForwardLightVirtualShadowValue(maps.FirstReadMap(light));
    ROCKS_RENDERER_API uint32 FirstReadMap(uint32 light) const noexcept;
    // 물체의 변화를 미루는 광원인가다. 바뀐 물체의 상자로 페이지를 버리지 않는다. 다만 빠진 물체를
    // 채우는 상자(VirtualShadowChange::fillsHole)로는 버린다.
    ROCKS_RENDERER_API bool IsFrozen(uint32 light) const noexcept;
    // 미룬 변화를 이번에 그리는 광원인가다. 차례가 왔거나 더는 작지 않다. 페이지는 그대로 두고 두
    // 층의 내용을 모두 버려야 한다.
    ROCKS_RENDERER_API bool Redraws(uint32 light) const noexcept;
    // 이 광원에 아직 그리지 않은 변화가 있다. 처음 부른 프레임이 차례의 기준이다. 아주 작지 않은
    // 광원은 변화를 미루지 않으므로 무동작이다.
    ROCKS_RENDERER_API void Defer(uint32 light) noexcept;
    // 아직 그리지 않은 변화가 있는 광원의 수다. 0이면 모든 그림자가 지금의 장면과 같다.
    ROCKS_RENDERER_API uint32 DeferredLights() const noexcept;

    // 화면에서 아주 작아 물체의 변화를 미룰 수 있는 광원의 수다. 쉬는 광원은 들지 않는다.
    ROCKS_RENDERER_API uint32 SmallLights() const noexcept;

    // 방향광이 지난 프레임의 표에서 갖던 맵이다. 지역 광원은 늘 없음이다.
    //
    // 사용 예(화면 number의 앞쪽 pass):
    //   const VirtualShadowPreviousMaps previous = maps.Previous(sun);
    //   if (!previous.IsNone() && (number == 0 || previous.survivesFirstRun)) {
    //       const Vec3d mapOffset = shaderOrigin - previous.camera;
    //   }
    ROCKS_RENDERER_API VirtualShadowPreviousMaps Previous(uint32 light) const noexcept;

    Span<const VirtualShadowMap> Maps() const noexcept {
        return maps_.View();
    }

    // 표의 묶음(64칸)마다의 맵 번호다.
    Span<const uint32> Blocks() const noexcept {
        return blocks_.View();
    }

    // 지난 프레임의 맵 번호마다의 항목이다.
    Span<const VirtualShadowMapRemap> Remaps() const noexcept {
        return remaps_.View();
    }

    // 플래그 버퍼(페이지 사각형, 플래그, mask)의 uint 수다.
    uint32 FlagWords() const noexcept {
        return flagWords_;
    }

    // 표의 상한에 맞추려고 성기게 한 지역 광원의 수다.
    uint32 LoweredLights() const noexcept {
        return loweredLights_;
    }

    // Finish가 성공할 때마다 하나씩 는다. Remaps는 바로 앞 번호의 맵에서 옮기는 표다.
    uint64 Serial() const noexcept {
        return serial_;
    }

    // 기억을 모두 버린다. 다음 프레임은 지난 페이지를 하나도 쓰지 않는다.
    ROCKS_RENDERER_API void Reset() noexcept;

private:
    // 지난 목록에 없다는 번호다.
    static constexpr uint32 NoLight = NumericLimits<uint32>::Max();

    // 광원 하나의 상태다. 다음 프레임이 지난 상태로 읽는다.
    struct Light {
        uint64 key = 0;
        uint64 viewKey = 0;
        uint32 view = VirtualShadowAllViews;
        bool clipmap = false;
        uint32 kind = 0;
        uint32 channels = 0;
        uint32 firstMap = 0;
        uint32 mapCount = 0;
        // 지역 광원: 원하는 가장 또렷한 mip, 상한에 맞춘 뒤의 값, 카메라까지의 거리다.
        uint32 wantedMip = 0;
        uint32 firstMip = 0;
        double distance = 0.0;
        // 지역 광원이 닿는 반경이다. 밖의 물체는 그리지 않으므로 넓어지면 옛 페이지를 못 쓴다.
        double radius = 0.0;
        // 지역 광원: 풀이 차지 않았다면 원했을 가장 또렷한 mip이다. 방향광은 0이라 작은 광원이 되지
        // 않는다.
        uint32 naturalMip = 0;
        // 아직 그리지 않은 변화가 처음 생긴 serial_이다. 0이면 없다.
        uint64 deferredSince = 0;
        // 이번 프레임에 물체의 변화를 미루는가, 미룬 것을 그리는가다. 미루는가는 Finish가 정한다.
        bool frozen = false;
        bool redraws = false;
        VirtualShadowProjection projection;
        // 방향광: clipmaps_에서 단계들이 시작하는 자리와, 그 화면의 카메라다.
        uint32 firstLevel = 0;
        Vec3d camera;
        // 방향광이 받는 곳 mask를 쓰는가다.
        bool usesMask = false;
        // previousLights_에서 같은 광원의 번호다.
        uint32 previous = NoLight;
        // 쉬지 않고 이어서 바뀐 프레임 수, 마지막으로 바뀐 뒤의 프레임 수(상한까지), 쉰 프레임
        // 수다.
        uint32 changes = 0;
        uint32 stillFrames = VirtualShadowMovementFrames;
        uint32 idleFrames = 0;

        bool UsesStaticLayer() const noexcept {
            return changes < VirtualShadowUncachedChanges;
        }

        // 화면이 읽는 아주 작은 지역 광원인가다.
        bool IsSmall() const noexcept;
    };

    // 종류, 채널, 반경, 투영만 채운다. 방향광의 투영은 축만 뜻이 있다.
    static Light Describe(const RenderLightDesc& light) noexcept;
    static bool IsSameLight(const Light& a, const Light& b) noexcept;
    static uint64 TableBytes(const Light& light) noexcept;
    // hint는 먼저 볼 자리다. 없으면 NoLight다.
    uint32 FindPrevious(uint64 key, uint64 viewKey, bool clipmap, usize hint) const noexcept;
    // 지난 상태를 이어받아 세는 값을 채운다.
    void Continue(Light& light, uint32 previous) const noexcept;
    // 상한에 드는 만큼의 쉬는 광원을 목록의 끝에 놓는다. usedBytes는 더한 광원들의 몫이고 쉬는
    // 광원의 몫을 더해 돌려준다.
    Result<uint64> AppendIdleLights(uint64 usedBytes) noexcept;
    uint32 FirstReadMapOf(const Light& light, uint32 blockCount) const noexcept;
    // 지난 거친 페이지가 모두 이번 맵으로 옮겨 가는가다.
    bool KeepsCoarsePages(const Light& previous) const noexcept;
    // 이번 프레임에 변화를 미룰 광원과, 미룬 것을 그릴 광원을 정한다.
    Result<void> SelectFrozenLights() noexcept;
    Result<void> AssignMaps() noexcept;
    void RemapLight(usize index) noexcept;

    VirtualShadowSettings settings_;
    Array<Light> lights_;
    Array<VirtualShadowClipmapLevel> clipmaps_;
    Array<Light> previousLights_;
    Array<VirtualShadowClipmapLevel> previousClipmaps_;
    // 이번에 남길 쉬는 광원이다. Finish가 lights_로 옮긴다.
    Array<Light> idleLights_;
    Array<VirtualShadowMap> maps_;
    Array<VirtualShadowMap> previousMaps_;
    Array<uint32> blocks_;
    Array<VirtualShadowMapRemap> remaps_;
    uint32 previousBlockCount_ = 0;
    Vec3d lastCamera_;
    Vec3d previousLastCamera_;
    uint32 flagWords_ = 0;
    uint32 loweredLights_ = 0;
    uint64 serial_ = 0;
    bool finished_ = false;
};

} // namespace rocks::render
