#pragma once

#include <AssetRuntime/PackageFormat.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Platform/File.h>

namespace rocks {

// 패키지 파일 안 bulk 하나의 자리다(Docs/Design/AssetSystem 7.1절 15). 저장소
// (FilePackageBulkStore::LocateFile)가 채운 값은 저장소·패키지와 이어져 있지 않으므로 다른 스레드로
// 옮겨 읽을 수 있다.
struct PackageBulkFile {
    explicit PackageBulkFile(Allocator& allocator) noexcept : path(allocator) {
    }

    // 패키지 파일의 경로다.
    String path;
    // 자리를 알 때의 파일 지문이다. 읽을 때 다르면 파일이 바뀐 것이다.
    PackageFingerprint fingerprint{};
    // 저장 byte의 파일 offset이다.
    uint64 offset = 0;
    // 저장 크기·압축·CRC·원본 크기와 해시다(bulkId는 파일의 id다).
    PackageBulkEntry entry{};
};

// bulk 하나를 파일에서 읽어 압축을 풀고 out에 둔다. 저장소를 쓰지 않으므로 어느 스레드에서나
// 부른다. 큰 원본을 워커에서 읽을 때 쓴다. 저장소의 Read와 같은 확인을 한다(지문, CRC, 크기, 해시).
//
// 사용 예:
//   PackageBulkFile where(allocator);
//   auto located = store.LocateFile(ref, where);   // 저장소의 스레드
//   ... 워커 ...
//   Array<uint8> bytes(allocator);
//   auto read = ReadPackageBulkFile(allocator, platform::PhysicalFileSystem(), where, bytes);
//
// 오류: 파일이 바뀜 StaleHandle, 저장 byte 손상 CorruptData, 파일 열기·읽기의 오류, 할당 실패.
// 실패하면 out은 정해지지 않는다.
ROCKS_ASSETRUNTIME_API Result<void> ReadPackageBulkFile(Allocator& allocator,
                                                        platform::FileSystem& files,
                                                        const PackageBulkFile& where,
                                                        Array<uint8>& out) noexcept;

} // namespace rocks
