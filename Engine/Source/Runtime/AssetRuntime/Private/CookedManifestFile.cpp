#include "CookedManifestFileInternal.h"

#include <Base/Compiler.h>
#include <Core/FileError.h>
#include <Core/Text/String.h>

// 쿠킹 매니페스트 열기 정책의 구현이다(Docs/Design/ContentSigning.ko.md 7절 4).
namespace rocks {

namespace {

// 단계 이름을 stage에 쓰고 error로 실패한다.
Result<CookedManifest> ManifestFileStageFailure(StringBuilderBase& stage, StringView name,
                                                ErrorCode error) noexcept {
    stage.Clear();
    (void)stage.TryAppend(name);
    return Result<CookedManifest>::Failure(error);
}

// `<cookedRoot>/<name>`을 path에 만든다.
Result<void> MakeManifestFilePath(StringView cookedRoot, StringView name, String& path) noexcept {
    path.Clear();
    if (auto built = path.TryAppend(cookedRoot); !built) {
        return built;
    }

    if (auto built = path.TryAppend("/"); !built) {
        return built;
    }

    return path.TryAppend(name);
}

} // namespace

namespace asset_runtime_detail {

Result<void> ReadManifestFile(platform::FileSystem& files, StringView path, uint64 maxBytes,
                              Array<uint8>& out) noexcept {
    bool exists = false;
    if (auto checked = files.FileExists(path.Data(), path.ByteCount(), exists); !checked) {
        return Result<void>::Failure(FileErrorCode(checked));
    }

    if (!exists) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    platform::File file;
    if (auto opened =
            file.Open(files, path.Data(), path.ByteCount(), platform::FileOpenMode::ReadExisting);
        !opened) {
        return Result<void>::Failure(FileErrorCode(opened));
    }

    uint64 size = 0;
    platform::FileStatus status = file.Size(size);
    ErrorCode error = status ? ErrorCode::None : FileErrorCode(status);
    if (error == ErrorCode::None && size > maxBytes) {
        error = ErrorCode::CapacityExceeded;
    }

    if (error == ErrorCode::None) {
        if (auto resized = out.TryResize(static_cast<usize>(size)); !resized) {
            error = resized.Error();
        }
    }

    if (error == ErrorCode::None && size != 0) {
        status = file.ReadExact(out.Data(), static_cast<usize>(size)).status;
        error = status ? ErrorCode::None : FileErrorCode(status);
    }

    const platform::FileStatus closed = file.Close();
    if (error == ErrorCode::None && !closed) {
        error = FileErrorCode(closed);
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

Result<CookedManifest> OpenCookedManifestAs(Allocator& allocator, platform::FileSystem& files,
                                            StringView cookedRoot, const ContentTrust* trust,
                                            bool requiresSignature, StringBuilderBase& stage,
                                            CookedManifestOpenInfo& info) noexcept {
    info = CookedManifestOpenInfo{};
    String path(allocator);
    if (auto built = MakeManifestFilePath(cookedRoot, ContentEnvelopeFileName, path); !built) {
        return ManifestFileStageFailure(stage, "manifest path", built.Error());
    }

    // 봉투가 있으면 그것만 읽어 검증하고 같은 버퍼의 매니페스트 byte를 쓴다.
    Array<uint8> bytes(allocator);
    Span<const uint8> manifestBytes;
    auto envelope = ReadManifestFile(files, path.View(), ContentEnvelopeMaxBytes, bytes);
    if (envelope) {
        if (trust == nullptr) {
            return ManifestFileStageFailure(stage, "content trust", ErrorCode::InvalidArgument);
        }

        ContentEnvelopeInfo envelopeInfo;
        auto verified =
            VerifyContentEnvelope(allocator, bytes.View(), *trust, &envelopeInfo, &info.diagnostic);
        if (!verified) {
            // 걸린 봉투 칸을 단계 이름에 담는다(4절 "단계는 진단 로그에만").
            stage.Clear();
            (void)stage.TryAppendFormat("content signature ({})",
                                        ContentEnvelopeFieldName(static_cast<ContentEnvelopeField>(
                                            info.diagnostic.section)));
            return Result<CookedManifest>::Failure(verified.Error());
        }

        manifestBytes = verified.Value();
        info.contentSigned = true;
        info.contentVersion = envelopeInfo.contentVersion;
    } else if (envelope.Error() != ErrorCode::NotFound) {
        return ManifestFileStageFailure(stage, "content signature read", envelope.Error());
    } else if (requiresSignature) {
        // 출시 빌드는 서명된 콘텐츠만 쓴다(CS5).
        return ManifestFileStageFailure(stage, "content signature", ErrorCode::NotFound);
    } else {
        info.readsUnsigned = true;
        if (auto built = MakeManifestFilePath(cookedRoot, CookedManifestFileName, path); !built) {
            return ManifestFileStageFailure(stage, "manifest path", built.Error());
        }

        if (auto read = ReadManifestFile(files, path.View(), CookedManifestMaxFileBytes, bytes);
            !read) {
            return ManifestFileStageFailure(stage, "manifest read", read.Error());
        }

        manifestBytes = bytes.View();
    }

    auto manifest = ReadCookedManifest(allocator, manifestBytes, &info.diagnostic);
    if (!manifest) {
        return ManifestFileStageFailure(stage, "manifest parse", manifest.Error());
    }

    return manifest;
}

} // namespace asset_runtime_detail

Result<CookedManifest> OpenCookedManifest(Allocator& allocator, platform::FileSystem& files,
                                          StringView cookedRoot, const ContentTrust* trust,
                                          StringBuilderBase& stage,
                                          CookedManifestOpenInfo& info) noexcept {
    return asset_runtime_detail::OpenCookedManifestAs(allocator, files, cookedRoot, trust,
                                                      IsReleaseBuild, stage, info);
}

} // namespace rocks
