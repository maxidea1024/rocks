#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// VoxelConeTracing(SVOTI 형태 동적 GI)의 설정과 sparse brick
// clipmap이다(Docs/Design/Renderer 36.2절 VC1 — CRYENGINE SVOTI의 16³ brick·거리 LOD·프레임당 brick
// 갱신 예산을 카메라 중심 clipmap 단계로 옮긴다). 단계 k의 voxel 크기는 최소 voxel × 2^k, 페이지는
// brick 하나(16³ voxel)이고 단계마다 P³ 페이지가 카메라를 둘러싼다. 장면 물체 경계와 겹친 페이지만
// brick을 받는다(sparse). 카메라가 움직이면 페이지 단위로 scroll해 새로 들어온 페이지만 다시
// voxel화한다.
//
// 사용 예(렌더러 프레임마다):
//   clipmap.Update(cameraLocation, occupiedBounds);      // scroll·점유·dirty
//   clipmap.MarkDirty(changedMin, changedMax);           // 인스턴스 변경 영역
//   clipmap.TakeUpdates(settings.brickUpdatesPerFrame, updates);  // 이번 프레임에 voxel화할 페이지
namespace rocks::render {

// brick 한 변의 voxel 수(CE VOX_BRICK_TEXRES 16)다.
inline constexpr uint32 VoxelBrickSize = 16;

// 설정이다(CVar render.voxel_gi.* — 단위 cm, 기본은 CE 기본을 Rocks 단위로 옮긴 값, 36.2절).
struct VoxelConeTracingSettings {
    // 0 = AO + 하늘 차폐, 1 = 확산 GI, 2 = 확산 + 반사(CE IntegrationMode — 권장 0).
    uint32 integrationMode = 0;
    uint32 bounces = 1;
    float coneMaxLength = 1200.0f;
    // 단계 0 voxel 크기(CE MinNodeSize 8 m ÷ 16)다.
    float minVoxelSize = 50.0f;
    uint32 levels = 4;
    uint32 pagesPerAxis = 8;
    // brick atlas 한 변(texel — 128·256, CE e_svoVoxelPoolResolution)이다.
    uint32 brickPoolResolution = 128;
    uint32 brickUpdatesPerFrame = 8;
    float injectionMultiplier = 1.0f;
    float emissiveMultiplier = 4.0f;
    float skyColorMultiplier = 1.0f;
    float specularAmplifier = 1.0f;
    float diffuseBias = 0.05f;
    float ssaoAmount = 0.7f;
};

// 설정이 쓸 수 있는가다(단계 1–8, 페이지 2–32 짝수, pool 128·256, 크기·길이 양수 유한, 모드 0–2,
// bounce 0–3). 오류 문구(영어) 또는 nullptr.
ROCKS_RENDERER_API const char*
ValidateVoxelConeTracingSettings(const VoxelConeTracingSettings& settings) noexcept;

// brick atlas의 brick 수((pool / 16)³)와 단계 voxel·페이지 크기(cm)다.
ROCKS_RENDERER_API uint32 VoxelBrickCapacity(const VoxelConeTracingSettings& settings) noexcept;
ROCKS_RENDERER_API double VoxelSizeOfLevel(const VoxelConeTracingSettings& settings,
                                           uint32 level) noexcept;
ROCKS_RENDERER_API double VoxelPageSizeOfLevel(const VoxelConeTracingSettings& settings,
                                               uint32 level) noexcept;

// world 위치가 든 단계 페이지 좌표(floor(위치 ÷ 페이지 크기))다.
ROCKS_RENDERER_API IntVec3 VoxelPageOf(const VoxelConeTracingSettings& settings, uint32 level,
                                       const Vec3d& position) noexcept;

// 점유 경계(world 축 정렬 상자)다.
struct VoxelBounds {
    Vec3d min;
    Vec3d max;
};

// 이번 프레임에 voxel화할 페이지다(단계, world 페이지 좌표, atlas brick 번호).
struct VoxelPageUpdate {
    uint32 level = 0;
    IntVec3 page;
    uint32 brick = 0;
};

// 없는 brick 표지다.
inline constexpr uint32 VoxelNoBrick = 0xFFFF'FFFFu;

class ROCKS_RENDERER_API VoxelClipmap {
public:
    explicit VoxelClipmap(Allocator& allocator) noexcept;

    // 설정으로 페이지 표·brick free list를 만든다(모든 페이지 비움 — 다음 Update가 다시 채운다).
    // 오류: 설정이 쓸 수 없으면 InvalidArgument, 할당 실패.
    Result<void> Configure(const VoxelConeTracingSettings& settings) noexcept;

    // 카메라로 단계마다 창(카메라 페이지 중심 P³)을 옮기고, 창을 떠난 페이지의 brick을 돌려주고,
    // 점유 경계와 겹치는 페이지를 점유로 표시한다(새로 점유된 페이지는 dirty, 점유가 풀린 페이지는
    // brick을 돌려준다).
    void Update(const Vec3d& camera, Span<const VoxelBounds> occupied) noexcept;

    // 상자와 겹친 창 안 점유 페이지를 dirty로 둔다(인스턴스 추가·삭제·변환 — 옛·새 경계 둘 다).
    void MarkDirty(const Vec3d& min, const Vec3d& max) noexcept;

    // dirty 점유 페이지를 예산만큼 고른다(가까운 단계 먼저, 같은 단계는 카메라 페이지와 가까운 순 —
    // 체비셰프 거리, 같으면 좌표 순). brick이 없으면 free list에서 준다(모자라면 고르지 않고 남긴다
    // — BrickOverflow가 오른다). 고른 페이지는 dirty가 풀린다.
    void TakeUpdates(uint32 budget, Array<VoxelPageUpdate>& out) noexcept;

    // 단계의 창 최소 페이지 좌표(world)다.
    IntVec3 WindowOrigin(uint32 level) const noexcept;
    // world 페이지의 brick(없으면 VoxelNoBrick)과 상태다(창 밖이면 없음).
    uint32 BrickOf(uint32 level, const IntVec3& page) const noexcept;
    bool IsOccupied(uint32 level, const IntVec3& page) const noexcept;
    bool IsDirty(uint32 level, const IntVec3& page) const noexcept;
    uint32 FreeBrickCount() const noexcept;
    // brick이 모자라 고르지 못한 누적 수다.
    uint64 BrickOverflow() const noexcept {
        return brickOverflow_;
    }

    const VoxelConeTracingSettings& Settings() const noexcept {
        return settings_;
    }

private:
    struct Page {
        IntVec3 page;
        uint32 brick = VoxelNoBrick;
        bool live = false;
        bool occupied = false;
        bool dirty = false;
    };

    usize SlotOf(uint32 level, const IntVec3& page) const noexcept;
    bool InWindow(uint32 level, const IntVec3& page) const noexcept;
    void ReleasePage(Page& page) noexcept;

    VoxelConeTracingSettings settings_;
    Array<Page> pages_;
    Array<IntVec3> origins_;
    Array<uint32> freeBricks_;
    Array<uint8> occupiedScratch_;
    Vec3d camera_;
    bool configured_ = false;
    uint64 brickOverflow_ = 0;
};

} // namespace rocks::render
