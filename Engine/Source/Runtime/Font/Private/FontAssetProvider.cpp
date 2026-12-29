#include "FontAssetSource.h"
#include "FontLog.h"
#include "FontSpecBuilder.h"

#include <AssetRuntime/Package.h>
#include <Font/FontAssetProvider.h>
#include <Font/FontFace.h>

namespace rocks {

namespace {

// 원본을 읽는 방법이다(Docs/Design/Font 13.6절의 표).
Result<text::FontFaceDataKind> FaceDataKindOf(const Package& package,
                                              const FontFace& face) noexcept {
    using Out = Result<text::FontFaceDataKind>;
    if (face.sourceData.IsEmpty()) {
        return Out::Success(text::FontFaceDataKind::Absent);
    }

    if (package.BulkStore() != nullptr) {
        return Out::Success(text::FontFaceDataKind::Memory);
    }

    auto slot = package.BulkSlot(face.sourceData);
    if (!slot) {
        return Out::Failure(slot.Error());
    }

    if (!slot.Value().streamed) {
        return Out::Success(text::FontFaceDataKind::Memory);
    }

    return Out::Success(face.loadingPolicy == FontLoadingPolicy::Stream
                            ? text::FontFaceDataKind::Stream
                            : text::FontFaceDataKind::Deferred);
}

} // namespace

FontAssetProvider::~FontAssetProvider() noexcept {
    Shutdown();
}

Result<UniquePtr<ResolvedFontSpec>> FontAssetProvider::Resolve(const AssetLease& font) noexcept {
    using Out = Result<UniquePtr<ResolvedFontSpec>>;
    if (shutDown_) {
        return Out::Failure(ErrorCode::ShuttingDown);
    }

    ForgetUnusedFaces();
    Array<AssetLease> dependencies(allocator_);
    if (auto listed = assets_.AppendLoadedHardDependencies(font, dependencies); !listed) {
        return Out::Failure(listed.Error());
    }

    auto made = UniquePtr<ResolvedFontSpec>::TryMake(allocator_, allocator_);
    if (!made) {
        return Out::Failure(made.Error());
    }

    auto built = Result<void>::Success();
    auto opened = assets_.With(font, [&](ObjectHandle object) noexcept {
        built = FontSpecBuilder(allocator_, *this, font, dependencies.View(), *made.Value())
                    .Build(object);
    });
    if (!opened) {
        return Out::Failure(opened.Error());
    }

    return built ? Move(made) : Out::Failure(built.Error());
}

void FontAssetProvider::Shutdown() noexcept {
    shutDown_ = true;
    for (const FaceRecord& record : faces_) {
        if (SharedPtr<text::FontFaceData> data = record.closable.Lock()) {
            if (auto closed = data->Close(); !closed) {
                Log::Error(LogFont, "Font face {Asset} couldn't be closed ({Error})", record.asset,
                           ErrorCodeName(closed.Error()));
            }
        }
    }

    faces_.Reset();
}

usize FontAssetProvider::LiveFaceCount() const noexcept {
    usize count = 0;
    for (const FaceRecord& record : faces_) {
        count += record.data.IsExpired() ? 0 : 1;
    }

    return count;
}

Result<SharedPtr<const text::FontFaceData>>
FontAssetProvider::AcquireFace(const AssetLease& lease, const Package& package,
                               const FontFace& face) noexcept {
    using Out = Result<SharedPtr<const text::FontFaceData>>;
    auto kind = FaceDataKindOf(package, face);
    if (!kind) {
        return Out::Failure(kind.Error());
    }

    const bool hasSource = kind.Value() == text::FontFaceDataKind::Deferred ||
                           kind.Value() == text::FontFaceDataKind::Stream;
    for (const FaceRecord& record : faces_) {
        if (record.asset != lease.Asset() || record.kind != kind.Value() ||
            !record.source.SameContent(face.sourceData) ||
            (hasSource && record.package != lease.Package())) {
            continue;
        }

        if (SharedPtr<const text::FontFaceData> data = record.data.Lock()) {
            return Out::Success(Move(data));
        }
    }

    // 기록할 자리를 먼저 잡는다. 기록하지 못한 소스는 종료 때 닫을 수 없다.
    if (auto reserved = faces_.TryReserve(faces_.Size() + 1); !reserved) {
        return Out::Failure(reserved.Error());
    }

    SharedPtr<const text::FontFaceData> data;
    SharedPtr<text::FontFaceData> closable;
    if (auto made = MakeFaceData(lease, package, face, kind.Value(), data, closable); !made) {
        Log::Error(LogFont, "The font file of face {Asset} couldn't be read ({Error})",
                   lease.Asset(), ErrorCodeName(made.Error()));
        return Out::Failure(made.Error());
    }

    if (auto added = faces_.TryPushBack({.asset = lease.Asset(),
                                         .package = lease.Package(),
                                         .source = face.sourceData,
                                         .kind = kind.Value(),
                                         .data = data,
                                         .closable = closable});
        !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(Move(data));
}

Result<void> FontAssetProvider::MakeFaceData(const AssetLease& lease, const Package& package,
                                             const FontFace& face, text::FontFaceDataKind kind,
                                             SharedPtr<const text::FontFaceData>& data,
                                             SharedPtr<text::FontFaceData>& closable) noexcept {
    if (kind == text::FontFaceDataKind::Absent) {
        auto made = text::FontFaceData::TryCreateAbsent(allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        data = Move(made.Value());
        return Result<void>::Success();
    }

    if (kind == text::FontFaceDataKind::Memory) {
        auto bytes = package.BulkBytes(face.sourceData);
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        auto made = text::FontFaceData::TryCreate(allocator_, bytes.Value());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        data = Move(made.Value());
        return Result<void>::Success();
    }

    auto bulk = assets_.OpenStreamedBulk(lease, face.sourceData);
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    auto source = UniquePtr<FontAssetSource>::TryMake(allocator_, allocator_, assets_,
                                                      lease.Asset(), Move(bulk.Value()));
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    auto made = kind == text::FontFaceDataKind::Stream
                    ? text::FontFaceData::TryCreateStream(allocator_, Move(source.Value()))
                    : text::FontFaceData::TryCreateDeferred(allocator_, Move(source.Value()));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    closable = Move(made.Value());
    data = closable;
    return Result<void>::Success();
}

void FontAssetProvider::ForgetUnusedFaces() noexcept {
    for (usize index = faces_.Size(); index > 0; --index) {
        if (faces_[index - 1].data.IsExpired()) {
            (void)faces_.TryRemoveAtSwap(index - 1);
        }
    }
}

} // namespace rocks
