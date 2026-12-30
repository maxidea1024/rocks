#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/GlobalDistanceFieldSettings.h>

namespace rocks::render {

// 후처리 볼륨이 정하지 않을 때의 장면 시야 거리(cm)다(UE LumenSceneViewDistance).
inline constexpr double DefaultGlobalDistanceFieldViewDistance = 20000.0;

inline constexpr uint32 MaxGlobalDistanceFieldClipmaps = 6;

// 합쳐 두는 층이다. Full이 읽는 쪽이 쓰는 층이고, 층을 나누면 Static에 없는 것만 따로 담는다.
enum class GlobalDistanceFieldLayer : uint8 {
    Static,
    Full
};
inline constexpr uint32 GlobalDistanceFieldLayerCount = 2;

// 자원의 크기를 정하는 값이다. 같으면 자원을 그대로 쓴다.
struct ROCKS_RENDERER_API GlobalDistanceFieldLayout {
    uint32 clipmapCount = 0;
    uint32 pagesPerAxis = 0;
    // 1(Full만) 또는 2다.
    uint32 layers = 0;
    // atlas의 깊이(page 단위)다.
    uint32 atlasSlices = 0;
    uint32 mipFactor = 0;
    uint32 mipResolution = 0;
    double baseExtent = 0.0;
    // page마다 가까운 객체를 적은 격자를 둔다(37.5j절 3).
    bool objectGrid = false;

    bool operator==(const GlobalDistanceFieldLayout&) const noexcept = default;

    // 축마다 voxel 수다.
    uint32 Resolution() const noexcept;
    uint32 PagesPerClipmap() const noexcept;
    // 축마다 cull 칸 수다.
    uint32 CellsPerAxis() const noexcept;
    uint32 AtlasPages() const noexcept;

    // clipmap의 반 크기와, voxel·page 하나의 크기, 영향 반경(cm)이다.
    double Extent(uint32 clipmap) const noexcept;
    double VoxelSize(uint32 clipmap) const noexcept;
    double PageSize(uint32 clipmap) const noexcept;
    double InfluenceRadius(uint32 clipmap) const noexcept;
    // page를 읽는 mip 값(부호화한 값)의 상한이다(UE MipTransition): mip이 이보다 멀다고 하면 page를
    // 읽지 않는다.
    double MipTransition() const noexcept;
};

// 설정과 장면 시야 거리로 배치를 정한다(범위 밖의 설정은 자른다).
ROCKS_RENDERER_API GlobalDistanceFieldLayout MakeGlobalDistanceFieldLayout(
    const GlobalDistanceFieldSettings& settings, double viewDistance) noexcept;

// updateIndex번째 갱신에서 이 clipmap을 갱신하는가다. 0번에 가까울수록 자주 갱신한다.
ROCKS_RENDERER_API bool IsGlobalDistanceFieldClipmapScheduled(uint32 clipmap, uint32 clipmapCount,
                                                              uint32 updateIndex,
                                                              uint32 updatesPerFrame) noexcept;

// 갱신할 world 상자다. 바뀐 객체의 상자는 이미 영향 반경만큼 넓혔다.
struct GlobalDistanceFieldUpdateBox {
    Vec3d center;
    Vec3d extent;
};

// 장면 적용 하나에서 바뀐 것이다.
struct GlobalDistanceFieldChanges {
    // 객체가 더해지거나 빠지거나 움직인 자리다(움직이지 않는 객체, 움직일 수 있는 객체).
    Span<const Box<double>> staticBounds;
    Span<const Box<double>> movingBounds;
    // 메시 거리장의 고운 mip이 올라온 객체다. 가까운 clipmap 둘만 다시 합친다.
    Span<const Box<double>> refinedStaticBounds;
    Span<const Box<double>> refinedMovingBounds;
    // 무엇이 바뀌었는지 모른다(refinedAll은 가까운 clipmap 둘만이다).
    bool all = false;
    bool refinedAll = false;
};

// 갱신 하나의 view다.
struct GlobalDistanceFieldView {
    Vec3d origin;
    double deltaSeconds = 0.0;
    // 카메라가 이어지지 않는다(민 거리를 버린다).
    bool cut = false;
    double viewDistance = DefaultGlobalDistanceFieldViewDistance;
    // 장면 세부 배율이다. 크면 더 작은 메시도 넣는다.
    double detail = 1.0;
    // 맞은 표면의 객체를 찾아야 한다(GlobalDistanceFieldLayout::objectGrid).
    bool objectGrid = false;
};

// clipmap 하나의 지금 자리다.
struct GlobalDistanceFieldClipmap {
    // page 크기의 배수인 중심이다.
    Vec3d center;
    // page p의 표 자리는 축마다 (p + scroll) mod page 수다.
    uint32 scroll[3] = {};
    // 이번 갱신에서 다시 만드는 상자다(층마다). 비어 있으면 그 층은 그대로다.
    uint32 firstBox[GlobalDistanceFieldLayerCount] = {};
    uint32 boxCount[GlobalDistanceFieldLayerCount] = {};
    // 넣는 객체의 최소 반지름(cm)이다.
    double minObjectRadius = 0.0;
};

// view 하나의 전역 거리장 상태다(Docs/Design/Renderer 37.5c절 3.1 — UE
// UpdateGlobalDistanceFieldVolume). 장치 없는 CPU 상태 기계다. 어느 clipmap의 어느 상자를 다시
// 만들지 정한다.
//
// 사용 예(렌더 lane):
//   clipmaps.AddChanges(changes);                 // 장면 적용마다(view를 그리지 않아도)
//   (void)clipmaps.Update(settings, view);        // 그 view를 그리는 프레임마다 한 번
//   for (...) { clipmaps.Clipmap(i); clipmaps.Boxes(i, layer); }
//   clipmaps.MarkBuilt();                         // 상자를 모두 만든 뒤. 부르지 않으면 다음
//   Update가 reset clipmaps.Invalidate();                        // GPU 자원을 잃었을 때 — 다음
//   Update가 reset
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API GlobalDistanceFieldClipmaps {
public:
    explicit GlobalDistanceFieldClipmaps(Allocator& allocator) noexcept;
    GlobalDistanceFieldClipmaps(const GlobalDistanceFieldClipmaps&) = delete;
    GlobalDistanceFieldClipmaps& operator=(const GlobalDistanceFieldClipmaps&) = delete;

    // 바뀐 상자를 clipmap마다 쌓는다. 그 clipmap이 갱신될 때 쓴다. 너무 많거나 할당에 실패하면
    // 그 clipmap 전체를 갱신하도록 표시한다.
    void AddChanges(const GlobalDistanceFieldChanges& changes) noexcept;

    // 한 프레임을 진행한다: 갱신할 clipmap을 고르고, 카메라를 따라 옮기고, 갱신 상자를 낸다.
    // 원점이 유한하지 않으면 아무것도 갱신하지 않는다. 오류: 할당 실패(다음 Update가 reset한다).
    Result<void> Update(const GlobalDistanceFieldSettings& settings,
                        const GlobalDistanceFieldView& view) noexcept;

    // 마지막 Update가 낸 상자를 모두 만들었다.
    void MarkBuilt() noexcept {
        built_ = true;
    }

    // 만든 것을 모두 잃었다.
    void Invalidate() noexcept;

    // 이번 갱신이 page를 모두 비우고 다시 시작하는가다.
    bool Resets() const noexcept {
        return resets_;
    }

    // clipmap들의 자리가 정해졌는가다(Update가 한 번 성공했다).
    bool IsValid() const noexcept {
        return valid_;
    }

    const GlobalDistanceFieldLayout& Layout() const noexcept {
        return layout_;
    }

    uint32 ClipmapCount() const noexcept {
        return layout_.clipmapCount;
    }

    const GlobalDistanceFieldClipmap& Clipmap(uint32 clipmap) const noexcept {
        return states_[clipmap].placed;
    }

    // 빠른 카메라에서 민 원점이다(가장 큰 clipmap의 것 — UE GetGlobalDistanceFieldViewOrigin). 한
    // 번도 갱신하지 않았으면 origin 그대로다.
    Vec3d PushedOrigin(const Vec3d& origin) const noexcept {
        return valid_ ? ClipmapOrigin(layout_.clipmapCount - 1, origin) : origin;
    }

    Span<const GlobalDistanceFieldUpdateBox> Boxes(uint32 clipmap,
                                                   GlobalDistanceFieldLayer layer) const noexcept;

private:
    struct State {
        explicit State(Allocator& allocator) noexcept
            : pending{Array<Box<double>>(allocator), Array<Box<double>>(allocator)} {
        }

        GlobalDistanceFieldClipmap placed;
        // 지금 자리와, 마지막으로 비운 때의 자리(page 단위)다.
        int64 grid[3] = {};
        int64 resetGrid[3] = {};
        // 갱신을 기다리는 바뀐 상자다(움직이지 않는 객체, 움직일 수 있는 객체).
        Array<Box<double>> pending[GlobalDistanceFieldLayerCount];
        bool pendingAll[GlobalDistanceFieldLayerCount] = {};
    };

    void AddPending(uint32 clipmap, uint32 kind, Span<const Box<double>> bounds) noexcept;
    Vec3d ClipmapOrigin(uint32 clipmap, const Vec3d& origin) const noexcept;
    Result<void> UpdateClipmap(uint32 clipmap, const Vec3d& origin, bool partial) noexcept;
    // 옮긴 자리에서 새로 드러난 판을 넣는다. 전체가 드러났으면 거짓이다.
    Result<bool> AddRevealedSlabs(uint32 clipmap, const int64 (&moved)[3]) noexcept;
    Result<void> AddPendingBoxes(uint32 clipmap, uint32 kind) noexcept;

    State states_[MaxGlobalDistanceFieldClipmaps];
    // 이번 갱신의 상자다. clipmap이 자기 구간을 갖는다.
    Array<GlobalDistanceFieldUpdateBox> boxes_;
    GlobalDistanceFieldLayout layout_;
    uint32 updateIndex_ = 0;
    // 빠른 카메라에서 원점을 민 거리와 직전 원점이다.
    Vec3d cameraOffset_;
    Vec3d previousOrigin_;
    bool pushesCamera_ = false;
    double radiusScale_[2] = {};
    bool valid_ = false;
    bool resets_ = false;
    // 마지막 Update의 상자를 만들었는가다.
    bool built_ = false;
};

} // namespace rocks::render
