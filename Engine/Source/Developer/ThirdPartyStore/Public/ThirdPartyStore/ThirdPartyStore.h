#pragma once

#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Platform/File.h>

// 고정한 외부 바이너리의 사용자 단위 저장소를 읽는다. bootstrap 명령(Rocks.Tooling.Common
// ThirdPartyStore)이 저장소를 채우고, 이 모듈은 저장소의 위치와 파일 대조만 맡는다. 받거나 열지
// 않는다. 저장소의 파일을 여는 모듈은 열기 전에 VerifyStoredFile로 확인한다.
//
// 확인과 열기 사이에 파일을 바꾸는 경우는 막지 않는다. 저장소는 그 사용자만 쓰는 디렉터리이고,
// 거기에 쓸 수 있는 프로세스는 이미 그 사용자 권한으로 실행 중이다.
//
// 사용 예:
//   char root[third_party::MaxStorePathBytes];
//   char path[third_party::MaxStorePathBytes];
//   usize rootBytes = 0;
//   usize pathBytes = 0;
//   if (!third_party::GetStoreRoot(root, sizeof(root), rootBytes)) { ... }   // 저장소가 없는
//   플랫폼 if (auto checked = third_party::VerifyStoredFile(file, root, rootBytes, path,
//   sizeof(path),
//                                                    pathBytes);
//       !checked) { ... }                                                    // checked.code
//   library.Open(path, pathBytes);
//
// 모든 함수는 전역 상태가 없어 여러 스레드에서 불러도 된다.
namespace rocks::third_party {

// 저장소 경로와 그 안의 파일 경로의 최대 byte 수(NUL 포함)다.
inline constexpr usize MaxStorePathBytes = 4096;

// 저장소를 채우는 명령이다(저장소 루트에서 실행).
inline constexpr const char BootstrapCommand[] = "dotnet msbuild Rocks.proj /t:ThirdPartyBootstrap";

// manifest(ThirdParty.json)가 고정한 파일 하나다. 생성 표가 채운다. 문자열은 NUL로 끝나고 이
// 값보다 오래 산다.
struct StoredFile {
    // 저장소 안의 디렉터리 이름(내용 주소)이다.
    const char* storeKey = nullptr;
    // 그 디렉터리 기준 '/' 상대 경로다.
    const char* path = nullptr;
    // 파일 byte의 BLAKE3-256이다(manifest blake3).
    ContentHash hash;
    uint64 size = 0;
};

enum class StoredFileCode : uint8 {
    Success,
    // 저장소 루트가 절대 경로가 아니거나, 파일의 storeKey·path가 없다.
    InvalidArgument,
    // 경로가 buffer에 들어가지 않는다.
    PathTooLong,
    // 저장소에 파일이 없다. bootstrap을 실행해야 한다.
    NotBootstrapped,
    // 파일의 크기나 해시가 manifest와 다르다. 그 디렉터리를 지우고 bootstrap을 다시 한다.
    DigestMismatch,
    // 파일을 읽지 못했다(file에 OS 원인).
    ReadFailed
};

struct [[nodiscard]] StoredFileStatus {
    StoredFileCode code = StoredFileCode::Success;
    // NotBootstrapped·ReadFailed의 OS 원인이다.
    platform::FileStatus file;

    explicit operator bool() const noexcept {
        return code == StoredFileCode::Success;
    }
};

// 기본 저장소 루트(UTF-8 절대 경로, 끝 구분자 없음)를 buffer에 쓰고 길이를 bytes에 둔다(NUL도
// 쓴다). bootstrap과 같은 위치다: Windows %LOCALAPPDATA%\Rocks\ThirdParty, macOS
// ~/Library/Application Support/Rocks/ThirdParty. 디렉터리가 있는지는 보지 않는다. 실패: buffer
// 부족 Overflow(bytes에 필요한 길이, NUL 제외), 개발 호스트가 아닌 플랫폼 Unsupported, 그 밖은
// GetStandardDirectory의 오류다.
ROCKS_THIRDPARTYSTORE_API platform::FileStatus GetStoreRoot(char* buffer, usize capacity,
                                                            usize& bytes) noexcept;

// root(길이 지정, NUL 종료 불필요)가 저장소 루트로 쓸 수 있는 절대 경로인지다. null, 빈 값, NUL이
// 든 값, 상대 경로는 거짓이다.
ROCKS_THIRDPARTYSTORE_API bool IsStoreRoot(const char* root, usize bytes) noexcept;

// file의 전체 경로(<root>/<storeKey>/<path>, 호스트 구분자)를 path에 쓰고, 그 파일의 크기와 해시를
// 대조한다. Success일 때만 path를 열어도 된다. path는 NUL로 끝나고 pathBytes는 NUL을 뺀 길이다.
// 현재 디렉터리, PATH, 실행 파일 옆은 보지 않는다.
ROCKS_THIRDPARTYSTORE_API StoredFileStatus VerifyStoredFile(const StoredFile& file,
                                                            const char* root, usize rootBytes,
                                                            char* path, usize capacity,
                                                            usize& pathBytes) noexcept;

} // namespace rocks::third_party
