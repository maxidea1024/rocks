#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 물리 재질 마스크 에셋의 시험이다(Docs/Design/PhysicsModule 14.4·14.10절): 패키지 왕복, 필드 검사,
// 질의 값 만들기와 그 오류, 할당 실패.
using namespace rocks;
namespace physical_material_mask_tests_file {

namespace {

// 3 × 2 마스크다: 빨강·초록·검정 / 색 없음·색 없음·파랑.
constexpr uint8 MaskCells[] = {0x10, 0xF7, 0xFF, 0xF2};

void SetFields(PhysicalMaterialMask& mask, const BulkDataRef& cells) noexcept {
    mask.uvChannel = 1;
    mask.addressX = MaterialMaskAddress::Clamp;
    mask.addressY = MaterialMaskAddress::Mirror;
    mask.width = 3;
    mask.height = 2;
    mask.cells = cells;
}

bool SameMask(const MaterialMaskData& data) noexcept {
    return data.uvChannel == 1 && data.addressX == MaterialMaskAddress::Clamp &&
           data.addressY == MaterialMaskAddress::Mirror && data.width == 3 && data.height == 2 &&
           asset_test::SameBytes(data.cells.View(), MaskCells);
}

ErrorCode MakeError(const PhysicalMaterialMask& mask, Allocator& allocator,
                    Span<const uint8> bytes) noexcept {
    auto made = mask.MakeMaskData(allocator, bytes);
    return made ? ErrorCode::None : made.Error();
}

} // namespace

} // namespace physical_material_mask_tests_file

using namespace physical_material_mask_tests_file;

// 패키지 왕복: 에디터·쿠킹 저장 → 로드 → 재저장 byte 일치. 두 종류에서 마스크 값이 같다.
TEST(PhysicalMaterialMask_PackageRoundTrip) {
    const PackageKind kinds[] = {PackageKind::Editor, PackageKind::Cooked};
    for (const PackageKind kind : kinds) {
        asset_test::AssetEnv env;
        REQUIRE(env.Ready());
        ObjectRegistry& registry = *env.source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(0x7a0), kind);
        REQUIRE(package);
        const ObjectHandle handle = asset_test::Make<PhysicalMaterialMask>(
            registry, GeneratedType<PhysicalMaterialMask>::Id(), package.Value().Handle(), "");
        PhysicalMaterialMask* mask = asset_test::Pointer<PhysicalMaterialMask>(registry, handle);
        REQUIRE(mask != nullptr);
        CHECK(!mask->HasMask() && mask->Validate());
        MemoryBulkSource bulk(env.allocator);
        auto cells = bulk.AddCopy(MaskCells);
        REQUIRE(cells);
        SetFields(*mask, cells.Value());
        PackageWriteOptions options =
            kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
        options.bulkSource = &bulk;
        const Array<uint8> first =
            asset_test::Write(env.allocator, registry, package.Value().Handle(), options);
        REQUIRE(!first.IsEmpty());
        Array<uint8> files[1] = {asset_test::Copy(env.allocator, first.View())};
        RootRef<Object> roots[1];
        ObjectHandle handles[1];
        REQUIRE(asset_test::LoadAll(env, *env.target, files, kind, nullptr, roots, handles));
        auto found = env.target->FindObject(env.target->OwnerAccess(), handles[0], StringView());
        REQUIRE(found);
        PhysicalMaterialMask* loaded =
            asset_test::Pointer<PhysicalMaterialMask>(*env.target, found.Value());
        Package* loadedPackage = asset_test::Pointer<Package>(*env.target, handles[0]);
        REQUIRE(loaded != nullptr && loadedPackage != nullptr);
        CHECK(loaded->HasMask() && loaded->Validate());
        auto bytes = loadedPackage->BulkBytes(loaded->cells);
        REQUIRE(bytes);
        auto made = loaded->MakeMaskData(env.allocator, bytes.Value());
        REQUIRE(made && made.Value());
        CHECK(SameMask(*made.Value()));
        CHECK(made.Value()->ColorAt(-5.0, 0.1) == static_cast<uint8>(MaterialMaskColor::Red));
        CHECK(made.Value()->ColorAt(0.9, 1.2) == static_cast<uint8>(MaterialMaskColor::Blue));
        auto contents =
            ReadPackage(env.allocator, first.View(), asset_test::LoadOptions(kind).read);
        REQUIRE(contents);
        const Array<uint8> resaved =
            asset_test::ResaveAsRead(env.allocator, *env.target, handles[0], contents.Value());
        CHECK(asset_test::SameBytes(first.View(), resaved.View()));
    }
}

// 필드와 byte의 규칙을 하나씩 어긴다. 그림이 없으면 null이고 오류가 아니다.
TEST(PhysicalMaterialMask_RejectsBadValues) {
    SystemAllocator allocator;
    MemoryBulkSource bulk(allocator);
    auto added = bulk.AddCopy(MaskCells);
    REQUIRE(added);
    const BulkDataRef cells = added.Value();
    struct Case {
        void (*change)(PhysicalMaterialMask&) noexcept;
        ErrorCode error;
    };

    const Case cases[] = {
        {[](PhysicalMaterialMask&) noexcept {}, ErrorCode::None},
        {[](PhysicalMaterialMask& mask) noexcept { mask.uvChannel = MaxMaterialMaskUvChannel; },
         ErrorCode::None},
        {[](PhysicalMaterialMask& mask) noexcept { mask.uvChannel = MaxMaterialMaskUvChannel + 1; },
         ErrorCode::InvalidArgument},
        {[](PhysicalMaterialMask& mask) noexcept {
             mask.addressX = static_cast<MaterialMaskAddress>(3);
         },
         ErrorCode::InvalidArgument},
        {[](PhysicalMaterialMask& mask) noexcept {
             mask.addressY = static_cast<MaterialMaskAddress>(3);
         },
         ErrorCode::InvalidArgument},
        {[](PhysicalMaterialMask& mask) noexcept { mask.width = 0; }, ErrorCode::CorruptData},
        {[](PhysicalMaterialMask& mask) noexcept { mask.width = 5; }, ErrorCode::CorruptData},
        {[](PhysicalMaterialMask& mask) noexcept { mask.height = 3; }, ErrorCode::CorruptData},
        {[](PhysicalMaterialMask& mask) noexcept {
             mask.width = 1;
             mask.height = 0xFFFFFFFF;
         },
         ErrorCode::CorruptData},
        // 크기만 있고 그림이 없다.
        {[](PhysicalMaterialMask& mask) noexcept { mask.cells = {}; }, ErrorCode::CorruptData},
    };
    for (const Case& item : cases) {
        PhysicalMaterialMask mask(allocator);
        SetFields(mask, cells);
        item.change(mask);
        auto valid = mask.Validate();
        CHECK(valid ? item.error == ErrorCode::None : valid.Error() == item.error);
        CHECK(MakeError(mask, allocator, MaskCells) == item.error);
    }

    // byte가 필드와 다르거나 색 번호가 아니다.
    PhysicalMaterialMask mask(allocator);
    SetFields(mask, cells);
    const uint8 wrong[] = {0x10, 0xF7, 0x8F, 0xF2};
    CHECK(MakeError(mask, allocator, {}) == ErrorCode::CorruptData);
    CHECK(MakeError(mask, allocator, Span<const uint8>(MaskCells, 3)) == ErrorCode::CorruptData);
    CHECK(MakeError(mask, allocator, wrong) == ErrorCode::CorruptData);

    PhysicalMaterialMask blank(allocator);
    auto made = blank.MakeMaskData(allocator, {});
    CHECK(made && !made.Value());
}

// 몇 번째 할당이 실패해도 OutOfMemory이고, 끝까지 간 호출은 기준과 같다.
TEST(PhysicalMaterialMask_AllocationFailures) {
    SystemAllocator allocator;
    MemoryBulkSource bulk(allocator);
    auto cells = bulk.AddCopy(MaskCells);
    REQUIRE(cells);
    PhysicalMaterialMask mask(allocator);
    SetFields(mask, cells.Value());
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        test::NFailAllocator failing(allocator);
        failing.FailOnAttempt(attempt);
        auto made = mask.MakeMaskData(failing, MaskCells);
        if (!made) {
            CHECK(made.Error() == ErrorCode::OutOfMemory);
            ++failures;
            continue;
        }

        CHECK(SameMask(*made.Value()));
        break;
    }

    CHECK(failures == 2);
}
