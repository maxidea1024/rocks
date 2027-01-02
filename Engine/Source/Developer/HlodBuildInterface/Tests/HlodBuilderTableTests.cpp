#include <Core/Memory/SystemAllocator.h>
#include <HlodBuildInterface/HlodBuilderTable.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 빌더 표와 입력 조회의 시험이다(Docs/Design/Hlod 4.1절).
using namespace rocks;
namespace hlod_builder_table_tests_file {

namespace {

class NamedBuilder final : public HlodBuilder {
public:
    explicit NamedBuilder(StringView name) noexcept : name_(name) {
    }

    StringView Name() const noexcept override {
        return name_;
    }

    uint32 Version() const noexcept override {
        return 1;
    }

    Result<void> ReadSettings(const HlodLayerAsset&, TypeRegistry&, Allocator&,
                              InstancedStruct<>&) const noexcept override {
        return Result<void>::Success();
    }

    Result<void> Build(Allocator&, const HlodBuildInput&,
                       HlodBuildOutput&) const noexcept override {
        return Result<void>::Success();
    }

private:
    StringView name_;
};

} // namespace

TEST(HlodBuilderTable_FindsByName) {
    SystemAllocator allocator;
    HlodBuilderTable table(allocator);
    const NamedBuilder first("First");
    const NamedBuilder second("Second");
    REQUIRE(table.Add(first));
    REQUIRE(table.Add(second));
    CHECK(table.Find("First") == &first);
    CHECK(table.Find("Second") == &second);
    CHECK(table.Find("first") == nullptr);
    CHECK(table.Find("") == nullptr);

    CHECK(table.Remove(first));
    CHECK(!table.Remove(first));
    CHECK(table.Find("First") == nullptr);
    CHECK(table.Find("Second") == &second);
    CHECK(table.Size() == 1);
}

TEST(HlodBuilderTable_Refusals) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    HlodBuilderTable table(failing);
    const NamedBuilder first("Same");
    const NamedBuilder second("Same");
    const NamedBuilder nameless("");
    failing.FailOnAttempt(1);
    auto failed = table.Add(first);
    CHECK((!failed && failed.Error() == ErrorCode::OutOfMemory && table.Size() == 0));
    REQUIRE(table.Add(first));
    auto taken = table.Add(second);
    CHECK((!taken && taken.Error() == ErrorCode::AlreadyExists));
    auto empty = table.Add(nameless);
    CHECK((!empty && empty.Error() == ErrorCode::InvalidArgument));
    // 이름이 같아도 등록하지 않은 객체는 빼지 않는다.
    CHECK(!table.Remove(second));
    CHECK(table.Find("Same") == &first);
}

TEST(HlodBuildInput_FindsMeshes) {
    SystemAllocator allocator;
    Array<HlodMeshFacts> meshes(allocator);
    for (uint64 low = 2; low <= 8; low += 2) {
        HlodMeshFacts facts(allocator);
        facts.mesh = AssetId{Guid{1, low}};
        REQUIRE(meshes.TryPushBack(Move(facts)));
    }

    HlodBuildInput input;
    CHECK(FindHlodMesh(input, AssetId{Guid{1, 2}}) == nullptr);
    input.meshes = meshes.View();
    for (uint64 low = 1; low <= 9; ++low) {
        const HlodMeshFacts* found = FindHlodMesh(input, AssetId{Guid{1, low}});
        CHECK(found == (low % 2 == 0 ? &meshes[low / 2 - 1] : nullptr));
    }
}

} // namespace hlod_builder_table_tests_file
