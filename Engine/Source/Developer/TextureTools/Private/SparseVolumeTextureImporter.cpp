#include "VdbSources.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/SparseVolumeTextureImportOptions.generated.h>
#include <TextureTools/SparseVolumeTextureImporter.h>
#include <TextureTools/SparseVolumeTextureSourceData.h>

// VDB 임포터다(Docs/Design/Renderer 48.11절 6). 파일을 두 번 훑는다: 먼저 모든 프레임의 active
// 범위로 볼륨 크기를 정하고, 다시 읽어 프레임마다 원본 bulk를 만든다. 파일과 grid는 하나씩만
// 메모리에 둔다.
namespace rocks {

namespace {

using vdb_import::NoSource;
using vdb_import::SlotCount;
using vdb_import::SlotOptionNames;

constexpr LogCategory LogSparseVolumeImport{"SparseVolumeImport"};
constexpr Guid SparseVolumeImporterIds[2] = {Guid{0x5d2e8a71c4f64b39ull, 0xa1c70e5b93d84f01ull},
                                             Guid{0x5d2e8a71c4f64b39ull, 0xa1c70e5b93d84f02ull}};
constexpr uint32 SparseVolumeImporterVersion = 1;
constexpr StringView SparseVolumeExtensions[] = {"vdb"};
constexpr StringView SparseVolumeRolePrefixes[] = {SparseVolumeFrameRolePrefix};
// 한 프레임의 active voxel 수 상한이다(가장 큰 tile 하나가 4096³이라 없으면 끝나지 않는다).
constexpr uint64 MaxFrameActiveVoxels = uint64{1} << 32;
// page table 축 상한이 정하는 볼륨 한 축의 voxel 수다.
constexpr int64 MaxVolumeAxisVoxels =
    int64{graphics::SparseVolumeMaxPageTableDim} * graphics::SparseVolumeTileSize;
// 파일마다 훑는 횟수다(진행 보고의 단위).
constexpr uint64 ImportPasses = 2;
// 이름을 고를 때 로그에 적는 수의 상한이다.
constexpr usize MaxListedSources = 32;

// 볼륨 범위 한쪽 끝을 정한 곳이다(너무 큰 볼륨의 로그에 쓴다).
struct VolumeEdge {
    int32 value = 0;
    usize frame = 0;
    usize slot = 0;
};

// 1단계가 프레임마다 정하는 것이다.
struct PlannedFrame {
    // 쓰는 grid들의 active 범위를 합친 것(grid 좌표)이다. 비었으면 데이터가 없는 프레임이다.
    VdbBounds bounds;
    // grid 좌표 → 볼륨 로컬 공간이다. 쓰는 grid가 없는 프레임(hasGrid 거짓)은 정하지 않는다.
    Mat4d gridTransform;
    bool hasGrid = false;
};

int32 AxisOf(const IntVec3& value, usize axis) noexcept {
    return axis == 0 ? value.x : (axis == 1 ? value.y : value.z);
}

void Join(VdbBounds& bounds, const VdbBounds& other) noexcept {
    if (other.IsEmpty()) {
        return;
    }

    if (bounds.IsEmpty()) {
        bounds = other;
        return;
    }

    const auto lower = [](int32 a, int32 b) noexcept { return a < b ? a : b; };
    const auto upper = [](int32 a, int32 b) noexcept { return a > b ? a : b; };
    bounds.minimum =
        IntVec3(lower(bounds.minimum.x, other.minimum.x), lower(bounds.minimum.y, other.minimum.y),
                lower(bounds.minimum.z, other.minimum.z));
    bounds.maximum =
        IntVec3(upper(bounds.maximum.x, other.maximum.x), upper(bounds.maximum.y, other.maximum.y),
                upper(bounds.maximum.z, other.maximum.z));
}

// float 값의 bit가 같은지다(NaN도 자기와 같다).
bool SameFloat(float a, float b) noexcept {
    return a == b || (a != a && b != b);
}

// 부피가 없다고 볼 축 셋의 상자 부피다(길이를 1로 맞춘 축 — 0이면 한 평면에 눕는다).
constexpr double MinAxesVolume = 1e-9;

// 축이 0이거나 서로 겹치지 않는지다.
bool HasVolume(const Mat4d& matrix) noexcept {
    const Vec3d axes[3] = {matrix.GetScaledAxis(0), matrix.GetScaledAxis(1),
                           matrix.GetScaledAxis(2)};
    const double volume = Dot(axes[0], Cross(axes[1], axes[2]));
    const double lengths = axes[0].Length() * axes[1].Length() * axes[2].Length();
    return (volume < 0.0 ? -volume : volume) > lengths * MinAxesVolume;
}

// 기울임을 버린 변환이다(HasVolume인 변환만 받는다): 축의 길이와 첫 축의 방향을 남기고 나머지 축을
// 앞 축들에 수직으로 세운다.
Mat4d WithoutShear(const Mat4d& matrix) noexcept {
    Vec3d axes[3] = {matrix.GetScaledAxis(0), matrix.GetScaledAxis(1), matrix.GetScaledAxis(2)};
    for (usize axis = 1; axis < 3; ++axis) {
        const double length = axes[axis].Length();
        Vec3d upright = axes[axis];
        for (usize before = 0; before < axis; ++before) {
            upright = upright -
                      axes[before] * (Dot(upright, axes[before]) / Dot(axes[before], axes[before]));
        }

        axes[axis] = upright * (length / upright.Length());
    }

    return Mat4d::FromRows(Vec4d(axes[0], 0.0), Vec4d(axes[1], 0.0), Vec4d(axes[2], 0.0),
                           Vec4d(matrix.GetTranslation(), 1.0));
}

// 임포트 하나의 상태다.
class SparseVolumeImport {
public:
    SparseVolumeImport(AssetImportContext& context, TypeId outputType) noexcept
        : context_(context), allocator_(context.Registry().ObjectAllocator()),
          outputType_(outputType), names_(allocator_), planned_(allocator_), frames_(allocator_) {
    }

    Result<void> Run() noexcept;

private:
    // 열린 파일과, 칸마다 이 파일에서 읽을 소스다.
    struct OpenedFrame {
        OpenedFrame(VdbFile&& openedFile, Allocator& allocator) noexcept
            : file(Move(openedFile)), sources(allocator) {
        }

        VdbFile file;
        Array<vdb_import::Source> sources;
        usize slots[SlotCount] = {NoSource, NoSource, NoSource, NoSource,
                                  NoSource, NoSource, NoSource, NoSource};
    };

    Result<OpenedFrame> Open(usize frame) noexcept;
    // 첫 grid가 있는 프레임으로 칸·형식·fallback을 정한다.
    Result<void> Assign(usize frame, const OpenedFrame& opened) noexcept;
    // 그 밖의 프레임에서 같은 이름의 소스를 찾고 fallback이 같은지 본다.
    Result<void> Match(usize frame, OpenedFrame& opened) noexcept;
    Result<void> Plan(usize frame) noexcept;
    Result<void> FinishPlan() noexcept;
    Result<void> BuildFrame(usize frame, ObjectHandle output) noexcept;
    Result<void> WriteGrid(const VdbGrid& grid, const OpenedFrame& opened, usize gridIndex,
                           SparseVolumeTextureSourceWriter& writer) noexcept;
    Result<void> Store(ObjectHandle output) noexcept;
    Result<Transform3d> FrameTransform(usize frame, const Mat4d& gridTransform) noexcept;
    Result<void> Step() noexcept;

    // 읽기 오류를 진단으로 바꾼다.
    Result<void> FailRead(usize frame, ErrorCode error) noexcept;
    Result<void> FailSource(usize frame, ErrorCode error) noexcept {
        return context_.Fail(AssetDiagnosticCode::InvalidSource, error, SourceOf(frame));
    }

    // 프레임은 번호 순서다. 문맥은 고른 파일(주 원본)을 맨 앞에, 나머지를 번호 순으로 준다.
    usize SourceOf(usize frame) const noexcept {
        if (frame == mainFrame_) {
            return 0;
        }

        return frame < mainFrame_ ? frame + 1 : frame;
    }

    StringView PathOf(usize frame) const noexcept {
        return context_.Sources()[SourceOf(frame)].path;
    }

    // 볼륨 기준 좌표다(FinishPlan 뒤에만 — 결과는 범위 안이라 넘치지 않는다).
    IntVec3 ToVolume(const IntVec3& coord) const noexcept {
        return coord - volumeMinimum_;
    }

    AssetImportContext& context_;
    Allocator& allocator_;
    TypeId outputType_;
    // 고른 파일의 프레임 번호다.
    usize mainFrame_ = 0;
    // 마지막으로 읽은 파일이다. 파일이 하나면 두 단계가 한 번 읽은 것을 같이 쓴다.
    Span<const uint8> bytes_{};
    usize bytesFrame_ = NoSource;
    // 칸마다 소스 이름(빈 칸은 빈 문자열)이다.
    Array<String> names_;
    bool assigned_ = false;
    graphics::PixelFormat formats_[graphics::SparseVolumeAttributeCount] = {};
    float fallback_[SlotCount] = {};
    // 처음 나온 grid의 변환이다(grid가 없는 프레임이 쓴다).
    Mat4d firstTransform_ = Mat4d::Identity();
    Array<PlannedFrame> planned_;
    // 볼륨 범위의 두 끝(축마다)이다.
    VolumeEdge lowest_[3];
    VolumeEdge highest_[3];
    bool hasVolume_ = false;
    IntVec3 volumeMinimum_;
    Array<SparseVolumeTextureSourceFrame> frames_;
    uint64 steps_ = 0;
    bool warnedNewer_ = false;
    bool warnedTransforms_ = false;
    bool warnedShear_ = false;
};

Result<void> SparseVolumeImport::Step() noexcept {
    return context_.ReportProgress(++steps_, uint64{context_.Sources().Size()} * ImportPasses);
}

Result<void> SparseVolumeImport::FailRead(usize frame, ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::Unsupported:
        Log::Error(LogSparseVolumeImport,
                   "'{Path}' uses an OpenVDB version or compression this importer does not read",
                   PathOf(frame));
        return context_.Fail(AssetDiagnosticCode::UnsupportedSourceFormat, error, SourceOf(frame));
    case ErrorCode::CorruptData:
        Log::Error(LogSparseVolumeImport, "'{Path}' is not an OpenVDB file or is damaged",
                   PathOf(frame));
        return FailSource(frame, error);
    case ErrorCode::CapacityExceeded:
        Log::Error(LogSparseVolumeImport,
                   "'{Path}' has too many grids or voxels at the end of the coordinate range",
                   PathOf(frame));
        return FailSource(frame, error);
    default:
        return Result<void>::Failure(error);
    }
}

Result<SparseVolumeImport::OpenedFrame> SparseVolumeImport::Open(usize frame) noexcept {
    using Out = OpenedFrame;
    if (bytesFrame_ != frame) {
        bytesFrame_ = NoSource;
        auto read = context_.ReadSource(SourceOf(frame));
        if (!read) {
            return Result<Out>::Failure(read.Error());
        }

        bytes_ = read.Value();
        bytesFrame_ = frame;
    }

    auto file = VdbFile::Open(allocator_, bytes_);
    if (!file) {
        return Result<Out>::Failure(FailRead(frame, file.Error()).Error());
    }

    if (file.Value().IsNewerVersion() && !warnedNewer_) {
        warnedNewer_ = true;
        Log::Warning(LogSparseVolumeImport,
                     "'{Path}' was written by a newer OpenVDB (file version {Version}); check the "
                     "imported values",
                     PathOf(frame), file.Value().Version());
    }

    OpenedFrame opened(Move(file.Value()), allocator_);
    if (auto listed = vdb_import::ListSources(opened.file, opened.sources); !listed) {
        return Result<Out>::Failure(listed.Error());
    }

    if (opened.file.Grids().IsEmpty()) {
        return Result<Out>::Success(Move(opened));
    }

    if (assigned_) {
        if (auto matched = Match(frame, opened); !matched) {
            return Result<Out>::Failure(matched.Error());
        }
    } else {
        if (auto assigned = Assign(frame, opened); !assigned) {
            return Result<Out>::Failure(assigned.Error());
        }

        if (auto matched = Match(frame, opened); !matched) {
            return Result<Out>::Failure(matched.Error());
        }
    }

    return Result<Out>::Success(Move(opened));
}

Result<void> SparseVolumeImport::Assign(usize frame, const OpenedFrame& opened) noexcept {
    if (opened.sources.IsEmpty()) {
        Log::Error(LogSparseVolumeImport,
                   "'{Path}' has no grid of half, float or double values with a linear transform",
                   PathOf(frame));
        return context_.Fail(AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported,
                             SourceOf(frame));
    }

    usize missing = NoSource;
    auto assignment = vdb_import::AssignSources(
        opened.sources.View(),
        static_cast<const SparseVolumeTextureImportOptions*>(context_.Options()), missing);
    if (!assignment) {
        if (assignment.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(assignment.Error());
        }

        StringBuilder<> list(allocator_);
        for (usize index = 0; index < opened.sources.Size() && index < MaxListedSources; ++index) {
            list << (index == 0 ? "" : ", ") << opened.sources[index].name.View();
        }

        if (opened.sources.Size() > MaxListedSources) {
            list << ", ...";
        }

        Log::Error(LogSparseVolumeImport,
                   "The source chosen for {Option} is not in '{Path}'; it has: {Sources}",
                   SlotOptionNames[missing], PathOf(frame), list.View());
        return context_.Fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument,
                             missing);
    }

    if (assignment.Value().ignored != 0) {
        if (auto warned = context_.Warn(AssetDiagnosticCode::IgnoredSourceChannels,
                                        assignment.Value().ignored);
            !warned) {
            return warned;
        }
    }

    for (usize slot = 0; slot < SlotCount; ++slot) {
        const usize source = assignment.Value().slots[slot];
        String name(allocator_);
        if (source != NoSource) {
            const vdb_import::Source& chosen = opened.sources[source];
            fallback_[slot] = opened.file.Grids()[chosen.grid].background[chosen.component];
            if (auto copied = name.TryAssign(chosen.name.View()); !copied) {
                return copied;
            }
        }

        if (auto added = names_.TryPushBack(Move(name)); !added) {
            return added;
        }
    }

    formats_[0] = assignment.Value().formats[0];
    formats_[1] = assignment.Value().formats[1];
    assigned_ = true;
    return Result<void>::Success();
}

Result<void> SparseVolumeImport::Match(usize frame, OpenedFrame& opened) noexcept {
    for (usize slot = 0; slot < SlotCount; ++slot) {
        if (names_[slot].IsEmpty()) {
            continue;
        }

        opened.slots[slot] = vdb_import::FindSource(opened.sources.View(), names_[slot].View());
        if (opened.slots[slot] == NoSource) {
            Log::Error(LogSparseVolumeImport,
                       "'{Path}' does not have the source '{Source}' that the first frame has",
                       PathOf(frame), names_[slot].View());
            return FailSource(frame, ErrorCode::InvalidArgument);
        }

        const vdb_import::Source& source = opened.sources[opened.slots[slot]];
        const float background = opened.file.Grids()[source.grid].background[source.component];
        if (!SameFloat(background, fallback_[slot])) {
            Log::Error(LogSparseVolumeImport,
                       "The background of '{Source}' is {Background} in '{Path}' but {Expected} "
                       "in the first frame",
                       names_[slot].View(), background, PathOf(frame), fallback_[slot]);
            return FailSource(frame, ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<void> SparseVolumeImport::Plan(usize frame) noexcept {
    const bool wasAssigned = assigned_;
    auto opened = Open(frame);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    PlannedFrame plan;
    const VdbFile& file = opened.Value().file;
    const VdbGridInfo* first = nullptr;
    for (usize slot = 0; slot < SlotCount; ++slot) {
        if (opened.Value().slots[slot] == NoSource) {
            continue;
        }

        // 같은 grid의 다른 성분이면 범위와 변환이 같다.
        const usize grid = opened.Value().sources[opened.Value().slots[slot]].grid;
        bool seen = false;
        for (usize before = 0; before < slot; ++before) {
            const usize source = opened.Value().slots[before];
            seen = seen || (source != NoSource && opened.Value().sources[source].grid == grid);
        }

        // UE처럼 마지막 grid의 변환을 쓴다.
        const VdbGridInfo& info = file.Grids()[grid];
        plan.gridTransform = info.transform;
        plan.hasGrid = true;
        first = first == nullptr ? &info : first;
        if (seen) {
            continue;
        }

        if (!(info.transform == first->transform) && !warnedTransforms_) {
            warnedTransforms_ = true;
            Log::Warning(LogSparseVolumeImport,
                         "The grids of '{Path}' have different transforms; the last one is used",
                         PathOf(frame));
        }

        auto bounds = file.ReadBounds(grid);
        if (!bounds) {
            return FailRead(frame, bounds.Error());
        }

        Join(plan.bounds, bounds.Value());
        for (usize axis = 0; axis < 3 && !bounds.Value().IsEmpty(); ++axis) {
            const VolumeEdge low{AxisOf(bounds.Value().minimum, axis), frame, slot};
            const VolumeEdge high{AxisOf(bounds.Value().maximum, axis), frame, slot};
            lowest_[axis] = !hasVolume_ || low.value < lowest_[axis].value ? low : lowest_[axis];
            highest_[axis] =
                !hasVolume_ || high.value > highest_[axis].value ? high : highest_[axis];
        }

        hasVolume_ = hasVolume_ || !bounds.Value().IsEmpty();
    }

    if (!wasAssigned && assigned_) {
        firstTransform_ = plan.gridTransform;
    }

    if (auto added = planned_.TryPushBack(plan); !added) {
        return added;
    }

    return Step();
}

Result<void> SparseVolumeImport::FinishPlan() noexcept {
    if (!hasVolume_) {
        Log::Error(LogSparseVolumeImport, "'{Path}' has no active voxel{More}", PathOf(0),
                   planned_.Size() > 1 ? " in any frame" : "");
        return FailSource(0, ErrorCode::InvalidArgument);
    }

    int64 extent[3] = {};
    usize longest = 0;
    bool fits = true;
    for (usize axis = 0; axis < 3; ++axis) {
        extent[axis] = int64{highest_[axis].value} - lowest_[axis].value;
        fits = fits && extent[axis] <= MaxVolumeAxisVoxels;
        longest = extent[axis] > extent[longest] ? axis : longest;
    }

    if (fits) {
        const IntVec3 size(static_cast<int32>(extent[0]), static_cast<int32>(extent[1]),
                           static_cast<int32>(extent[2]));
        const SparseVolumeTextureHeader header = MakeSparseVolumeTextureHeader(
            IntVec3(), size, formats_[0], formats_[1], Vec4(), Vec4());
        fits = static_cast<bool>(ValidateSparseVolumeTextureHeader(header));
    }

    if (!fits) {
        const VolumeEdge& low = lowest_[longest];
        const VolumeEdge& high = highest_[longest];
        Log::Error(LogSparseVolumeImport,
                   "The volume is too large: {X} x {Y} x {Z} voxels. Its longest axis runs from "
                   "{Low} ('{LowSource}' in '{LowPath}') to {High} ('{HighSource}' in "
                   "'{HighPath}'); look for stray voxels there",
                   extent[0], extent[1], extent[2], low.value, names_[low.slot].View(),
                   PathOf(low.frame), high.value - 1, names_[high.slot].View(), PathOf(high.frame));
        // 고른 파일의 범위에서 더 먼 끝의 프레임을 가리킨다(고른 파일이 비었으면 최대 쪽이다).
        const VdbBounds& chosen = planned_[mainFrame_].bounds;
        const bool lowIsFarther =
            !chosen.IsEmpty() && int64{AxisOf(chosen.minimum, longest)} - low.value >
                                     int64{high.value} - AxisOf(chosen.maximum, longest);
        return FailSource(lowIsFarther ? low.frame : high.frame, ErrorCode::CapacityExceeded);
    }

    volumeMinimum_ = IntVec3(lowest_[0].value, lowest_[1].value, lowest_[2].value);
    return Result<void>::Success();
}

Result<Transform3d> SparseVolumeImport::FrameTransform(usize frame,
                                                       const Mat4d& gridTransform) noexcept {
    // 볼륨 좌표 0은 grid 좌표 volumeMinimum_이다. UE는 최소 × 크기만 더해 회전한 grid가 어긋난다.
    const Vec3d origin =
        gridTransform.TransformPoint(Vec3d(volumeMinimum_.x, volumeMinimum_.y, volumeMinimum_.z));
    const auto reject = [this, frame]() noexcept {
        Log::Error(LogSparseVolumeImport, "A grid of '{Path}' has a transform without a volume",
                   PathOf(frame));
        return Result<Transform3d>::Failure(FailSource(frame, ErrorCode::InvalidArgument).Error());
    };
    if (!HasVolume(gridTransform)) {
        return reject();
    }

    auto transform = Transform3d::TryFromMatrix(gridTransform);
    if (transform) {
        transform.Value().translation = origin;
        return transform;
    }

    if (transform.Error() != ErrorCode::Unsupported) {
        return reject();
    }

    if (!warnedShear_) {
        warnedShear_ = true;
        Log::Warning(LogSparseVolumeImport,
                     "A grid of '{Path}' has a sheared transform; the shear is dropped",
                     PathOf(frame));
    }

    auto kept = Transform3d::TryFromMatrix(WithoutShear(gridTransform));
    if (!kept) {
        return reject();
    }

    kept.Value().translation = origin;
    return kept;
}

Result<void> SparseVolumeImport::WriteGrid(const VdbGrid& grid, const OpenedFrame& opened,
                                           usize gridIndex,
                                           SparseVolumeTextureSourceWriter& writer) noexcept {
    const uint32 components = opened.file.Grids()[gridIndex].componentCount;
    for (usize slot = 0; slot < SlotCount; ++slot) {
        if (opened.slots[slot] == NoSource ||
            opened.sources[opened.slots[slot]].grid != gridIndex) {
            continue;
        }

        const uint32 component = opened.sources[opened.slots[slot]].component;
        const int32 attribute = static_cast<int32>(slot / vdb_import::ComponentSlots);
        const int32 channel = static_cast<int32>(slot % vdb_import::ComponentSlots);
        for (const VdbLeaf& leaf : grid.leaves) {
            const float* value = grid.values.Data() + leaf.firstValue + component;
            for (uint32 voxel = 0; voxel < VdbLeafVoxels; ++voxel) {
                if (!leaf.IsActive(voxel)) {
                    continue;
                }

                if (auto written = writer.Write(ToVolume(leaf.VoxelPosition(voxel)), attribute,
                                                channel, *value);
                    !written) {
                    return written;
                }

                value += components;
            }
        }

        for (const VdbTile& tile : grid.tiles) {
            const IntVec3 from = ToVolume(tile.origin);
            const IntVec3 to(from.x + tile.size, from.y + tile.size, from.z + tile.size);
            if (auto filled = writer.Fill(from, to, attribute, channel, tile.value[component]);
                !filled) {
                return filled;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SparseVolumeImport::BuildFrame(usize frame, ObjectHandle output) noexcept {
    auto opened = Open(frame);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const PlannedFrame& plan = planned_[frame];
    auto transform = FrameTransform(frame, plan.hasGrid ? plan.gridTransform : firstTransform_);
    if (!transform) {
        return Result<void>::Failure(transform.Error());
    }

    // 데이터가 없는 프레임은 page 없는 [0, 1)³이다(표본은 fallback).
    SparseVolumeTextureCreateInfo info;
    info.aabbMin = plan.bounds.IsEmpty() ? IntVec3() : ToVolume(plan.bounds.minimum);
    info.aabbMax = plan.bounds.IsEmpty() ? IntVec3(1, 1, 1) : ToVolume(plan.bounds.maximum);
    info.formatA = formats_[0];
    info.formatB = formats_[1];
    info.fallbackA = Vec4(fallback_[0], fallback_[1], fallback_[2], fallback_[3]);
    info.fallbackB = Vec4(fallback_[4], fallback_[5], fallback_[6], fallback_[7]);
    SparseVolumeTextureSourceWriter writer(allocator_);
    if (auto begun = writer.Begin(info); !begun) {
        return begun;
    }

    uint64 activeVoxels = 0;
    for (usize grid = 0; grid < opened.Value().file.Grids().Size() && !plan.bounds.IsEmpty();
         ++grid) {
        bool used = false;
        for (const usize source : opened.Value().slots) {
            used = used || (source != NoSource && opened.Value().sources[source].grid == grid);
        }

        if (!used) {
            continue;
        }

        VdbGrid values(allocator_);
        if (auto read = opened.Value().file.ReadGrid(grid, values); !read) {
            return FailRead(frame, read.Error());
        }

        // tile 수는 파일 크기가 정하므로 합이 64비트를 넘지 않는다(tile 하나는 2^36이다).
        activeVoxels += values.values.Size() / opened.Value().file.Grids()[grid].componentCount;
        for (const VdbTile& tile : values.tiles) {
            const uint64 side = static_cast<uint64>(tile.size);
            activeVoxels += side * side * side;
        }

        if (activeVoxels > MaxFrameActiveVoxels) {
            Log::Error(LogSparseVolumeImport, "'{Path}' has more than {Limit} active voxels",
                       PathOf(frame), MaxFrameActiveVoxels);
            return FailSource(frame, ErrorCode::CapacityExceeded);
        }

        if (auto written = WriteGrid(values, opened.Value(), grid, writer); !written) {
            if (written.Error() != ErrorCode::CapacityExceeded) {
                return written;
            }

            Log::Error(LogSparseVolumeImport,
                       "'{Path}' needs more than {Limit} bytes for its voxel tiles; use a smaller "
                       "format or remove scattered voxels",
                       PathOf(frame), SparseVolumeTextureSourceMaxBytes);
            return FailSource(frame, ErrorCode::CapacityExceeded);
        }
    }

    Array<uint8> raw(allocator_);
    if (auto encoded = writer.Encode(raw); !encoded) {
        return encoded;
    }

    auto bulk = context_.AddBulk(output, Move(raw));
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    SparseVolumeTextureSourceFrame built;
    built.aabbMin = info.aabbMin;
    built.aabbMax = info.aabbMax;
    built.transform = transform.Value();
    built.bulk = bulk.Value();
    if (auto added = frames_.TryPushBack(built); !added) {
        return added;
    }

    return Step();
}

Result<void> SparseVolumeImport::Store(ObjectHandle output) noexcept {
    ObjectRegistry& registry = context_.Registry();
    if (outputType_ == TypeIdOf<AnimatedSparseVolumeTexture>()) {
        auto borrowed =
            registry.ResolveForWrite<AnimatedSparseVolumeTexture>(context_.Access(), output);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        int32& preview = value.Value()->previewFrameIndex;
        const int32 last = static_cast<int32>(frames_.Size()) - 1;
        preview = preview > last ? last : preview;
    }

    auto borrowed = registry.ResolveForWrite<SparseVolumeTexture>(context_.Access(), output);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    SparseVolumeTexture& texture = *value.Value();
    const SparseVolumeTextureSourceSize size = DescribeSparseVolumeTextureSource(frames_.View());
    texture.sourceFrames = Move(frames_);
    texture.volumeResolution = size.volumeResolution;
    texture.mipCount = size.mipCount;
    texture.formatA = static_cast<uint8>(graphics::PixelFormatNumber(formats_[0]));
    texture.formatB = static_cast<uint8>(graphics::PixelFormatNumber(formats_[1]));
    texture.fallbackA = Vec4(fallback_[0], fallback_[1], fallback_[2], fallback_[3]);
    texture.fallbackB = Vec4(fallback_[4], fallback_[5], fallback_[6], fallback_[7]);
    if (!context_.IsExistingOutput(output)) {
        texture.addressX = TextureAddress::Clamp;
        texture.addressY = TextureAddress::Clamp;
        texture.addressZ = TextureAddress::Clamp;
    }

    return Result<void>::Success();
}

Result<void> SparseVolumeImport::Run() noexcept {
    const usize count = context_.Sources().Size();
    if (count == 0) {
        return context_.Fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument,
                             0);
    }

    while (mainFrame_ + 1 < count &&
           context_.Sources()[mainFrame_ + 1].number < context_.Sources()[0].number) {
        ++mainFrame_;
    }

    if (auto reserved = planned_.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = frames_.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto started = context_.ReportProgress(0, uint64{count} * ImportPasses); !started) {
        return started;
    }

    for (usize frame = 0; frame < count; ++frame) {
        if (auto planned = Plan(frame); !planned) {
            return planned;
        }
    }

    if (auto finished = FinishPlan(); !finished) {
        return finished;
    }

    auto made = context_.Output({}, outputType_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    for (usize frame = 0; frame < count; ++frame) {
        if (auto built = BuildFrame(frame, made.Value()); !built) {
            return built;
        }
    }

    return Store(made.Value());
}

} // namespace

SparseVolumeTextureImporter::SparseVolumeTextureImporter(SparseVolumeImportKind kind) noexcept
    : kind_(kind) {
    const bool sequence = kind == SparseVolumeImportKind::Sequence;
    info_.id = SparseVolumeImporterIds[sequence ? 1 : 0];
    info_.name = sequence ? SparseVolumeSequenceImporterName : SparseVolumeImporterName;
    info_.version = SparseVolumeImporterVersion;
    info_.outputType =
        sequence ? TypeIdOf<AnimatedSparseVolumeTexture>() : TypeIdOf<StaticSparseVolumeTexture>();
    info_.optionsType = TypeIdOf<SparseVolumeTextureImportOptions>();
    if (sequence) {
        info_.rolePrefixes = Span<const StringView>(SparseVolumeRolePrefixes);
        info_.maxSources = MaxImportSources;
    } else {
        info_.extensions = Span<const StringView>(SparseVolumeExtensions);
        info_.maxSources = 1;
    }

    info_.inspectsSource = true;
    info_.findsNumberedFiles = true;
    info_.readsSourcesOnDemand = true;
    info_.maxSourceBytes = MaxImportOnDemandSourceBytes;
    info_.sequenceImporter = sequence ? StringView() : SparseVolumeSequenceImporterName;
    info_.previewsOptions = true;
    info_.reportsProgress = true;
}

Result<void> SparseVolumeTextureImporter::Inspect(const AssetImportSource& source,
                                                  AssetImportInspection& out) noexcept {
    if (kind_ == SparseVolumeImportKind::Static) {
        if (!out.canChooseImporter || out.numberedFiles.Size() < 2) {
            return Result<void>::Success();
        }

        out.importer = SparseVolumeSequenceImporterName;
    }

    for (const AssetImportNumberedFile& file : out.numberedFiles) {
        if (file.number == source.number) {
            continue;
        }

        if (auto added = out.AddNumberedFile(SparseVolumeFrameRolePrefix, file); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SparseVolumeTextureImporter::Import(AssetImportContext& context) noexcept {
    return SparseVolumeImport(context, info_.outputType).Run();
}

Result<void>
RegisterSparseVolumeTextureImporters(void* state, AssetImporterTable& table,
                                     Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = tokens.TryReserve(tokens.Size() + 2); !reserved) {
        return reserved;
    }

    auto& importers = *static_cast<SparseVolumeTextureImporterSet*>(state);
    for (SparseVolumeTextureImporter* importer : {&importers.single, &importers.sequence}) {
        auto registered = table.Register(*importer);
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        (void)tokens.TryPushBack(Move(registered.Value()));
    }

    return Result<void>::Success();
}

} // namespace rocks
