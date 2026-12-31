#include "FontCookRig.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <Font/TextLibraryData.generated.h>
#include <FontTools/TextLibraryDataCook.h>
#include <TestSupport/Test.h>

// TextLibraryData 쿠킹 처리기의 시험이다(Docs/Design/Font 15.9절).
using namespace rocks;
namespace text_library_data_cook_tests_file {

namespace {

using font_cook_test::CookChoices;
using font_cook_test::CookOutput;
using font_cook_test::FontCookLogs;
using font_cook_test::FontCookRig;

constexpr uint64 DataPackage = 0x0f10;
constexpr uint32 SidecarFlag = static_cast<uint32>(BulkEntryFlags::Sidecar);

struct DataCookRig {
    DataCookRig() noexcept {
        for (usize index = 0; index < sizeof(bytes); ++index) {
            bytes[index] = static_cast<uint8>(index * 7u);
        }

        auto added = rig.bulk.AddCopy(bytes);
        ready = rig.ready && added &&
                rig.scene.AddPackage(DataPackage, TypeIdOf<TextLibraryData>(), package, asset);
        if (ready) {
            Edit().data = added.Value();
        }
    }

    TextLibraryData& Edit() noexcept {
        return *asset_test::Pointer<TextLibraryData>(rig.scene.Registry(), asset);
    }

    CookOutput Cook(const CookChoices& choices = {}) noexcept {
        return rig.Cook(TextLibraryDataCookProcessor(), DataPackage, package.Handle(), choices);
    }

    uint8 bytes[4096] = {};
    FontCookRig rig;
    RootRef<Object> package;
    ObjectHandle asset{};
    bool ready = false;
};

} // namespace

// 자료를 그대로 패키지 안에 둔다. sidecar 출력이 있어도 나누지 않는다.
TEST(TextLibraryDataCook_KeepsTheDataInThePackage) {
    DataCookRig data;
    REQUIRE(data.ready);
    const BulkDataRef before = data.Edit().data;
    const CookOutput cooked = data.Cook();
    REQUIRE(cooked.error == ErrorCode::None);
    PackageReadOptions options;
    options.expectedKind = PackageKind::Cooked;
    auto contents =
        ReadPackage(data.rig.scene.env.allocator, cooked.asset.package.View(), options, nullptr);
    REQUIRE(contents && contents.Value().bulkEntries.Size() == 1);
    const PackageBulkEntry& entry = contents.Value().bulkEntries[0];
    CHECK((entry.flags & SidecarFlag) == 0 && cooked.asset.sidecar.IsEmpty());
    CHECK(entry.rawBytes == sizeof(data.bytes) && entry.hash == before.hash);
    CHECK(data.Edit().data == before);
}

// 서버의 패키지에는 자료가 없다.
TEST(TextLibraryDataCook_ServerHasNoData) {
    DataCookRig data;
    REQUIRE(data.ready);
    data.rig.UseServerProfile();
    const BulkDataRef before = data.Edit().data;
    const CookOutput cooked = data.Cook({.sidecar = false});
    REQUIRE(cooked.error == ErrorCode::None);
    PackageReadOptions options;
    options.expectedKind = PackageKind::Cooked;
    auto contents =
        ReadPackage(data.rig.scene.env.allocator, cooked.asset.package.View(), options, nullptr);
    REQUIRE(contents);
    CHECK(contents.Value().bulkEntries.IsEmpty());
    CHECK(cooked.asset.package.Size() < sizeof(data.bytes));
    CHECK(data.Edit().data == before);
}

// 빈 자료, 저장소에 없는 자료, 다른 타입은 서버에서도 거부하고 에디터 객체를 바꾸지
// 않는다.
TEST(TextLibraryDataCook_RefusesWhatCannotBeUsed) {
    for (const bool server : {false, true}) {
        DataCookRig data;
        REQUIRE(data.ready);
        if (server) {
            data.rig.UseServerProfile();
        }

        const BulkDataRef good = data.Edit().data;
        FontCookLogs logs;
        data.Edit().data = {};
        const CookOutput empty = data.Cook();
        CHECK(empty.error == ErrorCode::NotReady &&
              empty.failure.code == AssetDiagnosticCode::InvalidSource);
        CHECK(logs.Count() == 1 && data.Edit().data.IsEmpty());

        data.Edit().data = good;
        data.rig.bulk.Clear();
        const CookOutput missing = data.Cook();
        CHECK(missing.error == ErrorCode::NotFound &&
              missing.failure.code == AssetDiagnosticCode::InvalidSource);
        CHECK(data.Edit().data == good);

        const CookOutput wrong =
            data.rig.Cook(TextLibraryDataCookProcessor(), font_test::FontAssetScene::FontPackage,
                          data.rig.scene.packages[2].Handle());
        CHECK(wrong.error == ErrorCode::TypeMismatch &&
              wrong.failure.code == AssetDiagnosticCode::TypeMismatch);
    }
}

// 저장된 해시와 다른 byte를 새 해시로 쿠킹하지 않는다.
TEST(TextLibraryDataCook_RefusesBytesOfAnotherHash) {
    DataCookRig data;
    REQUIRE(data.ready);
    BulkDataRef changed = data.Edit().data;
    changed.hash.bytes[0] ^= 1u;
    data.Edit().data = changed;
    const CookOutput damaged = data.Cook();
    CHECK(damaged.error == ErrorCode::CorruptData &&
          damaged.failure.code == AssetDiagnosticCode::InvalidSource);
    CHECK(data.Edit().data == changed);
}

} // namespace text_library_data_cook_tests_file
