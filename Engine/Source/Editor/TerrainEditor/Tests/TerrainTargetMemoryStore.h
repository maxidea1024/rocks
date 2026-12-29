#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/Float16.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Object/AssetId.h>
#include <Platform/Memory.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>

#include "../Private/RenderTargets/TerrainTargetImage.h"
#include "../Private/RenderTargets/TerrainTargetStore.h"

// render target을 메모리에 담는 접점이다(Docs/Design/Terrain 17.8절). 기다림과 실패를 시험이
// 정한다.
namespace rocks::test::terrain_editor::target_support {

struct MemoryTarget {
    AssetId id;
    RenderTargetWriteTarget shape;
    Array<uint8> bytes{TerrainAllocator()};
    int32 users = 0;
    // 부른 차례다: C는 지우기, U는 올리기, F는 끝내기다.
    String calls{TerrainAllocator()};

    usize TexelBytes() const noexcept {
        return graphics::GetPixelFormatInfo(shape.format).blockBytes;
    }

    TerrainTargetImage Image() const noexcept {
        return {.format = shape.format,
                .size = {.width = static_cast<int32>(shape.width),
                         .height = static_cast<int32>(shape.height)},
                .bytes = bytes.View()};
    }
};

class MemoryTargetStore final : public TerrainTargetStore {
public:
    // id의 render target을 만든다. 내용은 0이고 쓴 적이 있는 것으로 본다. 앞서 Find가 준 포인터는
    // 무효다.
    void Add(const AssetId& id, graphics::PixelFormat format, int32 width, int32 height) noexcept {
        MemoryTarget target;
        target.id = id;
        target.shape.format = format;
        target.shape.width = static_cast<uint32>(width);
        target.shape.height = static_cast<uint32>(height);
        target.shape.isWritten = true;
        const usize count = static_cast<usize>(width) * static_cast<usize>(height);
        CHECK(target.bytes.TryResize(count * target.TexelBytes()));
        CHECK(targets.TryPushBack(Move(target)));
    }

    MemoryTarget* Find(const AssetId& id) noexcept {
        for (MemoryTarget& target : targets) {
            if (target.id == id) {
                return &target;
            }
        }

        return nullptr;
    }

    bool IsAttached() const noexcept override {
        return isAttached;
    }

    bool IsReady() const noexcept override {
        return isReady;
    }

    Result<void> Acquire(const AssetId& id) noexcept override {
        MemoryTarget* target = Find(id);
        if (target == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        ++target->users;
        return Result<void>::Success();
    }

    void Release(const AssetId& id) noexcept override {
        MemoryTarget* target = Find(id);
        CHECK(target != nullptr && target->users > 0);
        if (target != nullptr) {
            --target->users;
        }
    }

    Result<RenderTargetWriteTarget> Describe(const AssetId& id) noexcept override {
        using Shape = Result<RenderTargetWriteTarget>;
        if (loadFrames > 0) {
            --loadFrames;
            return Shape::Failure(ErrorCode::NotReady);
        }

        const MemoryTarget* target = Find(id);
        CHECK(target != nullptr && target->users > 0);
        return describeError ? Shape::Failure(*describeError) : Shape::Success(target->shape);
    }

    Result<void> Clear(const AssetId& id, const LinearColor& color) noexcept override {
        CHECK(color == LinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        MemoryTarget& target = *Find(id);
        Note(target, "C");
        const usize texelBytes = target.TexelBytes();
        for (usize at = 0; at < target.bytes.Size(); at += texelBytes) {
            WriteBlack(target.shape.format, target.bytes.Data() + at, texelBytes);
        }

        return Result<void>::Success();
    }

    Result<void> Upload(const AssetId& id, const TerrainFileSize& size, usize rowBytes,
                        Span<const uint8> bytes) noexcept override {
        MemoryTarget& target = *Find(id);
        if (uploadError) {
            return Result<void>::Failure(*uploadError);
        }

        Note(target, "U");
        const usize width = static_cast<usize>(size.width) * target.TexelBytes();
        const usize targetRow = static_cast<usize>(target.shape.width) * target.TexelBytes();
        CHECK(width <= targetRow && width <= rowBytes &&
              size.height <= static_cast<int32>(target.shape.height) &&
              bytes.Size() == rowBytes * static_cast<usize>(size.height));
        for (usize y = 0; y < static_cast<usize>(size.height); ++y) {
            platform::MemoryCopy(target.bytes.Data() + y * targetRow, bytes.Data() + y * rowBytes,
                                 width);
        }

        return Result<void>::Success();
    }

    Result<void> Finish(const AssetId& id) noexcept override {
        Note(*Find(id), "F");
        return Result<void>::Success();
    }

    Result<uint64> Read(const AssetId& id) noexcept override {
        if (requestError) {
            return Result<uint64>::Failure(*requestError);
        }

        // 읽어 달라고 할 때의 내용이다. 그 뒤에 바뀐 것은 보이지 않는다.
        const MemoryTarget& target = *Find(id);
        auto pixels = render::RenderBlob::TryCopy(TerrainAllocator(), target.bytes.View());
        CHECK(pixels && !pending);
        pending = RenderTargetRead{
            .width = target.shape.width,
            .height = target.shape.height,
            .format = target.shape.format,
            .rowBytes = static_cast<uint32>(target.shape.width * target.TexelBytes()),
            .pixels = Move(pixels.Value())};
        return Result<uint64>::Success(++lastNumber);
    }

    Result<RenderTargetRead> Take(uint64 number) noexcept override {
        using Read = Result<RenderTargetRead>;
        CHECK(number == lastNumber && pending);
        if (readFrames > 0) {
            --readFrames;
            return Read::Failure(ErrorCode::NotReady);
        }

        RenderTargetRead taken = Move(*pending);
        pending.Reset();
        return readError ? Read::Failure(*readError) : Read::Success(Move(taken));
    }

    void Cancel(uint64 number) noexcept override {
        CHECK(number == lastNumber && pending);
        pending.Reset();
        ++cancels;
    }

    // 모든 render target의 사용자 수다.
    int32 Users() const noexcept {
        int32 users = 0;
        for (const MemoryTarget& target : targets) {
            users += target.users;
        }

        return users;
    }

    Array<MemoryTarget> targets{TerrainAllocator()};
    bool isAttached = true;
    bool isReady = true;
    // Describe와 Take가 NotReady를 낼 횟수다.
    int32 loadFrames = 0;
    int32 readFrames = 0;
    Optional<ErrorCode> describeError;
    Optional<ErrorCode> uploadError;
    Optional<ErrorCode> requestError;
    Optional<ErrorCode> readError;
    // 가져가지도 취소하지도 않은 읽기다.
    Optional<RenderTargetRead> pending;
    uint64 lastNumber = 0;
    uint32 cancels = 0;

private:
    static void Note(MemoryTarget& target, StringView call) noexcept {
        CHECK(target.calls.TryAppend(call));
    }

    // R, G, B가 0이고 알파가 1인 텍셀이다.
    static void WriteBlack(graphics::PixelFormat format, uint8* texel, usize texelBytes) noexcept {
        for (usize index = 0; index < texelBytes; ++index) {
            texel[index] = 0;
        }

        constexpr usize AlphaIndex = 3;
        if (format == graphics::PixelFormat::RGBA8Unorm) {
            texel[AlphaIndex] = 0xff;
        } else if (format == graphics::PixelFormat::RGBA16Float) {
            const uint16 one = Float16::FromFloat(1.0f).bits;
            platform::MemoryCopy(texel + AlphaIndex * sizeof(one), &one, sizeof(one));
        } else if (format == graphics::PixelFormat::RGBA32Float) {
            const float one = 1.0f;
            platform::MemoryCopy(texel + AlphaIndex * sizeof(one), &one, sizeof(one));
        }
    }
};

} // namespace rocks::test::terrain_editor::target_support
