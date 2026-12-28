#pragma once

#include <Base/Endian.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Platform/Memory.h>
#include <RenderData/RenderMeshDistanceField.h>
#include <Renderer/MeshDistanceFieldSampling.h>

// 거리장 시험의 데이터와 가짜 소스다(Docs/Design/Renderer 37.5b절 4).
//
// 사용 예:
//   distance_field_test::Field field(allocator);
//   REQUIRE(field.BuildSphere(50.0, 0.8, 4, 3));
//   distance_field_test::FieldSource source(allocator, field);
//   REQUIRE(streaming.Track(0, field.Desc(&source)));
namespace rocks::distance_field_test {

// 정육면체 상자의 거리장이다(축마다 같은 칸 수). mip 0이 가장 곱고 칸 수는 mip마다 반이다.
struct Field {
    explicit Field(Allocator& allocator) noexcept
        : bytes{Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator)} {
    }

    Field(const Field&) = delete;
    Field& operator=(const Field&) = delete;

    // 반 크기 halfExtent(cm)인 상자 안의 구다. radius는 상자 공간 반지름(0–1)이다. 모든 값이 바깥
    // 끝인 칸은 비운다(쿠킹과 같다).
    bool BuildSphere(double halfExtent, double radius, uint32 finestCells, uint32 mips) noexcept {
        return Build(halfExtent, finestCells, mips, false,
                     [&](const Vec3d& position) noexcept { return position.Length() - radius; });
    }

    // 반 크기 halfExtent(cm)인 상자 안의 상자다. half는 상자 공간의 반 크기다.
    bool BuildBox(double halfExtent, const Vec3d& half, uint32 finestCells, uint32 mips) noexcept {
        return Build(halfExtent, finestCells, mips, false, [&](const Vec3d& position) noexcept {
            const Vec3d to(math::Abs(position.x) - half.x, math::Abs(position.y) - half.y,
                           math::Abs(position.z) - half.z);
            const Vec3d outward(math::Max(to.x, 0.0), math::Max(to.y, 0.0), math::Max(to.z, 0.0));
            return outward.Length() + math::Min(math::Max(to.x, math::Max(to.y, to.z)), 0.0);
        });
    }

    // 모든 칸에 brick이 있는 거리장이다(자리 계산 시험). 값은 모두 표면(0)이다.
    bool BuildDense(double halfExtent, uint32 finestCells, uint32 mips) noexcept {
        return Build(halfExtent, finestCells, mips, true,
                     [](const Vec3d&) noexcept { return 0.0; });
    }

    render::RenderMeshDistanceFieldDesc Desc(render::RenderStreamSource* source) const noexcept {
        render::RenderMeshDistanceFieldDesc desc;
        desc.center = center;
        desc.extent = Vec3d::Splat(extent);
        desc.mips = Span<const render::RenderMeshDistanceFieldMip>(mips, mipCount);
        desc.coarsestData = bytes[mipCount - 1].View();
        desc.source = source;
        return desc;
    }

    // mip 전체를 CPU 표본에 넘길 모양으로 담는다.
    Span<const render::MeshDistanceFieldMipBytes> Views() noexcept {
        for (uint32 mip = 0; mip < mipCount; ++mip) {
            views[mip] = render::MeshDistanceFieldMipBytes{mips[mip], bytes[mip].View()};
        }

        return Span<const render::MeshDistanceFieldMipBytes>(views, mipCount);
    }

    // mip의 상자 공간 voxel 간격이다.
    double VoxelSize(uint32 mip) const noexcept {
        return 1.0 / (static_cast<double>(mips[mip].volumeToBrickScale.x) *
                      render::RenderMeshDistanceFieldUniqueBrickSize);
    }

    Vec3d center;
    double extent = 0.0;
    uint32 mipCount = 0;
    render::RenderMeshDistanceFieldMip mips[render::RenderMeshDistanceFieldMips];
    Array<uint8> bytes[render::RenderMeshDistanceFieldMips];
    render::MeshDistanceFieldMipBytes views[render::RenderMeshDistanceFieldMips];

private:
    template <typename Distance>
    bool Build(double halfExtent, uint32 finestCells, uint32 mipCountIn, bool dense,
               const Distance& distance) noexcept {
        extent = halfExtent;
        mipCount = mipCountIn;
        for (uint32 mip = 0; mip < mipCount; ++mip) {
            const uint32 cells = math::Max(finestCells >> mip, 1u);
            if (!BuildMip(mip, cells, dense, distance)) {
                return false;
            }
        }

        return true;
    }

    template <typename Distance>
    bool BuildMip(uint32 mip, uint32 cells, bool dense, const Distance& distance) noexcept {
        constexpr uint32 Size = render::RenderMeshDistanceFieldBrickSize;
        constexpr uint32 Unique = render::RenderMeshDistanceFieldUniqueBrickSize;
        // 한 voxel의 여백과 네 voxel의 부호화 폭이다(37.5a절의 배치).
        const double voxels = static_cast<double>(cells) * Unique;
        const double voxel = 2.0 / (voxels - 2.0);
        const double band = voxel * math::Sqrt(3.0) * 4.0;
        render::RenderMeshDistanceFieldMip& out = mips[mip];
        out.brickCountX = cells;
        out.brickCountY = cells;
        out.brickCountZ = cells;
        out.brickCount = 0;
        const float scale = static_cast<float>(1.0 / (voxel * Unique));
        const float add = static_cast<float>((1.0 + voxel) / (voxel * Unique));
        out.volumeToBrickScale = Vec3(scale, scale, scale);
        out.volumeToBrickAdd = Vec3(add, add, add);
        out.maxDistance = static_cast<float>(band);

        Array<uint8>& data = bytes[mip];
        data.Clear();
        const usize cellCount = static_cast<usize>(out.CellCount());
        if (!data.TryResize(cellCount * sizeof(uint32))) {
            return false;
        }

        for (usize cell = 0; cell < cellCount; ++cell) {
            const uint32 cellX = static_cast<uint32>(cell % cells);
            const uint32 cellY = static_cast<uint32>(cell / cells % cells);
            const uint32 cellZ = static_cast<uint32>(cell / cells / cells);
            uint8 brick[render::RenderMeshDistanceFieldBrickBytes];
            bool used = dense;
            for (uint32 index = 0; index < render::RenderMeshDistanceFieldBrickBytes; ++index) {
                const Vec3d position(-1.0 - voxel + voxel * (cellX * Unique + index % Size),
                                     -1.0 - voxel + voxel * (cellY * Unique + index / Size % Size),
                                     -1.0 - voxel + voxel * (cellZ * Unique + index / Size / Size));
                const double encoded = math::Clamp(distance(position) / band * 0.5 + 0.5, 0.0, 1.0);
                brick[index] = static_cast<uint8>(encoded * 255.0 + 0.5);
                used = used || brick[index] != 255;
            }

            uint32 number = render::RenderMeshDistanceFieldEmptyBrick;
            if (used) {
                number = out.brickCount++;
                if (!data.TryAppend(Span<const uint8>(brick, sizeof(brick)))) {
                    return false;
                }
            }

            StoreLittleEndian<uint32>(data.Data() + cell * sizeof(uint32), number);
        }

        return true;
    }
};

// 읽기를 쌓아 두고 시험이 complete를 내는 소스다(part = mip 번호).
class FieldSource final : public render::RenderStreamSource {
public:
    FieldSource(Allocator& allocator, const Field& field) noexcept
        : pending(allocator), field_(&field) {
    }

    Result<void> Read(render::RenderStreamRead& read,
                      render::RenderStreamPriority) noexcept override {
        ++reads;
        lastPart = read.part;
        if (order != nullptr) {
            (void)order->TryPushBack(id * 10 + read.part);
        }

        if (failStart != ErrorCode::None) {
            return Result<void>::Failure(failStart);
        }

        (void)pending.TryPushBack(&read);
        return Result<void>::Success();
    }

    void Cancel(render::RenderStreamRead&) noexcept override {
        ++cancels;
    }

    void OnRendererReleased() noexcept override {
        ++releases;
    }

    // 가장 오래된 읽기를 끝낸다. corrupt면 첫 칸 값을 망가뜨린다.
    void Complete(ErrorCode error = ErrorCode::None, bool corrupt = false) noexcept {
        render::RenderStreamRead& read = *pending[0];
        (void)pending.TryRemoveAt(0);
        if (error == ErrorCode::None) {
            const Array<uint8>& bytes = field_->bytes[read.part];
            platform::MemoryCopy(read.destination.Data(), bytes.Data() + read.offset,
                                 read.destination.Size());
            if (corrupt) {
                StoreLittleEndian<uint32>(read.destination.Data(), 0x7FFF'FFFFu);
            }
        }

        read.complete(read, error);
    }

    void CompleteAll() noexcept {
        while (!pending.IsEmpty()) {
            Complete();
        }
    }

    Array<render::RenderStreamRead*> pending;
    // 여러 소스의 읽기 순서를 id × 10 + part로 모은다.
    Array<uint32>* order = nullptr;
    uint32 id = 0;
    ErrorCode failStart = ErrorCode::None;
    uint32 reads = 0;
    uint32 cancels = 0;
    uint32 releases = 0;
    uint32 lastPart = 0;

private:
    const Field* field_;
};

} // namespace rocks::distance_field_test
