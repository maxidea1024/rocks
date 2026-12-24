#include <Renderer/GlobalDistanceFieldClipmaps.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/GlobalDistanceFieldLayout.h>

// 전역 거리장 clipmap의 갱신 판단이다(Docs/Design/Renderer 37.5c절 3.1, UE
// GlobalDistanceField.cpp).
namespace rocks::render {

namespace {

static_assert(MaxGlobalDistanceFieldClipmaps == GlobalDistanceFieldMaxClipmaps,
              "the CPU clipmap count must match the shader layout");

// 페이지 수를 이만큼의 배수로 올린다(cull 칸이 나누어떨어진다). 축마다 40개까지다(간접 dispatch의
// 그룹 수 한도, RDD20).
constexpr uint32 MaxGlobalFieldPagesPerAxis = 40;
constexpr float MinGlobalFieldOccupancy = 0.1f;
constexpr uint32 MaxGlobalFieldMipFactor = 8;
// 이 번호부터는 mip이 올라와도 다시 합치지 않는다(UE — 먼 clipmap은 거친 mip과 차이가 없다).
constexpr uint32 GlobalFieldRefinedClipmaps = 2;
// 갱신 번호가 도는 길이다(가장 긴 주기의 배수).
constexpr uint32 GlobalFieldUpdateCycle = 128;
// 빠른 카메라에서 원점을 밀 수 있는 거리(clipmap 반 크기 대비)와, 작은 메시 기준의 배율이다.
constexpr double GlobalFieldCameraPushLimit = 0.75;
constexpr double GlobalFieldFastRadiusScale = 10.0;
constexpr double GlobalFieldFastRadiusVoxelScale = 5.0;
// 상대 좌표를 float로 옮길 때의 오차를 덮으려고 바뀐 상자를 더 넓히는 양(voxel 대비)이다.
constexpr double GlobalFieldBoxMargin = 0.01;
// 이보다 먼 원점(cm)은 page 번호를 정수로 담지 못한다.
constexpr double MaxGlobalFieldOrigin = 1.0e15;
constexpr double MinGlobalFieldDetail = 0.01;
constexpr double MaxGlobalFieldDetail = 100.0;

constexpr uint32 GlobalFieldStaticKind = 0;
constexpr uint32 GlobalFieldMovingKind = 1;

double& AxisOf(Vec3d& value, uint32 axis) noexcept {
    return axis == 0 ? value.x : axis == 1 ? value.y : value.z;
}

double AxisOf(const Vec3d& value, uint32 axis) noexcept {
    return axis == 0 ? value.x : axis == 1 ? value.y : value.z;
}

uint32 WrapGlobalFieldPage(int64 value, uint32 pages) noexcept {
    const int64 count = static_cast<int64>(pages);
    const int64 wrapped = value % count;
    return static_cast<uint32>(wrapped < 0 ? wrapped + count : wrapped);
}

bool TouchesClipmap(const Vec3d& center, const Vec3d& extent, const Vec3d& clipmapCenter,
                    double clipmapExtent) noexcept {
    for (uint32 axis = 0; axis < 3; ++axis) {
        if (math::Abs(AxisOf(center, axis) - AxisOf(clipmapCenter, axis)) >=
            AxisOf(extent, axis) + clipmapExtent) {
            return false;
        }
    }

    return true;
}

// 바뀐 상자를 영향 반경만큼 넓힌 갱신 상자다.
GlobalDistanceFieldUpdateBox ExpandedBox(const Box<double>& bounds, double influence) noexcept {
    return GlobalDistanceFieldUpdateBox{bounds.Center(),
                                        bounds.HalfExtents() + Vec3d::Splat(influence)};
}

} // namespace

uint32 GlobalDistanceFieldLayout::Resolution() const noexcept {
    return pagesPerAxis * GlobalDistanceFieldUniquePageSize;
}

uint32 GlobalDistanceFieldLayout::PagesPerClipmap() const noexcept {
    return pagesPerAxis * pagesPerAxis * pagesPerAxis;
}

uint32 GlobalDistanceFieldLayout::CellsPerAxis() const noexcept {
    return pagesPerAxis / GlobalDistanceFieldCellPages;
}

uint32 GlobalDistanceFieldLayout::AtlasPages() const noexcept {
    return atlasSlices * GlobalDistanceFieldAtlasPagesPerAxis *
           GlobalDistanceFieldAtlasPagesPerAxis;
}

double GlobalDistanceFieldLayout::Extent(uint32 clipmap) const noexcept {
    return baseExtent * static_cast<double>(1u << clipmap);
}

double GlobalDistanceFieldLayout::VoxelSize(uint32 clipmap) const noexcept {
    return 2.0 * Extent(clipmap) / Resolution();
}

double GlobalDistanceFieldLayout::PageSize(uint32 clipmap) const noexcept {
    return 2.0 * Extent(clipmap) / pagesPerAxis;
}

double GlobalDistanceFieldLayout::InfluenceRadius(uint32 clipmap) const noexcept {
    return VoxelSize(clipmap) * GlobalDistanceFieldInfluenceVoxels;
}

double GlobalDistanceFieldLayout::MipTransition() const noexcept {
    constexpr double Influence = static_cast<double>(GlobalDistanceFieldInfluenceVoxels);
    return (Influence + mipFactor / Influence) / (2.0 * Influence);
}

GlobalDistanceFieldLayout MakeGlobalDistanceFieldLayout(const GlobalDistanceFieldSettings& settings,
                                                        double viewDistance) noexcept {
    GlobalDistanceFieldLayout layout;
    constexpr uint32 Step = GlobalDistanceFieldCellPages * GlobalDistanceFieldUniquePageSize;
    const uint32 cells = (math::Min(settings.resolution, MaxGlobalFieldPagesPerAxis *
                                                             GlobalDistanceFieldUniquePageSize) +
                          Step - 1) /
                         Step;
    layout.pagesPerAxis = math::Max(cells, 1u) * GlobalDistanceFieldCellPages;
    layout.baseExtent = math::Max(static_cast<double>(settings.clipmapExtent), 1.0);

    // 시야가 멀면 clipmap을 더 둔다(UE).
    uint32 count = math::Clamp(settings.clipmaps, 1u, GlobalDistanceFieldMaxClipmaps);
    if (layout.Extent(count + 1) <= viewDistance) {
        count += 2;
    } else if (layout.Extent(count) <= viewDistance) {
        count += 1;
    }

    count += settings.fastCamera ? 1u : 0u;
    layout.clipmapCount = math::Min(count, GlobalDistanceFieldMaxClipmaps);
    layout.layers = settings.separateStatic ? 2u : 1u;
    layout.mipFactor = math::Clamp(settings.mipFactor, 1u, MaxGlobalFieldMipFactor);
    layout.mipResolution = (layout.Resolution() + layout.mipFactor - 1) / layout.mipFactor;

    constexpr double SlicePages = static_cast<double>(GlobalDistanceFieldAtlasPagesPerAxis) *
                                  GlobalDistanceFieldAtlasPagesPerAxis;
    const double pages =
        static_cast<double>(layout.PagesPerClipmap()) * layout.clipmapCount * layout.layers *
        static_cast<double>(math::Clamp(settings.occupancy, MinGlobalFieldOccupancy, 1.0f));
    layout.atlasSlices =
        math::Max(static_cast<uint32>(platform::PlatformMath::Ceil(pages / SlicePages)), 1u);
    return layout;
}

bool IsGlobalDistanceFieldClipmapScheduled(uint32 clipmap, uint32 clipmapCount, uint32 updateIndex,
                                           uint32 updatesPerFrame) noexcept {
    const uint32 everyFrame = updatesPerFrame > 0 ? updatesPerFrame - 1 : 0;
    if (clipmap < everyFrame) {
        return true;
    }

    // 나머지는 한 프레임에 하나다: 2, 4, 8 …프레임마다이고 마지막 둘의 주기가 같다.
    const uint32 rest = clipmap - everyFrame;
    const uint32 half = 1u << rest;
    const uint32 period = clipmap + 1 == clipmapCount ? half : half * 2;
    return updateIndex % period == half - 1;
}

GlobalDistanceFieldClipmaps::GlobalDistanceFieldClipmaps(Allocator& allocator) noexcept
    : states_{State(allocator), State(allocator), State(allocator),
              State(allocator), State(allocator), State(allocator)},
      boxes_(allocator) {
}

void GlobalDistanceFieldClipmaps::Invalidate() noexcept {
    valid_ = false;
    resets_ = false;
    boxes_.Clear();
    for (State& state : states_) {
        state.placed.boxCount[0] = 0;
        state.placed.boxCount[1] = 0;
        for (uint32 kind = 0; kind < GlobalDistanceFieldLayerCount; ++kind) {
            state.pending[kind].Clear();
            state.pendingAll[kind] = false;
        }
    }
}

void GlobalDistanceFieldClipmaps::AddChanges(const GlobalDistanceFieldChanges& changes) noexcept {
    // 자리가 없으면 다음 갱신이 어차피 전체를 만든다.
    if (!valid_) {
        return;
    }

    for (uint32 clipmap = 0; clipmap < layout_.clipmapCount; ++clipmap) {
        const bool refines = clipmap < GlobalFieldRefinedClipmaps;
        if (changes.all || (refines && changes.refinedAll)) {
            for (uint32 kind = 0; kind < GlobalDistanceFieldLayerCount; ++kind) {
                states_[clipmap].pending[kind].Clear();
                states_[clipmap].pendingAll[kind] = true;
            }

            continue;
        }

        AddPending(clipmap, GlobalFieldStaticKind, changes.staticBounds);
        AddPending(clipmap, GlobalFieldMovingKind, changes.movingBounds);
        if (refines) {
            AddPending(clipmap, GlobalFieldStaticKind, changes.refinedStaticBounds);
            AddPending(clipmap, GlobalFieldMovingKind, changes.refinedMovingBounds);
        }
    }
}

void GlobalDistanceFieldClipmaps::AddPending(uint32 clipmap, uint32 kind,
                                             Span<const Box<double>> bounds) noexcept {
    State& state = states_[clipmap];
    const double influence = layout_.InfluenceRadius(clipmap);
    for (const Box<double>& box : bounds) {
        if (state.pendingAll[kind]) {
            return;
        }

        // 지금 자리 밖의 것은 버린다. 옮긴 뒤 새로 드러나는 자리는 판이 통째로 갱신한다.
        const GlobalDistanceFieldUpdateBox expanded = ExpandedBox(box, influence);
        if (!TouchesClipmap(expanded.center, expanded.extent, state.placed.center,
                            layout_.Extent(clipmap))) {
            continue;
        }

        if (state.pending[kind].Size() >= GlobalDistanceFieldMaxUpdateBoxes ||
            !state.pending[kind].TryPushBack(box)) {
            state.pending[kind].Clear();
            state.pendingAll[kind] = true;
        }
    }
}

Vec3d GlobalDistanceFieldClipmaps::ClipmapOrigin(uint32 clipmap,
                                                 const Vec3d& origin) const noexcept {
    if (!pushesCamera_) {
        return origin;
    }

    const double limit = GlobalFieldCameraPushLimit * layout_.Extent(clipmap);
    return origin + Vec3d(math::Clamp(cameraOffset_.x, -limit, limit),
                          math::Clamp(cameraOffset_.y, -limit, limit),
                          math::Clamp(cameraOffset_.z, -limit, limit));
}

Result<void> GlobalDistanceFieldClipmaps::Update(const GlobalDistanceFieldSettings& settings,
                                                 const GlobalDistanceFieldView& view) noexcept {
    boxes_.Clear();
    resets_ = false;
    for (State& state : states_) {
        state.placed.boxCount[0] = 0;
        state.placed.boxCount[1] = 0;
    }

    if (!view.origin.IsFinite() || view.origin.Length() > MaxGlobalFieldOrigin) {
        return Result<void>::Success();
    }

    GlobalDistanceFieldLayout layout = MakeGlobalDistanceFieldLayout(settings, view.viewDistance);
    layout.objectGrid = view.objectGrid;
    // 배치가 바뀌었거나, 직전의 상자를 만들지 못했다.
    if (valid_ && (!(layout == layout_) || !built_)) {
        Invalidate();
    }

    layout_ = layout;
    pushesCamera_ = settings.fastCamera;
    if (pushesCamera_ && valid_ && !view.cut) {
        const double kept = platform::PlatformMath::Pow(
            math::Clamp(static_cast<double>(settings.cameraOffsetDecay), 0.0, 1.0),
            math::Max(view.deltaSeconds, 0.0));
        const double limit = GlobalFieldCameraPushLimit * layout_.Extent(layout_.clipmapCount - 1);
        cameraOffset_ = cameraOffset_ * kept + (view.origin - previousOrigin_);
        cameraOffset_ = Vec3d(math::Clamp(cameraOffset_.x, -limit, limit),
                              math::Clamp(cameraOffset_.y, -limit, limit),
                              math::Clamp(cameraOffset_.z, -limit, limit));
    } else {
        cameraOffset_ = Vec3d();
    }

    previousOrigin_ = view.origin;

    // 작은 메시의 기준이 바뀌면 이미 합친 것도 다시 만든다.
    const double detail = math::Clamp(view.detail, MinGlobalFieldDetail, MaxGlobalFieldDetail);
    const double radiusScale[2] = {
        static_cast<double>(settings.minMeshRadius) *
            (settings.fastCamera ? GlobalFieldFastRadiusScale : 1.0) / detail,
        static_cast<double>(settings.minMeshRadiusVoxels) *
            (settings.fastCamera ? GlobalFieldFastRadiusVoxelScale : 1.0) / detail};
    if (radiusScale[0] != radiusScale_[0] || radiusScale[1] != radiusScale_[1]) {
        radiusScale_[0] = radiusScale[0];
        radiusScale_[1] = radiusScale[1];
        GlobalDistanceFieldChanges everything;
        everything.all = true;
        AddChanges(everything);
    }

    resets_ = !valid_;
    const uint32 perFrame = settings.fastCamera ? 1u : math::Max(settings.updatesPerFrame, 1u);
    for (uint32 clipmap = 0; clipmap < layout_.clipmapCount; ++clipmap) {
        const bool scheduled = !settings.freeze &&
                               (!settings.staggeredUpdates ||
                                IsGlobalDistanceFieldClipmapScheduled(clipmap, layout_.clipmapCount,
                                                                      updateIndex_, perFrame));
        if (!resets_ && !scheduled) {
            continue;
        }

        states_[clipmap].placed.minObjectRadius =
            math::Max(radiusScale_[0], radiusScale_[1] * layout_.VoxelSize(clipmap));
        if (auto updated = UpdateClipmap(clipmap, ClipmapOrigin(clipmap, view.origin),
                                         settings.partialUpdates);
            !updated) {
            Invalidate();
            return updated;
        }
    }

    updateIndex_ = (updateIndex_ + 1) % GlobalFieldUpdateCycle;
    valid_ = true;
    built_ = false;
    return Result<void>::Success();
}

Result<void> GlobalDistanceFieldClipmaps::UpdateClipmap(uint32 clipmap, const Vec3d& origin,
                                                        bool partial) noexcept {
    State& state = states_[clipmap];
    const double pageSize = layout_.PageSize(clipmap);
    int64 moved[3] = {};
    for (uint32 axis = 0; axis < 3; ++axis) {
        const int64 grid = static_cast<int64>(
            platform::PlatformMath::Floor(AxisOf(origin, axis) / pageSize + 0.5));
        moved[axis] = grid - state.grid[axis];
        state.grid[axis] = grid;
        if (resets_) {
            state.resetGrid[axis] = grid;
        }

        AxisOf(state.placed.center, axis) = static_cast<double>(grid) * pageSize;
        state.placed.scroll[axis] =
            WrapGlobalFieldPage(grid - state.resetGrid[axis], layout_.pagesPerAxis);
    }

    const uint32 first = static_cast<uint32>(boxes_.Size());
    const bool layered = layout_.layers == 2;
    // Full은 Static의 상자를 물려받는다(합친 결과가 그 위에 놓인다).
    bool whole[GlobalDistanceFieldLayerCount] = {
        resets_ || !partial || state.pendingAll[GlobalFieldStaticKind], false};
    if (!whole[0]) {
        auto slabs = AddRevealedSlabs(clipmap, moved);
        if (!slabs) {
            return Result<void>::Failure(slabs.Error());
        }

        whole[0] = !slabs.Value();
    }

    if (!whole[0]) {
        if (auto added = AddPendingBoxes(clipmap, GlobalFieldStaticKind); !added) {
            return added;
        }

        whole[0] = boxes_.Size() - first > GlobalDistanceFieldMaxUpdateBoxes;
    }

    const uint32 staticCount = static_cast<uint32>(boxes_.Size()) - first;
    whole[1] = whole[0] || state.pendingAll[GlobalFieldMovingKind];
    if (!whole[1]) {
        if (auto added = AddPendingBoxes(clipmap, GlobalFieldMovingKind); !added) {
            return added;
        }

        whole[1] = boxes_.Size() - first > GlobalDistanceFieldMaxUpdateBoxes;
    }

    const GlobalDistanceFieldUpdateBox everything{state.placed.center,
                                                  Vec3d::Splat(layout_.Extent(clipmap))};
    if (whole[0]) {
        (void)boxes_.TryResize(first);
    } else if (whole[1]) {
        (void)boxes_.TryResize(usize{first} + staticCount);
    }

    GlobalDistanceFieldClipmap& placed = state.placed;
    if (whole[0] || whole[1]) {
        if (auto pushed = boxes_.TryPushBack(everything); !pushed) {
            return pushed;
        }
    }

    const uint32 total = static_cast<uint32>(boxes_.Size()) - first;
    placed.firstBox[0] = first;
    placed.boxCount[0] = layered ? (whole[0] ? 1u : staticCount) : 0u;
    // 전체이면 마지막에 넣은 상자 하나다.
    placed.firstBox[1] = whole[1] ? first + total - 1 : first;
    placed.boxCount[1] = whole[1] ? 1u : total;
    for (uint32 kind = 0; kind < GlobalDistanceFieldLayerCount; ++kind) {
        state.pending[kind].Clear();
        state.pendingAll[kind] = false;
    }

    return Result<void>::Success();
}

Result<bool> GlobalDistanceFieldClipmaps::AddRevealedSlabs(uint32 clipmap,
                                                           const int64 (&moved)[3]) noexcept {
    using Out = Result<bool>;
    const State& state = states_[clipmap];
    const double extent = layout_.Extent(clipmap);
    const double pageSize = layout_.PageSize(clipmap);
    for (uint32 axis = 0; axis < 3; ++axis) {
        const int64 pages = moved[axis] < 0 ? -moved[axis] : moved[axis];
        if (pages >= static_cast<int64>(layout_.pagesPerAxis)) {
            return Out::Success(false);
        }

        if (pages == 0) {
            continue;
        }

        const double half = 0.5 * static_cast<double>(pages) * pageSize;
        GlobalDistanceFieldUpdateBox slab{state.placed.center, Vec3d::Splat(extent)};
        AxisOf(slab.center, axis) += moved[axis] > 0 ? extent - half : half - extent;
        AxisOf(slab.extent, axis) = half;
        if (auto pushed = boxes_.TryPushBack(slab); !pushed) {
            return Out::Failure(pushed.Error());
        }
    }

    return Out::Success(true);
}

Result<void> GlobalDistanceFieldClipmaps::AddPendingBoxes(uint32 clipmap, uint32 kind) noexcept {
    const State& state = states_[clipmap];
    const double influence =
        layout_.InfluenceRadius(clipmap) + GlobalFieldBoxMargin * layout_.VoxelSize(clipmap);
    for (const Box<double>& bounds : state.pending[kind]) {
        const GlobalDistanceFieldUpdateBox box = ExpandedBox(bounds, influence);
        if (!TouchesClipmap(box.center, box.extent, state.placed.center, layout_.Extent(clipmap))) {
            continue;
        }

        if (auto pushed = boxes_.TryPushBack(box); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Span<const GlobalDistanceFieldUpdateBox>
GlobalDistanceFieldClipmaps::Boxes(uint32 clipmap, GlobalDistanceFieldLayer layer) const noexcept {
    const GlobalDistanceFieldClipmap& placed = states_[clipmap].placed;
    const uint32 index = static_cast<uint32>(layer);
    return Span<const GlobalDistanceFieldUpdateBox>(boxes_.Data() + placed.firstBox[index],
                                                    placed.boxCount[index]);
}

} // namespace rocks::render
