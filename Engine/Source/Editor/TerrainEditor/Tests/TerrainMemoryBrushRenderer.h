#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainBrushRenderer.h>
#include <TestSupport/Test.h>

// GPU 대신 메모리에 그리는 스크립트 brush의 접점이다(Docs/Design/Terrain 18.12절). 요청은 부른
// 자리에서 하고, 묶음은 시험이 Complete를 부를 때 끝난다.
namespace rocks::test::terrain_editor {

class MemoryBrushRenderer final : public TerrainBrushRenderer {
public:
    bool IsReady() const noexcept override {
        return isReady;
    }

    uint64 ConnectionSerial() const noexcept override {
        return connection;
    }

    Result<RenderTargetRef> Create(TerrainBrushTarget kind, int32 sizeX,
                                   int32 sizeY) noexcept override {
        using TargetResult = Result<RenderTargetRef>;
        if (createError != ErrorCode::None) {
            return TargetResult::Failure(createError);
        }

        Image image;
        image.kind = kind;
        image.target.runtime.store = 1;
        image.target.runtime.slot.index = static_cast<uint32>(created);
        image.target.runtime.slot.generation = 1;
        const usize texel = kind == TerrainBrushTarget::Height ? sizeof(float) : sizeof(uint8);
        CHECK(image.bytes.TryResize(static_cast<usize>(sizeX) * static_cast<usize>(sizeY) * texel));
        const RenderTargetRef target = image.target;
        CHECK(images_.TryPushBack(Move(image)));
        ++created;
        return TargetResult::Success(target);
    }

    void Release(const RenderTargetRef& target) noexcept override {
        for (usize index = 0; index < images_.Size(); ++index) {
            if (images_[index].target == target) {
                CHECK(images_.TryRemoveAt(index));
                return;
            }
        }

        // 만들지 않았거나 이미 놓은 것이다.
        CHECK(false);
    }

    Result<uint64> BeginGroup() noexcept override {
        CHECK(open_ == 0 && drawing_ == 0);
        open_ = ++groups;
        error_ = ErrorCode::None;
        protected_ = {};
        reads_.Clear();
        return Result<uint64>::Success(open_);
    }

    ErrorCode GroupError() const noexcept override {
        return error_;
    }

    Result<void> EndGroup(TerrainBrushDrawDone&& done) noexcept override {
        CHECK(open_ != 0);
        drawing_ = open_;
        open_ = 0;
        done_ = Move(done);
        return Result<void>::Success();
    }

    void CancelGroup(uint64 group) noexcept override {
        if (group == 0 || (group != open_ && group != drawing_)) {
            return;
        }

        ++cancelled;
        open_ = 0;
        drawing_ = 0;
        done_ = {};
        reads_.Clear();
    }

    Result<void> Upload(const RenderTargetRef& target, int32, int32,
                        render::RenderBlob&& pixels) noexcept override {
        Image* const image = Find(target);
        CHECK(open_ != 0 && image != nullptr && image->bytes.Size() == pixels.Size());
        if (image != nullptr && image->bytes.Size() == pixels.Size()) {
            platform::MemoryCopy(image->bytes.Data(), pixels.View().Data(), pixels.Size());
        }

        return Result<void>::Success();
    }

    Result<void> Copy(const RenderTargetRef& destination,
                      const RenderTargetRef& source) noexcept override {
        Image* const to = Find(destination);
        Image* const from = Find(source);
        CHECK(open_ != 0 && to != nullptr && from != nullptr && to != from);
        if (to != nullptr && from != nullptr) {
            CHECK(to->kind == from->kind && to->bytes.Size() == from->bytes.Size());
            platform::MemoryCopy(to->bytes.Data(), from->bytes.Data(), to->bytes.Size());
        }

        return Result<void>::Success();
    }

    void Protect(const RenderTargetRef& target) noexcept override {
        protected_ = target;
    }

    Result<uint64> Read(const RenderTargetRef& target) noexcept override {
        const Image* const image = Find(target);
        CHECK(open_ != 0 && image != nullptr);
        Array<uint8> pixels(TerrainAllocator());
        if (image != nullptr) {
            CHECK(pixels.TryAppend(image->bytes.View()));
        }

        CHECK(reads_.TryPushBack(Move(pixels)));
        return Result<uint64>::Success(static_cast<uint64>(reads_.Size()));
    }

    Result<render::RenderBlob> TakeRead(uint64 read) noexcept override {
        CHECK(read >= 1 && read <= reads_.Size());
        ++taken;
        return render::RenderBlob::TryCopy(TerrainAllocator(),
                                           reads_[static_cast<usize>(read - 1)].View());
    }

    // brush가 부른다. target의 모든 높이를 draw(높이)로 바꾼다. 거절되면 묶음의 오류가 된다.
    template <class Fn>
    void DrawHeights(const RenderTargetRef& target, Fn&& draw) noexcept {
        Image* const image = Find(target);
        const ErrorCode refused = target == protected_ ? ErrorCode::InvalidArgument : drawError;
        if (open_ == 0 || image == nullptr || refused != ErrorCode::None) {
            error_ = error_ == ErrorCode::None ? refused : error_;
            return;
        }

        CHECK(image->kind == TerrainBrushTarget::Height);
        for (usize offset = 0; offset < image->bytes.Size(); offset += sizeof(float)) {
            float height = 0.0f;
            platform::MemoryCopy(&height, image->bytes.Data() + offset, sizeof(float));
            height = draw(height);
            platform::MemoryCopy(image->bytes.Data() + offset, &height, sizeof(float));
        }
    }

    // 기다리는 묶음을 끝낸다. 없으면 아무것도 하지 않는다.
    void Complete(ErrorCode error = ErrorCode::None) noexcept {
        if (drawing_ == 0) {
            return;
        }

        drawing_ = 0;
        TerrainBrushDrawDone done = Move(done_);
        done(error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error));
        reads_.Clear();
    }

    bool IsDrawing() const noexcept {
        return drawing_ != 0;
    }

    // 놓지 않은 render target의 수다.
    usize LiveCount() const noexcept {
        return images_.Size();
    }

    bool isReady = true;
    uint64 connection = 1;
    ErrorCode createError = ErrorCode::None;
    // brush의 그리기를 거절하는 오류다.
    ErrorCode drawError = ErrorCode::None;
    usize created = 0;
    uint64 groups = 0;
    uint32 cancelled = 0;
    uint32 taken = 0;

private:
    struct Image {
        RenderTargetRef target;
        TerrainBrushTarget kind = TerrainBrushTarget::Height;
        Array<uint8> bytes{TerrainAllocator()};
    };

    Image* Find(const RenderTargetRef& target) noexcept {
        for (Image& image : images_) {
            if (image.target == target) {
                return &image;
            }
        }

        return nullptr;
    }

    Array<Image> images_{TerrainAllocator()};
    Array<Array<uint8>> reads_{TerrainAllocator()};
    TerrainBrushDrawDone done_;
    RenderTargetRef protected_;
    uint64 open_ = 0;
    uint64 drawing_ = 0;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::test::terrain_editor

#endif // ROCKS_WITH_EDITOR_DATA
