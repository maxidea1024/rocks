#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/PackageBulkFile.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

namespace platform {

class FileSystem;

} // namespace platform

} // namespace rocks

// 추출이 읽는 에셋 원본의 bulk 하나다(Docs/Design/Ignis 14.20.9절 IG-V6a "bulk"). 4K 텍스처의
// 원본은 읽고 푸는 데 한 프레임을 넘기므로, 게임 스레드는 파일 안의 자리만 받아 오고 추출 스레드가
// 읽는다. 저장하지 않은 것만 게임 스레드가 복사한다.
//
// 예:
//   BakeBulk bulk(allocator);
//   bulk.package = asset; bulk.ref = texture.source.bulk;
//   LocateBakeBulk(packages, bulk);                                       // 게임 스레드
//   if (bulk.state == BakeBulkState::Unsaved) { CopyBakeBulk(packages, bulk); } // 게임 스레드
//   auto read = reader.Read(bulk, bytes);                                 // 추출 스레드
namespace rocks::bake_bulk {

enum class BakeBulkState : uint8 {
    // 아직 자리를 받지 않았거나, error 때문에 읽을 수 없다.
    Failed,
    // file에서 읽는다.
    InFile,
    // 파일에 없다. CopyBakeBulk로 복사해야 읽을 수 있다.
    Unsaved,
    // bytes에 있다.
    Copied,
};

struct BakeBulk {
    explicit BakeBulk(Allocator& allocator) noexcept : file(allocator), bytes(allocator) {
    }

    BakeBulk(BakeBulk&&) noexcept = default;
    BakeBulk& operator=(BakeBulk&&) noexcept = default;

    AssetId package;
    BulkDataRef ref{};
    BakeBulkState state = BakeBulkState::Failed;
    // Failed인 까닭이다.
    ErrorCode error = ErrorCode::NotFound;
    PackageBulkFile file;
    Array<uint8> bytes;
};

// package와 ref를 채운 bulk의 자리를 찾는다. 읽지 않으므로 빠르다. 패키지는 열려 있어야 한다. 찾지
// 못하면 까닭을 bulk에 남긴다. 오류: 할당 실패. 스레드: 게임 스레드.
Result<void> LocateBakeBulk(const EditorPackageSet& packages, BakeBulk& bulk) noexcept;

// Unsaved인 bulk를 복사한다. 패키지가 닫혀 있으면 연다. 읽지 못하면 까닭을 bulk에 남긴다. 오류:
// 할당 실패. 스레드: 게임 스레드.
ROCKS_IGNIS_API Result<void> CopyBakeBulk(EditorPackageSet& packages, BakeBulk& bulk) noexcept;

// bulk의 원본 byte를 out에 담는다(앞 값은 지운다). 확인은 패키지에서 읽을 때와 같다. 오류: bulk에
// 남은 까닭, ReadPackageBulkFile의 오류. 스레드: 아무 스레드.
ROCKS_IGNIS_API Result<void> ReadBakeBulk(platform::FileSystem& files, const BakeBulk& bulk,
                                          Array<uint8>& out) noexcept;

} // namespace rocks::bake_bulk
