// FreeType·HarfBuzz·ICU·msdfgen backend다(Docs/Design/Font 6.2·6.8절). face는 FreeTypeFace가 한다.
#include "FontDistanceField.h"
#include "FreeTypeFace.h"
#include "FreeTypeLibrary.h"
#include "FreeTypeStream.h"
#include "IcuText.h"
#include "TextLibraries.h"

#include <TextLayoutBackend/TextLayoutBackend.h>
#include <freetype/freetype.h>

namespace rocks::text {

namespace {

class FreeTypeBackend final : public TextBackend {
public:
    explicit FreeTypeBackend(Allocator& allocator) noexcept
        : allocator_(allocator), library_(allocator) {
    }

    Result<void> Create() noexcept {
        return library_.Create();
    }

    Result<int32> CountSubFaces(const FontFaceData& data) noexcept override {
        FT_StreamRec stream{};
        // face 번호 −1은 face를 만들지 않고 하위 face 수만 알아낸다(FreeType 규약).
        auto opened = detail::OpenFreeTypeFace(library_.Get(), data, -1, stream);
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

        auto made = UniquePtr<detail::FreeTypeFace>::TryMake(allocator_, library_.Get(), desc);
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
    detail::FreeTypeLibrary library_;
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
