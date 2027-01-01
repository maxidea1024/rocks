#include "CookDependencyBudget.h"

#include <AssetCooker/CookPublish.h>
#include <AssetCooker/CookLocalizedVariants.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/FileError.h>

namespace rocks {

namespace {

constexpr LogCategory LogCookPublish{"AssetCooker"};

// 경로 조립 버퍼의 인라인 크기다(짧은 경로만 — 쿠킹 경로는 대개 allocator로 자란다. 경로 조립은
// 파일 IO에 비해 싸다).
constexpr usize CookPathInlineBytes = 64;
using PathBuilder = StringBuilder<CookPathInlineBytes>;

// 정렬된 경로 목록(String)과 경로(StringView)의 양방향 순서다(BinarySearch).
struct PathOrder {
    bool operator()(const String& left, StringView right) const noexcept {
        return StringView::CompareBytes(left.View(), right) < 0;
    }

    bool operator()(StringView left, const String& right) const noexcept {
        return StringView::CompareBytes(left, right.View()) < 0;
    }
};

bool EntryLess(const CookedManifestEntry& left, const CookedManifestEntry& right) noexcept {
    return GuidLess(left.asset.value, right.asset.value);
}

Result<void> AppendAll(StringBuilderBase& out, Span<const StringView> pieces) noexcept {
    for (StringView piece : pieces) {
        if (auto appended = out.TryAppend(piece); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// 매니페스트 항목의 bundle을 target에서 만든다.
Result<void> CopyBundles(const CookTarget& target, CookedManifestEntry& entry,
                         Allocator& allocator) noexcept {
    if (auto reserved = entry.bundles.TryReserve(target.bundles.Size()); !reserved) {
        return reserved;
    }

    for (const CookTargetBundle& bundle : target.bundles) {
        CookedManifestBundle copy(allocator);
        if (auto assigned = copy.name.TryAssign(bundle.name.View()); !assigned) {
            return assigned;
        }

        if (auto appended = copy.members.TryAppend(bundle.members.View()); !appended) {
            return appended;
        }

        (void)entry.bundles.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

// 항목을 깊이 복사한다(부분 쿠킹 병합).
Result<void> CopyEntry(const CookedManifestEntry& source, CookedManifestEntry& out,
                       Allocator& allocator) noexcept {
    out.asset = source.asset;
    out.type = source.type;
    out.packageHash = source.packageHash;
    out.packageBytes = source.packageBytes;
    out.bulkRawBytes = source.bulkRawBytes;
    out.sidecarBytes = source.sidecarBytes;
    out.sidecarHash = source.sidecarHash;
    out.optionalSidecarBytes = source.optionalSidecarBytes;
    out.optionalSidecarHash = source.optionalSidecarHash;
    out.cookKey = source.cookKey;
    out.contentHash = source.contentHash;
    out.flags = source.flags;
    if (auto assigned = out.pathHint.TryAssign(source.pathHint.View()); !assigned) {
        return assigned;
    }

    if (auto appended = out.dependencies.TryAppend(source.dependencies.View()); !appended) {
        return appended;
    }

    if (auto reserved = out.bundles.TryReserve(source.bundles.Size()); !reserved) {
        return reserved;
    }

    for (const CookedManifestBundle& bundle : source.bundles) {
        CookedManifestBundle copy(allocator);
        if (auto assigned = copy.name.TryAssign(bundle.name.View()); !assigned) {
            return assigned;
        }

        if (auto appended = copy.members.TryAppend(bundle.members.View()); !appended) {
            return appended;
        }

        (void)out.bundles.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

// 해시가 있어야 하는데 없거나 그 반대인 첫 항목을 out에 둔다(없으면 null). 항목을 옮기는 길 하나가
// 해시를 빠뜨리면 조용히 0이 되어 서버와 클라이언트가 다른 것을 알아채지 못한다. processors가
// null이면 보지 않는다. 오류: 처리기 조회 오류(NotFound 밖).
Result<void> FindInvalidContentHash(const CookedManifest& manifest,
                                    const CookProcessorTable* processors,
                                    const CookedManifestEntry*& out) noexcept {
    out = nullptr;
    if (processors == nullptr) {
        return Result<void>::Success();
    }

    for (const CookedManifestEntry& entry : manifest.entries) {
        auto processor = processors->Find(entry.type);
        if (!processor) {
            // 부분 쿠킹이 이어받은, 지금은 등록하지 않은 타입이다. 이 빌드가 읽을 수 없으므로
            // 서버와 클라이언트가 다르게 읽을 것도 없다.
            if (processor.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Result<void>::Failure(processor.Error());
        }

        const bool expected = processor.Value()->HasContentHash();
        if (expected == !(entry.contentHash == ContentHash{})) {
            continue;
        }

        Log::Error(LogCookPublish, "{Path} ({Id}) {Problem} a content hash; cook it again",
                   entry.pathHint.View(), entry.asset,
                   expected ? "lost" : "is not expected to have");
        out = &entry;
        return Result<void>::Success();
    }

    return Result<void>::Success();
}

// path 파일의 크기·SHA-256이다. 오류: 열기·읽기 IO 오류(FileErrorCode), 할당 실패.
Result<void> HashPath(platform::FileSystem& files, StringView path, Allocator& allocator,
                      ContentHash& digest, uint64& bytes) noexcept {
    Array<uint8> buffer(allocator);
    if (auto sized = buffer.TryResize(CookHashChunkBytes); !sized) {
        return sized;
    }

    platform::File file;
    if (auto opened =
            file.Open(files, path.Data(), path.ByteCount(), platform::FileOpenMode::ReadExisting);
        !opened) {
        return Result<void>::Failure(FileErrorCode(opened));
    }

    auto hashed = HashFileContent(file, buffer.View(), digest, bytes);
    (void)file.Close();
    return hashed;
}

// 기록 항목의 파일 하나가 디스크에 그대로 있는지 본다(재사용 판정). 확인 표지가 있으면 존재·
// 크기만(SHA 생략 — 22.4절 5 "AS5d 세부"), 없으면 크기·SHA-256까지 본다. 없거나 읽을 수 없거나
// 다르면 same은 거짓이다. 오류: 할당 실패뿐이다(IO 오류는 다시 쿠킹 사유).
Result<void> SameReusedFile(platform::FileSystem& files, StringView path, Allocator& allocator,
                            bool verified, uint64 expectedBytes, const ContentHash& expectedSha,
                            bool& same) noexcept {
    if (verified) {
        platform::FileInfo info;
        const platform::FileStatus status = files.Stat(path.Data(), path.ByteCount(), info);
        same = static_cast<bool>(status) && info.type == platform::FileType::File &&
               info.size == expectedBytes;
        return Result<void>::Success();
    }

    ContentHash digest;
    uint64 bytes = 0;
    auto hashed = HashPath(files, path, allocator, digest, bytes);
    if (!hashed && hashed.Error() == ErrorCode::OutOfMemory) {
        return hashed;
    }

    same = hashed && bytes == expectedBytes && digest == expectedSha;
    return Result<void>::Success();
}

// 디렉터리 열거 문맥이다(파일 이름·디렉터리 이름을 모은다 — 링크는 따라가지 않는다).
struct Listing {
    explicit Listing(Allocator& allocator) noexcept : files(allocator), directories(allocator) {
    }

    Array<String> files;
    Array<String> directories;
    ErrorCode error = ErrorCode::None;
};

bool CollectEntry(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto* listing = static_cast<Listing*>(context);
    if (entry.info.isLink) {
        return true;
    }

    Array<String>& target =
        entry.info.type == platform::FileType::Directory ? listing->directories : listing->files;
    String name(target.GetAllocator());
    if (!name.TryAssign(StringView(entry.name, entry.nameBytes)) ||
        !target.TryPushBack(Move(name))) {
        listing->error = ErrorCode::OutOfMemory;
        return false;
    }

    return true;
}

Result<void> List(platform::FileSystem& files, StringView path, Listing& out) noexcept {
    const platform::FileStatus listed =
        files.EnumerateDirectory(path.Data(), path.ByteCount(), CollectEntry, &out);
    if (out.error != ErrorCode::None) {
        return Result<void>::Failure(out.error);
    }

    if (!listed) {
        return Result<void>::Failure(FileErrorCode(listed));
    }

    return Result<void>::Success();
}

// artifact 항목 하나를 복사한다(부분 쿠킹 병합 — 10.3.1절 A4f2 8번).
Result<void> CopyArtifact(const CookedManifestArtifact& source, Array<CookedManifestArtifact>& out,
                          Allocator& allocator) noexcept {
    CookedManifestArtifact copy(allocator);
    copy.kind = source.kind;
    copy.bytes = source.bytes;
    copy.hash = source.hash;
    copy.cookKey = source.cookKey;
    if (auto assigned = copy.name.TryAssign(source.name.View()); !assigned) {
        return assigned;
    }

    if (auto assigned = copy.formatId.TryAssign(source.formatId.View()); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(copy));
}

// backend 표를 복사한다.
Result<void> CopyBackends(Span<const CookedManifestBackend> source,
                          Array<CookedManifestBackend>& out, Allocator& allocator) noexcept {
    if (auto reserved = out.TryReserve(source.Size()); !reserved) {
        return reserved;
    }

    for (const CookedManifestBackend& backend : source) {
        CookedManifestBackend copy(allocator);
        copy.preview = backend.preview;
        if (auto assigned = copy.name.TryAssign(backend.name.View()); !assigned) {
            return assigned;
        }

        if (auto reserved = copy.formats.TryReserve(backend.formats.Size()); !reserved) {
            return reserved;
        }

        for (const String& format : backend.formats) {
            // 형식 수만큼 예약했다(빈 String 추가는 할당하지 않는다).
            String& slot = *copy.formats.TryEmplaceBack(allocator).Value();
            if (auto assigned = slot.TryAssign(format.View()); !assigned) {
                return assigned;
            }
        }

        // backend 수만큼 예약했다.
        (void)out.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

} // namespace

Result<void> AppendCookedRoot(StringBuilderBase& out, StringView savedDirectory, CookRootKind kind,
                              StringView profileId) noexcept {
    if (!IsValidCookRootKind(kind)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView pieces[] = {savedDirectory, "/", CookRootDirectoryName(kind), "/", profileId};
    return AppendAll(out, pieces);
}

CookPublisher::CookPublisher(Allocator& allocator, const CookPublishConfig& config) noexcept
    : allocator_(&allocator), config_(config), root_(allocator), entries_(allocator),
      artifacts_(allocator), texts_(allocator), directories_(allocator), diagnostics_(allocator) {
}

// 경고를 남긴다(push의 할당 실패는 그 오류 — 경고를 조용히 잃지 않는다).
Result<void> CookPublisher::Warn(AssetDiagnosticCode code, AssetId asset,
                                 ErrorCode error) noexcept {
    return diagnostics_.TryPushBack(CookDiagnostic{code, true, asset, {}, 0, error});
}

bool CookPublisher::HasErrors() const noexcept {
    for (const CookDiagnostic& diagnostic : diagnostics_) {
        if (!diagnostic.warning) {
            return true;
        }
    }

    return false;
}

Result<void> CookPublisher::Begin(const CookRootLock& lock) noexcept {
    if (begun_ || config_.files == nullptr || config_.savedDirectory.IsEmpty() ||
        config_.profileId.IsEmpty() || !IsValidCookRootKind(config_.rootKind) ||
        !lock.IsHeldFor(config_.savedDirectory, config_.rootKind, config_.profileId)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::FileSystem& files = *config_.files;
    PathBuilder root(*allocator_);
    if (auto built =
            AppendCookedRoot(root, config_.savedDirectory, config_.rootKind, config_.profileId);
        !built) {
        return built;
    }

    if (auto assigned = root_.TryAssign(root.View()); !assigned) {
        return assigned;
    }

    // 쿠킹 루트까지의 디렉터리 중 없던 것은 그 부모를 Finish가 동기화한다(10절 게시 2 — 첫 쿠킹이면
    // 새 루트의 항목이 매니페스트보다 먼저 매체에 남아야 한다).
    PathBuilder cooked(*allocator_);
    const StringView cookedPieces[] = {config_.savedDirectory, "/",
                                       CookRootDirectoryName(config_.rootKind)};
    if (auto built = AppendAll(cooked, cookedPieces); !built) {
        return built;
    }

    PathBuilder packagesPath(*allocator_);
    const StringView packagesPieces[] = {root_.View(), "/", CookPackagesDirectoryName};
    if (auto built = AppendAll(packagesPath, packagesPieces); !built) {
        return built;
    }

    PathBuilder shadersPath(*allocator_);
    const StringView shadersPieces[] = {root_.View(), "/", CookShadersDirectoryName};
    if (auto built = AppendAll(shadersPath, shadersPieces); !built) {
        return built;
    }

    const StringView chain[] = {config_.savedDirectory, cooked.View(), root_.View(),
                                packagesPath.View(), shadersPath.View()};
    for (StringView directory : chain) {
        bool exists = false;
        if (auto checked = files.DirectoryExists(directory.Data(), directory.ByteCount(), exists);
            !checked) {
            return Result<void>::Failure(FileErrorCode(checked));
        }

        if (!exists) {
            // 절대 경로라 '/'가 늘 있다(부모는 프로젝트 루트 이하).
            usize slash = directory.ByteCount();
            while (directory.Data()[slash - 1] != '/') {
                --slash;
            }

            if (auto remembered = RememberDirectory(StringView(directory.Data(), slash - 1));
                !remembered) {
                return remembered;
            }
        }
    }

    const StringView children[] = {CookStagingDirectoryName, CookPackagesDirectoryName,
                                   CookShadersDirectoryName};
    for (StringView child : children) {
        PathBuilder path(*allocator_);
        const StringView pieces[] = {root_.View(), "/", child};
        if (auto built = AppendAll(path, pieces); !built) {
            return built;
        }

        if (auto made =
                platform::MakeDirectoryTree(files, path.View().Data(), path.View().ByteCount());
            !made) {
            return Result<void>::Failure(FileErrorCode(made));
        }
    }

    // `.staging`은 잠금을 쥔 쿠커만 쓴다 — 남은 파일은 모두 끝나지 못한 쿠킹의 고아다.
    PathBuilder staging(*allocator_);
    const StringView stagingPieces[] = {root_.View(), "/", CookStagingDirectoryName};
    if (auto built = AppendAll(staging, stagingPieces); !built) {
        return built;
    }

    Listing listing(*allocator_);
    if (auto listed = List(files, staging.View(), listing); !listed) {
        return listed;
    }

    for (const String& name : listing.files) {
        PathBuilder path(*allocator_);
        const StringView pieces[] = {staging.View(), "/", name.View()};
        if (auto built = AppendAll(path, pieces); !built) {
            return built;
        }

        if (auto removed = files.Delete(path.View().Data(), path.View().ByteCount()); !removed) {
            if (auto warned = Warn(AssetDiagnosticCode::None, {}, FileErrorCode(removed));
                !warned) {
                return warned;
            }
        }
    }

    begun_ = true;
    return Result<void>::Success();
}

Result<void> CookPublisher::RememberDirectory(StringView directory) noexcept {
    for (const String& known : directories_) {
        if (known.View() == directory) {
            return Result<void>::Success();
        }
    }

    String copy(*allocator_);
    if (auto assigned = copy.TryAssign(directory); !assigned) {
        return assigned;
    }

    return directories_.TryPushBack(Move(copy));
}

Result<void> CookPublisher::AddEntry(const CookedPackage& package) noexcept {
    CookedManifestEntry entry(*allocator_);
    entry.asset = package.asset;
    entry.type = package.type;
    entry.packageHash = package.hash;
    entry.packageBytes = package.bytes.Size();
    entry.bulkRawBytes = package.bulkRawBytes;
    entry.sidecarBytes = package.sidecar.Size();
    entry.sidecarHash = package.sidecarHash;
    entry.optionalSidecarBytes = package.optionalSidecar.Size();
    entry.optionalSidecarHash = package.optionalSidecarHash;
    entry.cookKey = package.cookKey;
    entry.contentHash = package.contentHash;
    entry.flags = package.flags;
    if (auto assigned = entry.pathHint.TryAssign(package.pathHint); !assigned) {
        return assigned;
    }

    if (auto appended = entry.dependencies.TryAppend(package.dependencies); !appended) {
        return appended;
    }

    if (auto reserved = entry.bundles.TryReserve(package.bundles.Size()); !reserved) {
        return reserved;
    }

    for (const CookTargetBundle& bundle : package.bundles) {
        CookedManifestBundle copy(*allocator_);
        if (auto assigned = copy.name.TryAssign(bundle.name.View()); !assigned) {
            return assigned;
        }

        if (auto appended = copy.members.TryAppend(bundle.members.View()); !appended) {
            return appended;
        }

        (void)entry.bundles.TryPushBack(Move(copy));
    }

    return entries_.TryPushBack(Move(entry));
}

Result<void> CookPublisher::Put(const CookedPackage& package) noexcept {
    if (!begun_ || finished_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 선택 sidecar → sidecar → 패키지 순으로 둔다(AS 20.5 4·21.1 6 — 패키지가 가리키기 전에 있어야
    // 한다, 매니페스트는 Finish에서 마지막에 바뀐다).
    if (!package.optionalSidecar.IsEmpty()) {
        PathBuilder optional(*allocator_);
        if (auto built = AppendCookedOptionalSidecarPath(optional, package.asset,
                                                         package.optionalSidecarHash);
            !built) {
            return built;
        }

        if (auto put = PutFile(optional.View(), package.optionalSidecar,
                               package.optionalSidecarHash, package.asset);
            !put) {
            return put;
        }
    }

    if (!package.sidecar.IsEmpty()) {
        PathBuilder sidecar(*allocator_);
        if (auto built = AppendCookedSidecarPath(sidecar, package.asset, package.sidecarHash);
            !built) {
            return built;
        }

        if (auto put = PutFile(sidecar.View(), package.sidecar, package.sidecarHash, package.asset);
            !put) {
            return put;
        }
    }

    PathBuilder relative(*allocator_);
    if (auto built = AppendCookedPackagePath(relative, package.asset, package.hash); !built) {
        return built;
    }

    if (auto put = PutFile(relative.View(), package.bytes, package.hash, package.asset); !put) {
        return put;
    }

    return AddEntry(package);
}

Result<void> CookPublisher::PutFile(StringView relative, Span<const uint8> bytes,
                                    const ContentHash& digest, AssetId asset) noexcept {
    platform::FileSystem& files = *config_.files;
    PathBuilder target(*allocator_);
    const StringView targetPieces[] = {root_.View(), "/", relative};
    if (auto built = AppendAll(target, targetPieces); !built) {
        return built;
    }

    // 대상은 `<루트>/Packages/<a>/<파일>`이라 '/'가 늘 있다.
    const StringView targetView = target.View();
    usize slash = targetView.ByteCount();
    while (targetView.Data()[slash - 1] != '/') {
        --slash;
    }

    // 임시 이름은 `.staging/<대상 파일 이름>.tmp`다(`.staging`은 잠금을 쥔 쿠커만 쓰고 Begin이
    // 비운다 — 한 쿠킹에 같은 파일은 한 번만 넣는다).
    const StringView fileName(targetView.Data() + slash, targetView.ByteCount() - slash);
    PathBuilder temp(*allocator_);
    const StringView tempPieces[] = {root_.View(), "/",      CookStagingDirectoryName,
                                     "/",          fileName, ".tmp"};
    if (auto made = AppendAll(temp, tempPieces); !made) {
        return made;
    }

    // 임시 파일에 다 쓰고 Flush·Close한다.
    auto discard = [&]() noexcept {
        (void)files.Delete(temp.View().Data(), temp.View().ByteCount());
    };
    {
        platform::File file;
        if (auto opened = file.Open(files, temp.View().Data(), temp.View().ByteCount(),
                                    platform::FileOpenMode::CreateAlways);
            !opened) {
            return Result<void>::Failure(FileErrorCode(opened));
        }

        const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.Size());
        platform::FileStatus finished = written.status;
        if (finished) {
            finished = file.Flush();
        }

        const platform::FileStatus closed = file.Close();
        if (finished && !closed) {
            finished = closed;
        }

        if (!finished) {
            discard();
            return Result<void>::Failure(FileErrorCode(finished));
        }
    }

    bool wrote = false;
    if (auto placed =
            PlaceStaged(temp.View(), targetView, slash - 1, bytes.Size(), digest, asset, wrote);
        !placed) {
        return placed;
    }

    if (wrote) {
        bytesWritten_ += bytes.Size();
    }

    return RememberDirectory(StringView(targetView.Data(), slash - 1));
}

Result<void> CookPublisher::PlaceStaged(StringView temp, StringView target, usize directoryBytes,
                                        uint64 bytes, const ContentHash& digest, AssetId asset,
                                        bool& wrote) noexcept {
    platform::FileSystem& files = *config_.files;
    wrote = false;
    auto discard = [&]() noexcept { (void)files.Delete(temp.Data(), temp.ByteCount()); };
    const StringView directory(target.Data(), directoryBytes);
    if (auto made = platform::MakeDirectoryTree(files, directory.Data(), directory.ByteCount());
        !made) {
        discard();
        return Result<void>::Failure(FileErrorCode(made));
    }

    const platform::FileStatus moved =
        files.Move(temp.Data(), temp.ByteCount(), target.Data(), target.ByteCount(), false);
    if (moved) {
        wrote = true;
        return Result<void>::Success();
    }

    if (moved.code != platform::FileCode::AlreadyExists) {
        discard();
        return Result<void>::Failure(FileErrorCode(moved));
    }

    // 같은 이름(같은 내용 해시)이 있다 — 크기·SHA-256으로 확인한다.
    ContentHash existing;
    uint64 existingBytes = 0;
    auto hashed = HashPath(files, target, *allocator_, existing, existingBytes);
    if (!hashed && hashed.Error() == ErrorCode::OutOfMemory) {
        discard();
        return hashed;
    }

    if (hashed && existingBytes == bytes && existing == digest) {
        discard();
        return Result<void>::Success();
    }

    // 손상된 게시 파일이다(시나리오 27) — 경고하고 새 byte로 교체한다.
    if (auto warned = Warn(AssetDiagnosticCode::CorruptEntry, asset,
                           hashed ? ErrorCode::None : hashed.Error());
        !warned) {
        discard();
        return warned;
    }

    const platform::FileStatus replaced =
        files.Replace(temp.Data(), temp.ByteCount(), target.Data(), target.ByteCount());
    if (!replaced && replaced.code != platform::FileCode::NotDurable) {
        discard();
        return Result<void>::Failure(FileErrorCode(replaced));
    }

    wrote = true;
    return Result<void>::Success();
}

Result<void> CookPublisher::PutArtifact(CookArtifactKind kind, StringView name, StringView formatId,
                                        const ContentHash& cookKey, StringView stagingFile,
                                        const CookedManifestArtifact** placed) noexcept {
    if (!begun_ || finished_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::FileSystem& files = *config_.files;
    auto discard = [&]() noexcept {
        (void)files.Delete(stagingFile.Data(), stagingFile.ByteCount());
    };
    // 크기·SHA-256은 단계가 말한 값이 아니라 파일에서 직접 계산한다(10.3절 3항).
    CookedManifestArtifact artifact(*allocator_);
    artifact.kind = kind;
    artifact.cookKey = cookKey;
    if (auto hashed = HashPath(files, stagingFile, *allocator_, artifact.hash, artifact.bytes);
        !hashed) {
        discard();
        return hashed;
    }

    if (artifact.bytes == 0 || artifact.bytes > CookedArtifactMaxBytes) {
        discard();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto assigned = artifact.name.TryAssign(name); !assigned) {
        discard();
        return assigned;
    }

    if (auto assigned = artifact.formatId.TryAssign(formatId); !assigned) {
        discard();
        return assigned;
    }

    PathBuilder target(*allocator_);
    const StringView targetPieces[] = {root_.View(), "/"};
    Result<void> built = AppendAll(target, targetPieces);
    if (built) {
        // 칸 문법 위반은 InvalidArgument다(경로 조각 — 쿠킹 루트 밖을 가리키지 못한다).
        built = AppendCookedArtifactPath(target, artifact);
    }

    if (!built) {
        discard();
        return built;
    }

    if (auto reserved = artifacts_.TryReserve(artifacts_.Size() + 1); !reserved) {
        discard();
        return reserved;
    }

    // 대상은 `<루트>/Shaders/<파일>`이다.
    const usize directoryBytes =
        root_.View().ByteCount() + 1 + CookShadersDirectoryName.ByteCount();
    bool wrote = false;
    if (auto moved = PlaceStaged(stagingFile, target.View(), directoryBytes, artifact.bytes,
                                 artifact.hash, {}, wrote);
        !moved) {
        return moved;
    }

    if (wrote) {
        bytesWritten_ += artifact.bytes;
    }

    if (auto remembered = RememberDirectory(StringView(target.View().Data(), directoryBytes));
        !remembered) {
        return remembered;
    }

    // 예약했다.
    (void)artifacts_.TryPushBack(Move(artifact));
    if (placed != nullptr) {
        *placed = &artifacts_[artifacts_.Size() - 1];
    }

    return Result<void>::Success();
}

Result<void> CookPublisher::PutText(StringView culture, Span<const uint8> bytes) noexcept {
    if (!begun_ || finished_ || bytes.IsEmpty() || bytes.Size() > CookedTextMaxBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const CookedManifestText& known : texts_) {
        if (known.culture.View() == culture) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    CookedManifestText row(*allocator_);
    row.bytes = bytes.Size();
    row.hash = ContentHasher::Hash(bytes);
    if (auto assigned = row.culture.TryAssign(culture); !assigned) {
        return assigned;
    }

    PathBuilder relative(*allocator_);
    if (auto built = AppendCookedTextPath(relative, row); !built) {
        return built;
    }

    if (auto reserved = texts_.TryReserve(texts_.Size() + 1); !reserved) {
        return reserved;
    }

    // 폴더는 문구가 있는 쿠킹만 만든다.
    if (auto remembered = RememberNewFolder(CookedTextDirectoryName); !remembered) {
        return remembered;
    }

    if (auto put = PutFile(relative.View(), bytes, row.hash, {}); !put) {
        return put;
    }

    // 예약했다.
    (void)texts_.TryPushBack(Move(row));
    return Result<void>::Success();
}

Result<void> CookPublisher::RememberNewFolder(StringView folder) noexcept {
    PathBuilder directory(*allocator_);
    const StringView pieces[] = {root_.View(), "/", folder};
    if (auto built = AppendAll(directory, pieces); !built) {
        return built;
    }

    bool exists = false;
    if (auto checked = config_.files->DirectoryExists(directory.View().Data(),
                                                      directory.View().ByteCount(), exists);
        !checked) {
        return Result<void>::Failure(FileErrorCode(checked));
    }

    return exists ? Result<void>::Success() : RememberDirectory(root_.View());
}

Result<void> CookPublisher::PutScriptProgram(StringView formatId,
                                             Span<const uint8> bytes) noexcept {
    if (!begun_ || finished_ || bytes.IsEmpty() || bytes.Size() > CookedArtifactMaxBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const CookedManifestArtifact& known : artifacts_) {
        if (known.kind == CookArtifactKind::ScriptProgram && known.formatId.View() == formatId) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    CookedManifestArtifact row(*allocator_);
    row.kind = CookArtifactKind::ScriptProgram;
    row.bytes = bytes.Size();
    row.hash = ContentHasher::Hash(bytes);
    row.cookKey = row.hash;
    if (auto assigned = row.name.TryAssign(CookedArtifactProjectName); !assigned) {
        return assigned;
    }

    if (auto assigned = row.formatId.TryAssign(formatId); !assigned) {
        return assigned;
    }

    PathBuilder relative(*allocator_);
    if (auto built = AppendCookedArtifactPath(relative, row); !built) {
        return built;
    }

    if (auto reserved = artifacts_.TryReserve(artifacts_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto remembered = RememberNewFolder(CookedScriptsDirectoryName); !remembered) {
        return remembered;
    }

    if (auto put = PutFile(relative.View(), bytes, row.hash, {}); !put) {
        return put;
    }

    // 예약했다.
    (void)artifacts_.TryPushBack(Move(row));
    return Result<void>::Success();
}

Result<void> CookPublisher::ReuseArtifact(const CookedManifestArtifact& artifact) noexcept {
    if (!begun_ || finished_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return CopyArtifact(artifact, artifacts_, *allocator_);
}

Result<bool> CookPublisher::ArtifactFileMatches(const CookedManifestArtifact& artifact) noexcept {
    if (!begun_) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    PathBuilder path(*allocator_);
    const StringView pieces[] = {root_.View(), "/"};
    Result<void> built = AppendAll(path, pieces);
    if (built) {
        built = AppendCookedArtifactPath(path, artifact);
    }

    if (!built) {
        // 칸 위반 항목은 게시 파일이 아니다(후보가 아니다).
        return built.Error() == ErrorCode::InvalidArgument ? Result<bool>::Success(false)
                                                           : Result<bool>::Failure(built.Error());
    }

    ContentHash digest;
    uint64 bytes = 0;
    auto hashed = HashPath(*config_.files, path.View(), *allocator_, digest, bytes);
    if (!hashed) {
        return hashed.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(hashed.Error())
                                                        : Result<bool>::Success(false);
    }

    return Result<bool>::Success(bytes == artifact.bytes && digest == artifact.hash);
}

Result<void> CookPublisher::Reuse(const CookedManifestEntry& existing, const CookTarget& target,
                                  StringView pathHint) noexcept {
    if (!begun_ || finished_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    CookedManifestEntry entry(*allocator_);
    entry.asset = existing.asset;
    entry.type = existing.type;
    entry.packageHash = existing.packageHash;
    entry.packageBytes = existing.packageBytes;
    entry.bulkRawBytes = existing.bulkRawBytes;
    entry.sidecarBytes = existing.sidecarBytes;
    entry.sidecarHash = existing.sidecarHash;
    entry.optionalSidecarBytes = existing.optionalSidecarBytes;
    entry.optionalSidecarHash = existing.optionalSidecarHash;
    entry.cookKey = existing.cookKey;
    entry.contentHash = existing.contentHash;
    entry.flags = target.primary ? static_cast<uint32>(CookedManifestFlags::PrimaryAsset) : 0u;
    if (auto assigned = entry.pathHint.TryAssign(pathHint); !assigned) {
        return assigned;
    }

    if (auto appended = entry.dependencies.TryAppend(existing.dependencies.View()); !appended) {
        return appended;
    }

    if (auto bundles = CopyBundles(target, entry, *allocator_); !bundles) {
        return bundles;
    }

    return entries_.TryPushBack(Move(entry));
}

Result<void> CookPublisher::SyncDirectories() noexcept {
    // 안쪽부터(경로가 긴 것부터) 동기화한다 — 패키지 디렉터리 뒤에 Packages.
    PathBuilder packages(*allocator_);
    const StringView pieces[] = {root_.View(), "/", CookPackagesDirectoryName};
    if (auto built = AppendAll(packages, pieces); !built) {
        return built;
    }

    if (auto remembered = RememberDirectory(packages.View()); !remembered) {
        return remembered;
    }

    algo::Sort(directories_.View(), [](const String& left, const String& right) noexcept {
        return left.View().ByteCount() > right.View().ByteCount();
    });
    for (const String& directory : directories_) {
        const platform::FileStatus synced =
            config_.files->SyncDirectory(directory.View().Data(), directory.View().ByteCount());
        if (!synced) {
            if (synced.code != platform::FileCode::NotDurable) {
                return Result<void>::Failure(FileErrorCode(synced));
            }

            if (auto warned = Warn(AssetDiagnosticCode::NotDurable, {}, ErrorCode::None); !warned) {
                return warned;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CookPublisher::RemoveUnreferenced(const CookedManifest& manifest) noexcept {
    if (!begun_ || finished_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return RemoveFiles(manifest);
}

Result<void> CookPublisher::RemoveFiles(const CookedManifest& manifest) noexcept {
    platform::FileSystem& files = *config_.files;
    // 새 매니페스트가 가리키는 파일 경로(쿠킹 루트 기준) 목록이다(정렬 — 이진 탐색).
    Array<String> referenced(*allocator_);
    if (auto reserved = referenced.TryReserve(manifest.entries.Size() + manifest.artifacts.Size() +
                                              manifest.texts.Size());
        !reserved) {
        return reserved;
    }

    for (const CookedManifestText& text : manifest.texts) {
        PathBuilder path(*allocator_);
        if (auto built = AppendCookedTextPath(path, text); !built) {
            return built;
        }

        String copy(*allocator_);
        if (auto assigned = copy.TryAssign(path.View()); !assigned) {
            return assigned;
        }

        (void)referenced.TryPushBack(Move(copy));
    }

    for (const CookedManifestArtifact& artifact : manifest.artifacts) {
        PathBuilder path(*allocator_);
        if (auto built = AppendCookedArtifactPath(path, artifact); !built) {
            return built;
        }

        String copy(*allocator_);
        if (auto assigned = copy.TryAssign(path.View()); !assigned) {
            return assigned;
        }

        (void)referenced.TryPushBack(Move(copy));
    }

    for (const CookedManifestEntry& entry : manifest.entries) {
        PathBuilder path(*allocator_);
        if (auto built = AppendCookedPackagePath(path, entry.asset, entry.packageHash); !built) {
            return built;
        }

        String copy(*allocator_);
        if (auto assigned = copy.TryAssign(path.View()); !assigned) {
            return assigned;
        }

        if (auto pushed = referenced.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }

        // sidecar·선택 sidecar도 남긴다(AS 20.5 6·21.1 6 — 낡은 `.rbsc`·`.rbso`만 지운다).
        for (uint32 file = 0; file < SidecarKindCount; ++file) {
            const SidecarKind kind = static_cast<SidecarKind>(file);
            const bool optional = kind == SidecarKind::Optional;
            if ((optional ? entry.optionalSidecarBytes : entry.sidecarBytes) == 0) {
                continue;
            }

            PathBuilder sidecar(*allocator_);
            if (auto built = AppendCookedSidecarPath(
                    sidecar, entry.asset, optional ? entry.optionalSidecarHash : entry.sidecarHash,
                    kind);
                !built) {
                return built;
            }

            String sidecarCopy(*allocator_);
            if (auto assigned = sidecarCopy.TryAssign(sidecar.View()); !assigned) {
                return assigned;
            }

            if (auto pushed = referenced.TryPushBack(Move(sidecarCopy)); !pushed) {
                return pushed;
            }
        }
    }

    algo::Sort(referenced.View(), [](const String& left, const String& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });

    // Packages/<a>/<파일> 두 단계를 훑는다(그 밖의 모양은 쿠커가 만든 것이 아니라 건드리지 않는다).
    PathBuilder packages(*allocator_);
    const StringView packagePieces[] = {root_.View(), "/", CookPackagesDirectoryName};
    if (auto built = AppendAll(packages, packagePieces); !built) {
        return built;
    }

    Listing top(*allocator_);
    if (auto listed = List(files, packages.View(), top); !listed) {
        return listed;
    }

    for (const String& shard : top.directories) {
        PathBuilder shardPath(*allocator_);
        const StringView shardPieces[] = {packages.View(), "/", shard.View()};
        if (auto built = AppendAll(shardPath, shardPieces); !built) {
            return built;
        }

        Listing inner(*allocator_);
        if (auto listed = List(files, shardPath.View(), inner); !listed) {
            return listed;
        }

        for (const String& name : inner.files) {
            PathBuilder relative(*allocator_);
            const StringView relativePieces[] = {CookPackagesDirectoryName, "/", shard.View(), "/",
                                                 name.View()};
            if (auto built = AppendAll(relative, relativePieces); !built) {
                return built;
            }

            const usize found = algo::BinarySearch(referenced.View(), relative.View(), PathOrder{});
            if (found != algo::NotFound) {
                continue;
            }

            PathBuilder full(*allocator_);
            const StringView fullPieces[] = {shardPath.View(), "/", name.View()};
            if (auto built = AppendAll(full, fullPieces); !built) {
                return built;
            }

            if (auto removed = files.Delete(full.View().Data(), full.View().ByteCount());
                !removed) {
                if (auto warned = Warn(AssetDiagnosticCode::None, {}, FileErrorCode(removed));
                    !warned) {
                    return warned;
                }
            }
        }
    }

    // Shaders/<파일> 한 단계를 훑는다(10.3.1절 A4f3 4번 — 디렉터리는 건드리지 않는다).
    PathBuilder shaders(*allocator_);
    const StringView shaderPieces[] = {root_.View(), "/", CookShadersDirectoryName};
    if (auto built = AppendAll(shaders, shaderPieces); !built) {
        return built;
    }

    Listing libraries(*allocator_);
    if (auto listed = List(files, shaders.View(), libraries); !listed) {
        return listed;
    }

    for (const String& name : libraries.files) {
        PathBuilder relative(*allocator_);
        const StringView relativePieces[] = {CookShadersDirectoryName, "/", name.View()};
        if (auto built = AppendAll(relative, relativePieces); !built) {
            return built;
        }

        if (algo::BinarySearch(referenced.View(), relative.View(), PathOrder{}) != algo::NotFound) {
            continue;
        }

        PathBuilder full(*allocator_);
        const StringView fullPieces[] = {shaders.View(), "/", name.View()};
        if (auto built = AppendAll(full, fullPieces); !built) {
            return built;
        }

        if (auto removed = files.Delete(full.View().Data(), full.View().ByteCount()); !removed) {
            if (auto warned = Warn(AssetDiagnosticCode::None, {}, FileErrorCode(removed));
                !warned) {
                return warned;
            }
        }
    }

    // 쿠커가 만드는 파일만 지운다(LZ5b2c1의 고정 이름 `<언어>.textcat`도 쿠커의 것이다).
    if (auto removed =
            RemoveOwnedFiles(CookedTextDirectoryName, CookedTextExtension, referenced.View());
        !removed) {
        return removed;
    }

    return RemoveOwnedFiles(CookedScriptsDirectoryName, CookedScriptsExtension, referenced.View());
}

Result<void> CookPublisher::RemoveOwnedFiles(StringView folder, StringView extension,
                                             Span<const String> referenced) noexcept {
    platform::FileSystem& files = *config_.files;
    PathBuilder directory(*allocator_);
    const StringView directoryPieces[] = {root_.View(), "/", folder};
    if (auto built = AppendAll(directory, directoryPieces); !built) {
        return built;
    }

    // 한 번도 싣지 않은 쿠킹 루트에는 폴더가 없다.
    bool exists = false;
    if (auto checked =
            files.DirectoryExists(directory.View().Data(), directory.View().ByteCount(), exists);
        !checked) {
        return Result<void>::Failure(FileErrorCode(checked));
    }

    if (!exists) {
        return Result<void>::Success();
    }

    Listing listing(*allocator_);
    if (auto listed = List(files, directory.View(), listing); !listed) {
        return listed;
    }

    for (const String& name : listing.files) {
        // 쿠커가 만들지 않은 파일은 건드리지 않는다.
        if (!name.View().EndsWith(extension, StringComparison::CaseSensitive)) {
            continue;
        }

        PathBuilder relative(*allocator_);
        const StringView relativePieces[] = {folder, "/", name.View()};
        if (auto built = AppendAll(relative, relativePieces); !built) {
            return built;
        }

        if (algo::BinarySearch(referenced, relative.View(), PathOrder{}) != algo::NotFound) {
            continue;
        }

        PathBuilder full(*allocator_);
        const StringView fullPieces[] = {directory.View(), "/", name.View()};
        if (auto built = AppendAll(full, fullPieces); !built) {
            return built;
        }

        if (auto removed = files.Delete(full.View().Data(), full.View().ByteCount()); !removed) {
            if (auto warned = Warn(AssetDiagnosticCode::None, {}, FileErrorCode(removed));
                !warned) {
                return warned;
            }
        }
    }

    return Result<void>::Success();
}

// 게시하지 않는 오류 진단을 남기고 끝낸다(진단 push의 할당 실패는 그 오류다).
Result<void> CookPublisher::Refuse(AssetDiagnosticCode code, AssetId asset, AssetId related,
                                   ErrorCode error, bool reported) noexcept {
    if (auto pushed = diagnostics_.TryPushBack(
            CookDiagnostic{code, false, asset, related, 0, error, reported});
        !pushed) {
        return pushed;
    }

    algo::Sort(diagnostics_.View(), CookDiagnosticBefore);
    return Result<void>::Success();
}

Result<void> CookPublisher::Finish(const CookedManifest* merge,
                                   Span<const AssetId> removed) noexcept {
    if (!begun_ || finished_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    finished_ = true;
    if (auto synced = SyncDirectories(); !synced) {
        return synced;
    }

    CookedManifest manifest(*allocator_);
    if (auto assigned = manifest.profileId.TryAssign(config_.profileId); !assigned) {
        return assigned;
    }

    manifest.profileSettings = config_.profileSettings;
    manifest.cookSettings = config_.cookSettings;
    manifest.engineContentSettings = config_.engineContentSettings;
    manifest.shaderSettings = config_.shaderSettings;
    manifest.cookerVersion = config_.cookerVersion;
    manifest.cookedBy = config_.cookedBy;
    if (auto copied = CopyBackends(config_.backends, manifest.backends, *allocator_); !copied) {
        return copied;
    }

    manifest.artifacts = Move(artifacts_);
    artifacts_ = Array<CookedManifestArtifact>(*allocator_);
    // 정렬은 늘 한다(같은 키 두 번은 writer 검증 ArtifactOrder가 거부한다 — sink가 먼저 막는다).
    algo::Sort(manifest.artifacts.View(), CookedArtifactLess);
    // 문구 행은 부분 쿠킹에서도 이번 것만 쓴다(merge의 행을 이어받지 않는다 — PutText).
    manifest.texts = Move(texts_);
    texts_ = Array<CookedManifestText>(*allocator_);
    algo::Sort(manifest.texts.View(),
               [](const CookedManifestText& left, const CookedManifestText& right) noexcept {
                   return StringView::CompareBytes(left.culture.View(), right.culture.View()) < 0;
               });

    if (auto reserved = manifest.entries.TryReserve(entries_.Size() +
                                                    (merge != nullptr ? merge->entries.Size() : 0));
        !reserved) {
        return reserved;
    }

    for (CookedManifestEntry& entry : entries_) {
        (void)manifest.entries.TryPushBack(Move(entry));
    }

    entries_.Clear();
    algo::Sort(manifest.entries.View(), EntryLess);
    if (merge != nullptr) {
        AssetDiagnostic failure;
        if (auto compatible = CheckCookedManifestMerge(*merge, manifest, &failure); !compatible) {
            return Refuse(AssetDiagnosticCode::IncompatibleCook, {}, {}, compatible.Error());
        }

        const usize fresh = manifest.entries.Size();
        for (const CookedManifestEntry& old : merge->entries) {
            const bool replaced =
                algo::BinarySearch(Span<const CookedManifestEntry>(manifest.entries.Data(), fresh),
                                   old, EntryLess) != algo::NotFound;
            const bool gone =
                algo::BinarySearch(removed, old.asset, [](AssetId left, AssetId right) noexcept {
                    return GuidLess(left.value, right.value);
                }) != algo::NotFound;
            if (replaced || gone) {
                continue;
            }

            CookedManifestEntry copy(*allocator_);
            if (auto copied = CopyEntry(old, copy, *allocator_); !copied) {
                return copied;
            }

            (void)manifest.entries.TryPushBack(Move(copy));
        }

        algo::Sort(manifest.entries.View(), EntryLess);
        // artifact 표: 이번 쿠킹이 만든 항목이 이기고, 같은 (kind, 이름, formatId)가 없는 이전
        // 항목은 남는다(위에서 이번 구간을 정렬했다 — 이진 탐색).
        // 프로그램을 하나라도 받았으면 이전 프로그램은 모두 버린다(PutScriptProgram).
        const usize freshArtifacts = manifest.artifacts.Size();
        bool freshPrograms = false;
        for (const CookedManifestArtifact& fresh : manifest.artifacts) {
            freshPrograms |= fresh.kind == CookArtifactKind::ScriptProgram;
        }

        for (const CookedManifestArtifact& old : merge->artifacts) {
            if (freshPrograms && old.kind == CookArtifactKind::ScriptProgram) {
                continue;
            }

            const bool replaced = algo::BinarySearch(Span<const CookedManifestArtifact>(
                                                         manifest.artifacts.Data(), freshArtifacts),
                                                     old, CookedArtifactLess) != algo::NotFound;
            if (replaced) {
                continue;
            }

            if (auto copied = CopyArtifact(old, manifest.artifacts, *allocator_); !copied) {
                return copied;
            }
        }

        algo::Sort(manifest.artifacts.View(), CookedArtifactLess);
    }

    // 언어별 에셋 판 짝 테이블은 병합까지 끝낸 항목으로 다시 짓는다(Localization 6.5절 LZ5d2b).
    if (auto filled = FillCookedLocalizedVariants(*allocator_, manifest); !filled) {
        return filled;
    }

    const CookedManifestEntry* wrong = nullptr;
    if (auto checked = FindInvalidContentHash(manifest, config_.processors, wrong); !checked) {
        return checked;
    }

    if (wrong != nullptr) {
        return Refuse(AssetDiagnosticCode::InvalidContentHash, wrong->asset, {},
                      ErrorCode::InvalidArgument, true);
    }

    // 이번에 쿠킹하지 않은 항목까지 넣어야 부분 쿠킹의 해시가 전체 쿠킹과 같다.
    manifest.contentHash = ComputeCookedContentHash(manifest);
    if (config_.hardDependencyBudgetBytes != 0) {
        const usize before = diagnostics_.Size();
        if (auto checked =
                CheckHardDependencyBudget(*allocator_, manifest, config_.hardDependencyBudgetBytes,
                                          config_.processors, diagnostics_);
            !checked) {
            return checked;
        }

        if (diagnostics_.Size() != before) {
            algo::Sort(diagnostics_.View(), CookDiagnosticBefore);
            return Result<void>::Success();
        }
    }

    Array<uint8> bytes(*allocator_);
    AssetDiagnostic failure;
    if (auto written = WriteCookedManifest(*allocator_, manifest, bytes, &failure); !written) {
        if (written.Error() == ErrorCode::OutOfMemory) {
            return written;
        }

        // 매니페스트 규칙 위반(대상 계산과 어긋난 입력) — 게시하지 않는다.
        return Refuse(failure.code, failure.asset, failure.related, written.Error());
    }

    auto replaced = WriteFileAtomically(*config_.files, *allocator_, root_.View(),
                                        CookedManifestFileName, bytes.View());
    if (!replaced) {
        return Result<void>::Failure(replaced.Error());
    }

    if (replaced.Value().notDurable) {
        if (auto warned = Warn(AssetDiagnosticCode::NotDurable, {}, ErrorCode::None); !warned) {
            return warned;
        }
    }

    published_ = true;
    if (merge == nullptr) {
        if (auto cleaned = RemoveFiles(manifest); !cleaned) {
            return cleaned;
        }
    }

    algo::Sort(diagnostics_.View(), CookDiagnosticBefore);
    return Result<void>::Success();
}

Result<void> PlanCookReuse(Allocator& allocator, const CookReuseRequest& request,
                           CookReusePlan& out) noexcept {
    out.reuse.Clear();
    out.entries.Clear();
    out.count = 0;
    if (request.files == nullptr || request.targets == nullptr || request.keys == nullptr ||
        request.keys->keys.Size() != request.targets->targets.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 확인 표지는 existing 항목과 같은 수다(비면 없음 — 22.4절 5 "AS5d 세부").
    if (!request.verified.IsEmpty() &&
        (request.existing == nullptr ||
         request.verified.Size() != request.existing->entries.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize count = request.targets->targets.Size();
    if (auto sized = out.reuse.TryResize(count); !sized) {
        return sized;
    }

    if (auto sized = out.entries.TryResize(count); !sized) {
        return sized;
    }

    for (usize at = 0; at < count; ++at) {
        out.reuse[at] = 0;
        out.entries[at] = nullptr;
    }

    const CookedManifest* existing = request.existing;
    if (existing == nullptr || existing->profileId.View() != request.profileId ||
        !(existing->profileSettings == request.profileSettings) ||
        existing->cookerVersion != request.cookerVersion) {
        return Result<void>::Success();
    }

    for (usize at = 0; at < count; ++at) {
        const CookKey& key = request.keys->keys[at];
        const CookedManifestEntry* entry = existing->Find(key.asset);
        if (!key.hasKey || entry == nullptr || !(entry->cookKey == key.cookKey)) {
            continue;
        }

        // 이번 세션에 확인한 파일은 SHA를 다시 재지 않는다(존재·크기는 본다).
        const bool verified =
            !request.verified.IsEmpty() &&
            request.verified[static_cast<usize>(entry - existing->entries.Data())] != 0;
        PathBuilder path(allocator);
        const StringView pieces[] = {request.cookedRoot, "/"};
        Result<void> built = AppendAll(path, pieces);
        if (built) {
            built = AppendCookedPackagePath(path, entry->asset, entry->packageHash);
        }

        if (!built) {
            return built;
        }

        // 없거나 읽을 수 없거나 다르면 다시 쿠킹한다(시나리오 27).
        bool same = false;
        if (auto checked = SameReusedFile(*request.files, path.View(), allocator, verified,
                                          entry->packageBytes, entry->packageHash, same);
            !checked) {
            return checked;
        }

        // sidecar·선택 sidecar도 같아야 한다(AS 20.5 5·21.1 6 — 그 파일만 지워지거나 바뀌어도 다시
        // 쿠킹, 쿠킹 루트는 만드는 쪽이라 선택 파일도 있어야 한다).
        for (uint32 file = 0; same && file < SidecarKindCount; ++file) {
            const SidecarKind kind = static_cast<SidecarKind>(file);
            const bool optional = kind == SidecarKind::Optional;
            const uint64 expectedBytes =
                optional ? entry->optionalSidecarBytes : entry->sidecarBytes;
            const ContentHash& expectedSha =
                optional ? entry->optionalSidecarHash : entry->sidecarHash;
            if (expectedBytes == 0) {
                continue;
            }

            PathBuilder sidecar(allocator);
            Result<void> sidecarBuilt = AppendAll(sidecar, pieces);
            if (sidecarBuilt) {
                sidecarBuilt = AppendCookedSidecarPath(sidecar, entry->asset, expectedSha, kind);
            }

            if (!sidecarBuilt) {
                return sidecarBuilt;
            }

            if (auto checked = SameReusedFile(*request.files, sidecar.View(), allocator, verified,
                                              expectedBytes, expectedSha, same);
                !checked) {
                return checked;
            }
        }

        if (same) {
            out.reuse[at] = 1;
            out.entries[at] = entry;
            ++out.count;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
