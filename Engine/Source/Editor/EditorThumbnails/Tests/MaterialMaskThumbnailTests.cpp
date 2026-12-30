#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"
#include "../Private/MaterialMaskThumbnail.h"

#include <Collision/MaterialMaskColor.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPixelJob.h>
#include <Object/NativeClass.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <RasterCodec/RasterDecode.h>
#include <TestSupport/Test.h>

// 물리 재질 마스크 썸네일 그림의 시험이다(Docs/Design/RocksStrata 52.4절 17): 크기, 색의 자리, 키울
// 때와 줄일 때, 여덟 색이 아닌 텍셀, 홀수 폭, 로드한 패키지의 텍셀로 그리는 일감.
namespace material_mask_thumbnail_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using editor::MakeMaterialMaskThumbnail;
using editor::MaterialMaskThumbnailSize;
using editor::PaintMaterialMask;

namespace {

constexpr Color UnknownColor{48, 48, 48};
constexpr uint64 MaskAssetId = 1;
constexpr int32 MaskJobSize = 6;

struct MaskPicture {
    MaskPicture(uint32 maskWidth, uint32 maskHeight, uint32 width, uint32 height) noexcept
        : mask(allocator), image(allocator) {
        mask.width = maskWidth;
        mask.height = maskHeight;
        image.format = raster::PixelFormat::RGBA8;
        image.width = width;
        image.height = height;
        CHECK(mask.cells.TryResize(MaterialMaskRowBytes(maskWidth) * maskHeight) &&
              image.pixels.TryResize(static_cast<usize>(width) * height * 4));
        for (uint8& pair : mask.cells) {
            pair = 0xFF;
        }
    }

    void Set(uint32 x, uint32 y, uint8 color) noexcept {
        uint8& pair = mask.cells[MaterialMaskRowBytes(mask.width) * y + x / 2];
        pair = x % 2 == 0 ? static_cast<uint8>((pair & 0xF0) | color)
                          : static_cast<uint8>((pair & 0x0F) | (color << 4));
    }

    void Set(uint32 x, uint32 y, MaterialMaskColor color) noexcept {
        Set(x, y, static_cast<uint8>(color));
    }

    Color At(uint32 x, uint32 y) const noexcept {
        const uint8* pixel = image.pixels.Data() + (static_cast<usize>(y) * image.width + x) * 4;
        return Color(pixel[0], pixel[1], pixel[2], pixel[3]);
    }

    SystemAllocator allocator;
    MaterialMaskData mask;
    raster::RasterImage image;
};

// 마스크 에셋 하나를 쿠킹해 AssetManager에 올린다. cells가 비면 그림이 없는 마스크다.
struct MaskJobRig {
    MaskJobRig() noexcept : rig(env), file(env.allocator) {
    }

    bool Prepare(uint32 width, uint32 height, Span<const uint8> cells) noexcept {
        if (!env.Ready() || !RegisterPhysicsAssetsTypes(env.modules)) {
            return false;
        }

        ObjectRegistry& source = *env.source;
        auto package =
            NewPackage(source, source.OwnerAccess(), FixedId(MaskAssetId), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle asset =
            Make<PhysicalMaterialMask>(source, MaskType(), package.Value().Handle(), "");
        TestBulkSource bulk;
        const bool filled = WithBorrow<PhysicalMaterialMask>(
            source, asset, [&](PhysicalMaterialMask& mask) noexcept {
                mask.width = width;
                mask.height = height;
                if (!cells.IsEmpty()) {
                    mask.cells = bulk.Add(1, cells);
                }

                return true;
            });
        PackageWriteOptions options = CookedOptions();
        options.bulkSource = &bulk;
        file = Write(env.allocator, source, package.Value().Handle(), options);
        if (!filled || file.IsEmpty()) {
            return false;
        }

        rig.scene.Add(MaskAssetId).cookedPackage = file.View();
        return rig.Cook() && rig.Start();
    }

    // 일감을 만들어 로드를 끝낸다. 로드가 끝나기 전에는 준비되지 않는다.
    UniquePtr<editor::AssetThumbnailJob> LoadedJob() noexcept {
        auto job = MakeMaterialMaskThumbnail({.allocator = env.allocator,
                                              .asset = FixedId(MaskAssetId),
                                              .type = MaskType(),
                                              .assets = rig.manager.Get(),
                                              .maxSize = MaskJobSize});
        if (!job) {
            return {};
        }

        IntVec2 size;
        auto waiting = job.Value()->Prepare(size);
        if (!waiting || waiting.Value() || !rig.Settle()) {
            return {};
        }

        return Move(job.Value());
    }

    static TypeId MaskType() noexcept {
        return ObjectTypeIdOf<PhysicalMaterialMask>();
    }

    AssetEnv env;
    ManagerRig rig;
    Array<uint8> file;
};

} // namespace

TEST(MaterialMaskThumbnail_Size) {
    CHECK(MaterialMaskThumbnailSize(64, 64, 256) == IntVec2(256, 256));
    CHECK(MaterialMaskThumbnailSize(1024, 512, 256) == IntVec2(256, 128));
    CHECK(MaterialMaskThumbnailSize(3, 6, 256) == IntVec2(128, 256));
    CHECK(MaterialMaskThumbnailSize(8192, 1, 256) == IntVec2(256, 1));
    CHECK(MaterialMaskThumbnailSize(1, 1, 256) == IntVec2(256, 256));
}

// 키울 때는 텍셀의 경계가 그대로다. 색 번호마다 자기 색이고 모르는 텍셀은 회색이다.
TEST(MaterialMaskThumbnail_EnlargesTexels) {
    MaskPicture picture(3, 3, 9, 9);
    const Color wanted[] = {Color(255, 0, 0),     Color(0, 255, 0),   Color(0, 0, 255),
                            Color(0, 255, 255),   Color(255, 0, 255), Color(255, 255, 0),
                            Color(255, 255, 255), Color(0, 0, 0),     UnknownColor};
    for (uint32 index = 0; index < MaterialMaskColorCount; ++index) {
        picture.Set(index % 3, index / 3, static_cast<uint8>(index));
    }

    PaintMaterialMask(picture.mask, picture.image);
    for (uint32 y = 0; y < 9; ++y) {
        for (uint32 x = 0; x < 9; ++x) {
            CHECK(picture.At(x, y) == wanted[(y / 3) * 3 + x / 3]);
        }
    }
}

// 줄일 때는 덮은 텍셀을 평균하고, 다른 픽셀의 텍셀은 섞지 않는다.
TEST(MaterialMaskThumbnail_AveragesTexels) {
    MaskPicture picture(4, 2, 2, 1);
    picture.Set(0, 0, MaterialMaskColor::White);
    picture.Set(1, 0, MaterialMaskColor::Black);
    picture.Set(0, 1, MaterialMaskColor::Black);
    picture.Set(1, 1, MaterialMaskColor::White);
    for (uint32 y = 0; y < 2; ++y) {
        picture.Set(2, y, MaterialMaskColor::Red);
        picture.Set(3, y, MaterialMaskColor::Red);
    }

    PaintMaterialMask(picture.mask, picture.image);
    CHECK(picture.At(0, 0) == Color(128, 128, 128));
    CHECK(picture.At(1, 0) == Color(255, 0, 0));

    // 넓은 마스크는 고르게 고른 텍셀만 읽는다. 한 색이면 그 색이다.
    MaskPicture wide(64, 64, 2, 2);
    for (uint32 y = 0; y < 64; ++y) {
        for (uint32 x = 0; x < 64; ++x) {
            wide.Set(x, y, x < 32 ? MaterialMaskColor::Green : MaterialMaskColor::Blue);
        }
    }

    PaintMaterialMask(wide.mask, wide.image);
    CHECK(wide.At(0, 0) == Color(0, 255, 0) && wide.At(0, 1) == Color(0, 255, 0));
    CHECK(wide.At(1, 0) == Color(0, 0, 255) && wide.At(1, 1) == Color(0, 0, 255));
}

// 로드한 패키지의 텍셀로 그린다. 일감을 놓으면 에셋도 놓는다.
TEST(MaterialMaskThumbnail_JobPaintsLoadedAsset) {
    // 위 행 빨강·초록·파랑, 아래 행 검정·모르는 색·흰색이다. 낮은 4 bit가 왼쪽이다.
    const uint8 cells[] = {0x10, 0xF2, 0xF7, 0xF6};
    const Color wanted[] = {Color(255, 0, 0), Color(0, 255, 0), Color(0, 0, 255),
                            Color(0, 0, 0),   UnknownColor,     Color(255, 255, 255)};
    MaskJobRig mask;
    REQUIRE(mask.Prepare(3, 2, cells));
    {
        UniquePtr<editor::AssetThumbnailJob> job = mask.LoadedJob();
        REQUIRE(job);
        IntVec2 size;
        auto ready = job->Prepare(size);
        REQUIRE(ready && ready.Value());
        REQUIRE(size == IntVec2(6, 4));
        // 다시 불러도 같다.
        auto again = job->Prepare(size);
        CHECK(again && again.Value() && size == IntVec2(6, 4));

        MaskPicture picture(1, 1, 6, 4);
        editor::AssetThumbnailPixelJob* pixels = job->AsPixelJob();
        REQUIRE(pixels != nullptr);
        REQUIRE(pixels->Paint(picture.image));
        for (uint32 y = 0; y < 4; ++y) {
            for (uint32 x = 0; x < 6; ++x) {
                CHECK(picture.At(x, y) == wanted[(y / 2) * 3 + x / 2]);
            }
        }
    }

    REQUIRE(mask.rig.Settle());
    CHECK(mask.rig.UnitCount() == 0);
}

// 그림이 없는 마스크는 Unsupported(종류 아이콘이 남는다), 크기와 길이가 다른 텍셀은
// CorruptData다. 준비되지 않은 일감은 그리지 않고, AssetManager가 없으면 만들지 못한다.
TEST(MaterialMaskThumbnail_JobRejects) {
    const auto prepares = [](uint32 width, uint32 height, Span<const uint8> cells) noexcept {
        MaskJobRig mask;
        CHECK(mask.Prepare(width, height, cells));
        UniquePtr<editor::AssetThumbnailJob> job = mask.LoadedJob();
        CHECK(job);
        if (!job) {
            return ErrorCode::None;
        }

        IntVec2 size;
        auto ready = job->Prepare(size);
        MaskPicture picture(1, 1, 1, 1);
        CHECK(job->AsPixelJob()->Paint(picture.image).Error() == ErrorCode::NotReady);
        return ready ? ErrorCode::None : ready.Error();
    };
    const uint8 cells[] = {0x10, 0xF2};
    CHECK(prepares(0, 0, {}) == ErrorCode::Unsupported);
    CHECK(prepares(3, 2, cells) == ErrorCode::CorruptData);

    SystemAllocator allocator;
    CHECK(
        MakeMaterialMaskThumbnail(
            {.allocator = allocator, .asset = FixedId(MaskAssetId), .type = MaskJobRig::MaskType()})
            .Error() == ErrorCode::NotReady);
}

} // namespace material_mask_thumbnail_tests_file
