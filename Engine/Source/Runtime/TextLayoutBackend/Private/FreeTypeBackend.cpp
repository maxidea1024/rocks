// FreeType·HarfBuzz·ICU·msdfgen backend다(Docs/Design/Font 6.2·6.8절). face는 FreeTypeFace가 한다.
#include "FontDistanceField.h"
#include "FreeTypeFace.h"
#include "FreeTypeStream.h"
#include "IcuText.h"
#include "TextLibraries.h"

#include <TextLayoutBackend/TextLayoutBackend.h>
#include <freetype/freetype.h>
#include <freetype/ftmodapi.h>
#include <stddef.h>
#include <string.h>

namespace rocks::text {

namespace {

// FreeType 블록 정렬(malloc과 같은 보장)이다.
constexpr usize FreeTypeBlockAlignment = alignof(max_align_t);

struct FreeTypeMemory {
    FT_MemoryRec_ record{};
};

void* FreeTypeAlloc(FT_Memory memory, long size) {
    Result<void*> block = static_cast<Allocator*>(memory->user)
                              ->Allocate(static_cast<usize>(size), FreeTypeBlockAlignment);
    return block ? block.Value() : nullptr;
}

void FreeTypeFree(FT_Memory memory, void* block) {
    if (block != nullptr) {
        (void)static_cast<Allocator*>(memory->user)->Deallocate(block);
    }
}

// FreeType이 이전 크기를 주므로 새 블록에 옮기고 이전 블록을 놓는다.
void* FreeTypeRealloc(FT_Memory memory, long currentSize, long newSize, void* block) {
    void* resized = FreeTypeAlloc(memory, newSize);
    if (resized != nullptr && block != nullptr) {
        memcpy(resized, block, static_cast<size_t>(currentSize < newSize ? currentSize : newSize));
        FreeTypeFree(memory, block);
    }

    return resized;
}

class FreeTypeBackend final : public TextBackend {
public:
    explicit FreeTypeBackend(Allocator& allocator) noexcept : allocator_(allocator) {
        memory_.record.user = &allocator_;
        memory_.record.alloc = FreeTypeAlloc;
        memory_.record.free = FreeTypeFree;
        memory_.record.realloc = FreeTypeRealloc;
    }

    ~FreeTypeBackend() override {
        if (library_ != nullptr) {
            FT_Done_Library(library_);
        }
    }

    Result<void> Create() noexcept {
        if (FT_New_Library(&memory_.record, &library_) != FT_Err_Ok) {
            library_ = nullptr;
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        FT_Add_Default_Modules(library_);
        FT_Set_Default_Properties(library_);
        return Result<void>::Success();
    }

    Result<int32> CountSubFaces(const FontFaceData& data) noexcept override {
        FT_StreamRec stream{};
        // face 번호 −1은 face를 만들지 않고 하위 face 수만 알아낸다(FreeType 규약).
        auto opened = detail::OpenFreeTypeFace(library_, data, -1, stream);
        if (!opened) {
            return Result<int32>::Failure(opened.Error());
        }

        const int32 count = static_cast<int32>(opened.Value()->num_faces);
        FT_Done_Face(opened.Value());
        return Result<int32>::Success(count);
    }

    Result<UniquePtr<BackendFace>> OpenFace(const FontFaceDesc& desc) noexcept override {
        using Opened = Result<UniquePtr<BackendFace>>;
        if (desc.data.Get() == nullptr || desc.subFaceIndex < 0) {
            return Opened::Failure(ErrorCode::InvalidArgument);
        }

        auto made = UniquePtr<detail::FreeTypeFace>::TryMake(allocator_, library_, desc);
        if (!made) {
            return Opened::Failure(made.Error());
        }

        if (auto opened = made.Value()->Open(); !opened) {
            return Opened::Failure(opened.Error());
        }

        return Opened::Success(UniquePtr<BackendFace>(Move(made.Value())));
    }

    Result<void> FindBoundaries(TextBoundaryKind kind, StringView utf8, StringView culture,
                                Array<usize>& out) noexcept override {
        return detail::FindBoundaries(kind, utf8, culture, out);
    }

    Result<void> ResolveBidi(StringView utf8, TextBaseDirection base, Array<BidiRun>& out,
                             bool& rightToLeft) noexcept override {
        return detail::ResolveBidi(utf8, base, out, rightToLeft);
    }

    Result<void> GenerateDistanceField(const GlyphGeometry& geometry,
                                       const DistanceFieldRequest& request,
                                       GlyphBitmap& out) const noexcept override {
        return detail::GenerateGlyphDistanceField(geometry, request, out);
    }

private:
    Allocator& allocator_;
    FreeTypeMemory memory_;
    FT_Library library_ = nullptr;
};

} // namespace

Result<void> InitializeTextLibraries(Span<const uint8> icuData) noexcept {
    return detail::Initialize(icuData);
}

Result<UniquePtr<TextBackend>> CreateTextBackend(const TextBackendOptions& options) noexcept {
    if (options.allocator == nullptr) {
        return Result<UniquePtr<TextBackend>>::Failure(ErrorCode::InvalidArgument);
    }

    if (!detail::IsInitialized()) {
        return Result<UniquePtr<TextBackend>>::Failure(ErrorCode::NotReady);
    }

    auto made = UniquePtr<FreeTypeBackend>::TryMake(*options.allocator, *options.allocator);
    if (!made) {
        return Result<UniquePtr<TextBackend>>::Failure(made.Error());
    }

    if (auto created = made.Value()->Create(); !created) {
        return Result<UniquePtr<TextBackend>>::Failure(created.Error());
    }

    return Result<UniquePtr<TextBackend>>::Success(UniquePtr<TextBackend>(Move(made.Value())));
}

} // namespace rocks::text
