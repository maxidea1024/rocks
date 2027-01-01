#include "BakeBulk.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Object/ObjectRegistry.h>

namespace rocks::bake_bulk {

namespace BakeBulk_cpp {

namespace {

// 할당 실패는 돌려주고, 나머지는 bulk에 남긴다.
Result<void> Fail(BakeBulk& bulk, ErrorCode error) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(error);
    }

    bulk.state = BakeBulkState::Failed;
    bulk.error = error;
    return Result<void>::Success();
}

} // namespace

} // namespace BakeBulk_cpp

Result<void> LocateBakeBulk(const EditorPackageSet& packages, BakeBulk& bulk) noexcept {
    using namespace BakeBulk_cpp;
    const EditorPackageInfo* info = packages.Find(bulk.package);
    if (info == nullptr) {
        return Fail(bulk, ErrorCode::NotFound);
    }

    // 파일이 없는 패키지(파생 에셋)는 저장소도 없다.
    if (info->store == nullptr) {
        bulk.state = BakeBulkState::Unsaved;
        return Result<void>::Success();
    }

    auto located = info->store->LocateFile(bulk.ref, bulk.file);
    if (!located) {
        return Fail(bulk, located.Error());
    }

    bulk.state = located.Value() ? BakeBulkState::InFile : BakeBulkState::Unsaved;
    return Result<void>::Success();
}

Result<void> CopyBakeBulk(EditorPackageSet& packages, BakeBulk& bulk) noexcept {
    using namespace BakeBulk_cpp;
    auto opened = packages.Open(bulk.package);
    if (!opened) {
        return Fail(bulk, opened.Error());
    }

    auto package = packages.Registry().Resolve<Package>(packages.Access(), opened.Value());
    if (!package) {
        return Fail(bulk, package.Error());
    }

    auto value = package.Value().Get();
    if (!value) {
        return Fail(bulk, value.Error());
    }

    auto bytes = value.Value()->BulkBytes(bulk.ref);
    if (!bytes) {
        return Fail(bulk, bytes.Error());
    }

    bulk.bytes.Clear();
    if (auto copied = bulk.bytes.TryAppend(bytes.Value()); !copied) {
        return copied;
    }

    bulk.state = BakeBulkState::Copied;
    return Result<void>::Success();
}

Result<void> ReadBakeBulk(platform::FileSystem& files, const BakeBulk& bulk,
                          Array<uint8>& out) noexcept {
    out.Clear();
    switch (bulk.state) {
    case BakeBulkState::InFile:
        return ReadPackageBulkFile(out.GetAllocator(), files, bulk.file, out);
    case BakeBulkState::Copied:
        return out.TryAppend(bulk.bytes.View());
    case BakeBulkState::Unsaved:
        return Result<void>::Failure(ErrorCode::NotReady);
    case BakeBulkState::Failed:
        break;
    }

    return Result<void>::Failure(bulk.error);
}

} // namespace rocks::bake_bulk
