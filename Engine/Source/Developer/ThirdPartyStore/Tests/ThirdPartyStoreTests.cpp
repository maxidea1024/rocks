#include <ContentHashing/ContentHasher.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <TestSupport/Test.h>
#include <ThirdPartyStore/ThirdPartyStore.h>
#include <stdio.h>
#include <string.h>

using namespace rocks;

// 외부 바이너리 저장소의 파일 대조다. 저장소는 시험이 현재 디렉터리 아래에 만든 폴더다.
namespace third_party_store_tests_file {

namespace {

using namespace rocks::platform;
using namespace rocks::third_party;

constexpr char StoreKey[] = "0123456789abcdef";
constexpr char Content[] = "pinned file";
constexpr usize ContentBytes = sizeof(Content) - 1;

// <root>/<StoreKey>/bin/file.dll에 Content를 쓴 저장소다. 소멸 때 지운다.
struct Store {
    char root[1024]{};
    usize rootBytes = 0;

    bool Make() noexcept {
        char base[512];
        usize bytes = 0;
        if (!GetStandardDirectory(StandardDirectory::Working, base, sizeof(base), bytes)) {
            return false;
        }

        const char separator = NativePathSeparator();
        const int written =
            snprintf(root, sizeof(root), "%s%crocks-third-party-store-%llu", base, separator,
                     static_cast<unsigned long long>(MonotonicNanoseconds()));
        if (written <= 0 || static_cast<usize>(written) >= sizeof(root)) {
            return false;
        }

        rootBytes = static_cast<usize>(written);
        char path[1200];
        const int directory =
            snprintf(path, sizeof(path), "%s%c%s%cbin", root, separator, StoreKey, separator);
        if (!MakeDirectoryTree(PhysicalFileSystem(), path, static_cast<usize>(directory))) {
            return false;
        }

        const int file = snprintf(path + directory, sizeof(path) - static_cast<usize>(directory),
                                  "%cfile.dll", separator);
        File stream;
        if (file <= 0 ||
            !stream.Open(PhysicalFileSystem(), path, strlen(path), FileOpenMode::CreateNew)) {
            return false;
        }

        const FileTransfer wrote = stream.Write(Content, ContentBytes);
        return stream.Close() && wrote.status && wrote.bytes == ContentBytes;
    }

    ~Store() noexcept {
        if (rootBytes != 0) {
            (void)DeleteDirectoryTree(PhysicalFileSystem(), root, rootBytes);
        }
    }
};

StoredFile MatchingFile() noexcept {
    ContentHasher hasher;
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(Content), ContentBytes));
    return {StoreKey, "bin/file.dll", hasher.Finish(), ContentBytes};
}

} // namespace

TEST(ThirdPartyStore_VerifiesStoredFiles) {
    Store store;
    REQUIRE(store.Make());
    const StoredFile file = MatchingFile();
    char path[MaxStorePathBytes];
    usize pathBytes = 0;
    REQUIRE(VerifyStoredFile(file, store.root, store.rootBytes, path, sizeof(path), pathBytes));

    // 경로는 루트 아래이고 호스트 구분자만 쓴다. 루트 끝의 구분자는 겹치지 않는다.
    char expected[MaxStorePathBytes];
    const char separator = NativePathSeparator();
    snprintf(expected, sizeof(expected), "%s%c%s%cbin%cfile.dll", store.root, separator, StoreKey,
             separator, separator);
    CHECK(strcmp(path, expected) == 0 && pathBytes == strlen(expected));
    char trailing[1100];
    const int trailingBytes = snprintf(trailing, sizeof(trailing), "%s%c", store.root, separator);
    REQUIRE(VerifyStoredFile(file, trailing, static_cast<usize>(trailingBytes), path, sizeof(path),
                             pathBytes));
    CHECK(strcmp(path, expected) == 0);

    // 해시 한 bit, 크기, 폴더, 파일 이름이 다르면 각각 알맞은 까닭으로 실패한다.
    StoredFile changed = file;
    changed.hash.bytes[0] ^= 0x01u;
    CHECK(VerifyStoredFile(changed, store.root, store.rootBytes, path, sizeof(path), pathBytes)
              .code == StoredFileCode::DigestMismatch);
    changed = file;
    changed.size += 1;
    CHECK(VerifyStoredFile(changed, store.root, store.rootBytes, path, sizeof(path), pathBytes)
              .code == StoredFileCode::DigestMismatch);
    changed = file;
    changed.path = "bin/other.dll";
    CHECK(VerifyStoredFile(changed, store.root, store.rootBytes, path, sizeof(path), pathBytes)
              .code == StoredFileCode::NotBootstrapped);
}

TEST(ThirdPartyStore_RejectsInvalidArguments) {
    const StoredFile file = MatchingFile();
    const char* absolute = NativePathSeparator() == '/' ? "/store" : "C:/store";
    const usize absoluteBytes = strlen(absolute);
    char path[MaxStorePathBytes];
    usize pathBytes = 1;
    // 현재 디렉터리 기준 경로를 쓰지 않는다.
    CHECK(VerifyStoredFile(file, "store", 5, path, sizeof(path), pathBytes).code ==
          StoredFileCode::InvalidArgument);
    CHECK(pathBytes == 0);
    CHECK(VerifyStoredFile(file, nullptr, 0, path, sizeof(path), pathBytes).code ==
          StoredFileCode::InvalidArgument);
    StoredFile unnamed = file;
    unnamed.storeKey = nullptr;
    CHECK(VerifyStoredFile(unnamed, absolute, absoluteBytes, path, sizeof(path), pathBytes).code ==
          StoredFileCode::InvalidArgument);
    unnamed = file;
    unnamed.path = nullptr;
    CHECK(VerifyStoredFile(unnamed, absolute, absoluteBytes, path, sizeof(path), pathBytes).code ==
          StoredFileCode::InvalidArgument);
    char small[16];
    CHECK(VerifyStoredFile(file, absolute, absoluteBytes, small, sizeof(small), pathBytes).code ==
          StoredFileCode::PathTooLong);

    CHECK(IsStoreRoot(absolute, absoluteBytes));
    CHECK(!IsStoreRoot(absolute, 0));
    CHECK(!IsStoreRoot("/a\0b", 4));
}

TEST(ThirdPartyStore_FindsTheUserStore) {
    char root[MaxStorePathBytes];
    usize bytes = 0;
    const FileStatus found = GetStoreRoot(root, sizeof(root), bytes);
    if (found.code == FileCode::Unsupported) {
        printf("[SKIP] ThirdPartyStore_FindsTheUserStore: no store on this platform\n");
        return;
    }

    REQUIRE(found);
    CHECK(IsStoreRoot(root, bytes) && strlen(root) == bytes);
    constexpr usize SuffixBytes = 10;
    CHECK(bytes > SuffixBytes &&
          memcmp(root + bytes - SuffixBytes, "ThirdParty", SuffixBytes) == 0);

    // buffer가 모자라면 필요한 길이를 알려 준다.
    usize needed = 0;
    CHECK(GetStoreRoot(root, bytes, needed).code == FileCode::Overflow);
    CHECK(needed == bytes);
}

} // namespace third_party_store_tests_file
