#include "MaterialMaskThumbnail.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Collision/MaterialMaskColor.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPixelJob.h>
#include <EditorFramework/Thumbnails/ThumbnailAssetLoad.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <RasterCodec/RasterDecode.h>

namespace material_mask_thumbnail_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

constexpr usize MaskImageChannels = 4;
// 한 픽셀이 축마다 읽는 텍셀 수의 상한이다.
constexpr uint32 MaskMaxSamples = 4;
constexpr uint32 MaskCellBits = 4;
constexpr uint8 MaskCellMask = 0xF;
constexpr Color MaskUnknownColor{48, 48, 48};
// 색 번호의 색이다(MaterialMaskColor의 차례).
constexpr Color MaskColors[] = {Color(255, 0, 0),     Color(0, 255, 0),   Color(0, 0, 255),
                                Color(0, 255, 255),   Color(255, 0, 255), Color(255, 255, 0),
                                Color(255, 255, 255), Color(0, 0, 0)};
static_assert(sizeof(MaskColors) / sizeof(MaskColors[0]) == MaterialMaskColorCount);

Color ColorOfTexel(const MaterialMaskData& mask, uint32 x, uint32 y) noexcept {
    const uint8 pair = mask.cells[MaterialMaskRowBytes(mask.width) * y + x / 2];
    const uint8 id = static_cast<uint8>((pair >> ((x % 2) * MaskCellBits)) & MaskCellMask);
    return id < MaterialMaskColorCount ? MaskColors[id] : MaskUnknownColor;
}

// 픽셀 하나가 한 축에서 읽는 텍셀 수다.
uint32 SampleCount(uint32 texels, uint32 pixels) noexcept {
    return math::Clamp((texels + pixels - 1) / pixels, 1u, MaskMaxSamples);
}

// 픽셀 pixel의 sample번째 표본이 읽는 텍셀이다.
uint32 TexelOf(uint32 pixel, uint32 sample, uint32 samples, uint32 texels, uint32 pixels) noexcept {
    // (pixel + (sample + 0.5) / samples) × texels / pixels를 정수로 계산한다.
    const uint64 above = (uint64{pixel} * samples * 2 + sample * 2 + 1) * texels;
    return static_cast<uint32>(above / (uint64{pixels} * samples * 2));
}

class MaterialMaskThumbnailJob final : public AssetThumbnailPixelJob {
public:
    MaterialMaskThumbnailJob(Allocator& allocator, AssetManager& assets, int32 maxSize) noexcept
        : allocator_(allocator), assets_(assets), maxSize_(maxSize) {
    }

    Result<void> Start(AssetId asset, TypeId type) noexcept {
        return load_.Start(allocator_, assets_, asset, type);
    }

    Result<bool> Prepare(IntVec2& size) noexcept override {
        auto loaded = load_.IsLoaded();
        if (!loaded || !loaded.Value()) {
            return loaded;
        }

        if (!data_) {
            if (auto read = ReadMask(); !read) {
                return Result<bool>::Failure(read.Error());
            }
        }

        size = MaterialMaskThumbnailSize(data_->width, data_->height, maxSize_);
        return Result<bool>::Success(true);
    }

    Result<void> Paint(raster::RasterImage& image) noexcept override {
        if (!data_) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        PaintMaterialMask(*data_, image);
        return Result<void>::Success();
    }

private:
    // 올라온 마스크의 텍셀을 data_에 읽는다. 오류: 그림이 없는 마스크 Unsupported, 읽기의 오류.
    Result<void> ReadMask() noexcept {
        Result<void> read = Result<void>::Success();
        auto opened = assets_.With(
            load_.Lease(), [&](ObjectHandle object) noexcept { read = ReadObject(object); });
        return opened ? Move(read) : Move(opened);
    }

    Result<void> ReadObject(ObjectHandle object) noexcept {
        ObjectRegistry& registry = assets_.Registry();
        auto borrowed = registry.Resolve<PhysicalMaterialMask>(registry.OwnerAccess(), object);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const PhysicalMaterialMask& mask = *value.Value();
        if (!mask.HasMask()) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        // 텍셀은 마스크가 든 패키지의 bulk다.
        auto outermost = registry.GetOutermost(registry.OwnerAccess(), object);
        if (!outermost) {
            return Result<void>::Failure(outermost.Error());
        }

        auto package = registry.Resolve<Package>(registry.OwnerAccess(), outermost.Value());
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        auto owner = package.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        auto bytes = owner.Value()->BulkBytes(mask.cells);
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        auto made = mask.MakeMaskData(allocator_, bytes.Value());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        data_ = Move(made.Value());
        return Result<void>::Success();
    }

    Allocator& allocator_;
    AssetManager& assets_;
    int32 maxSize_ = 0;
    ThumbnailAssetLoad load_;
    SharedPtr<const MaterialMaskData> data_;
};

} // namespace

} // namespace material_mask_thumbnail_file

namespace rocks::editor {

using namespace material_mask_thumbnail_file;

IntVec2 MaterialMaskThumbnailSize(uint32 width, uint32 height, int32 maxSize) noexcept {
    const uint64 longest = math::Max(width, height);
    const auto scaled = [longest, maxSize](uint32 side) noexcept {
        const uint64 size = (uint64{side} * static_cast<uint32>(maxSize) + longest / 2) / longest;
        return math::Max(static_cast<int32>(size), 1);
    };
    return IntVec2(scaled(width), scaled(height));
}

void PaintMaterialMask(const MaterialMaskData& mask, raster::RasterImage& image) noexcept {
    const uint32 across = SampleCount(mask.width, image.width);
    const uint32 down = SampleCount(mask.height, image.height);
    const uint32 count = across * down;
    uint8* pixel = image.pixels.Data();
    for (uint32 y = 0; y < image.height; ++y) {
        for (uint32 x = 0; x < image.width; ++x, pixel += MaskImageChannels) {
            uint32 red = 0;
            uint32 green = 0;
            uint32 blue = 0;
            for (uint32 row = 0; row < down; ++row) {
                const uint32 texelY = TexelOf(y, row, down, mask.height, image.height);
                for (uint32 column = 0; column < across; ++column) {
                    const Color color = ColorOfTexel(
                        mask, TexelOf(x, column, across, mask.width, image.width), texelY);
                    red += color.r;
                    green += color.g;
                    blue += color.b;
                }
            }

            pixel[0] = static_cast<uint8>((red + count / 2) / count);
            pixel[1] = static_cast<uint8>((green + count / 2) / count);
            pixel[2] = static_cast<uint8>((blue + count / 2) / count);
            pixel[3] = 255;
        }
    }
}

Result<UniquePtr<AssetThumbnailJob>>
MakeMaterialMaskThumbnail(const AssetThumbnailArgs& args) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailJob>>;
    if (args.assets == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto job = UniquePtr<MaterialMaskThumbnailJob>::TryMake(args.allocator, args.allocator,
                                                            *args.assets, args.maxSize);
    if (!job) {
        return Made::Failure(job.Error());
    }

    if (auto started = job.Value()->Start(args.asset, args.type); !started) {
        return Made::Failure(started.Error());
    }

    return Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())));
}

} // namespace rocks::editor
