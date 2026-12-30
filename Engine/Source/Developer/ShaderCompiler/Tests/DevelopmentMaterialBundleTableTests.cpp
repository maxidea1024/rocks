#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <ShaderCore/ShaderLibrary.h>
#include <TestSupport/Test.h>

// 개발 머티리얼 묶음 표 시험이다(Docs/Design/MaterialSystem 11.6절 "MDS-1 세부" 시험 1항).
namespace development_material_bundle_table_tests {

namespace {

// 다른 스레드가 올린 snapshot을 기다리는 쪽이 받는지 볼 때의 기다림 상한(ms)이다(판정은 gate —
// 상한은 끝나지 않는 시험을 막는다).
constexpr rocks::uint32 PublishWaitLimitMilliseconds = 10'000;

rocks::Allocator& TestAllocator() noexcept {
    static rocks::SystemAllocator allocator;
    return allocator;
}

rocks::ContentHash SetId(rocks::uint8 seed) noexcept {
    rocks::ContentHash hash;
    for (rocks::usize index = 0; index < rocks::ContentHash::Bytes; ++index) {
        hash.bytes[index] = static_cast<rocks::uint8>(seed + index);
    }

    return hash;
}

rocks::shader::MaterialShaderBundle Bundle(rocks::StringView format,
                                           const rocks::ContentHash& setId) noexcept {
    rocks::shader::MaterialShaderBundle bundle;
    bundle.formatId = format;
    bundle.shaderSetId = setId;
    bundle.materialSource = "float4 MaterialTestSource() { return 0; }";
    return bundle;
}

// 다른 스레드에서 gate가 열리면 snapshot을 올린다.
struct Publisher {
    rocks::shader::DevelopmentMaterialBundleTable* table = nullptr;
    rocks::SharedPtr<const rocks::shader::DevelopmentMaterialBundleSnapshot> snapshot;
    rocks::platform::ManualResetEvent go;
    bool published = false;

    static void Entry(void* context) noexcept {
        auto& self = *static_cast<Publisher*>(context);
        (void)self.go.Wait();
        self.published = self.table->Publish(self.snapshot).IsOk();
    }
};

} // namespace

// 표는 처음 null·0이고, Publish가 세대를 올리고, null은 거부하고, 다른 스레드의 Publish를
// WaitForChange가 받고, Reset은 snapshot만 놓는다. snapshot은 형식별로 묶음을 보여 주고, 공유
// 사본은 두 snapshot이 같은 객체를 가리킨다(null·빈 형식 거부).
TEST(DevelopmentMaterialBundles_TablePublishesAndWakes) {
    rocks::Allocator& allocator = TestAllocator();
    rocks::shader::DevelopmentMaterialBundleTable table;
    rocks::shader::DevelopmentMaterialBundleCurrent first = table.Current();
    CHECK(!first.snapshot);
    CHECK(first.generation == 0);
    CHECK(!table.WaitForChange(0, 0));
    CHECK(table.Publish(nullptr).Error() == rocks::ErrorCode::InvalidArgument);
    CHECK(table.Generation() == 0);

    auto made = rocks::SharedPtr<rocks::shader::DevelopmentMaterialBundleSnapshot>::TryMake(
        allocator, allocator);
    REQUIRE(made);
    rocks::shader::DevelopmentMaterialBundleSnapshot& snapshot = *made.Value();
    const rocks::ContentHash d3d12 = SetId(1);
    const rocks::ContentHash vulkan = SetId(2);
    REQUIRE(snapshot.Add(Bundle("D3D12_SM6", d3d12)));
    REQUIRE(snapshot.Add(Bundle("VULKAN_SM5", vulkan)));
    CHECK(snapshot.Add(Bundle("", d3d12)).Error() == rocks::ErrorCode::InvalidArgument);
    rocks::shader::MaterialShaderBundle empty = Bundle("D3D12_SM6", d3d12);
    empty.materialSource = rocks::StringView();
    CHECK(snapshot.Add(empty).Error() == rocks::ErrorCode::InvalidArgument);
    REQUIRE(snapshot.Bundles().Size() == 2);
    CHECK(snapshot.Contains("D3D12_SM6", rocks::shader::MaterialShaderBundleId(d3d12)));
    CHECK(!snapshot.Contains("D3D12_SM6", rocks::shader::MaterialShaderBundleId(vulkan)));
    CHECK(!snapshot.Contains("METAL_SM5", rocks::shader::MaterialShaderBundleId(d3d12)));
    rocks::Array<rocks::shader::MaterialShaderBundle> views(allocator);
    REQUIRE(snapshot.Views("D3D12_SM6", views));
    REQUIRE(views.Size() == 1);
    CHECK(views[0].shaderSetId == d3d12);
    CHECK(views[0].materialSource == snapshot.Bundles()[0]->source.View());
    REQUIRE(snapshot.Views("METAL_SM5", views));
    CHECK(views.IsEmpty());

    CHECK(rocks::shader::MakeDevelopmentMaterialBundle(allocator, Bundle("", d3d12)).Error() ==
          rocks::ErrorCode::InvalidArgument);
    CHECK(snapshot.AddShared(nullptr).Error() == rocks::ErrorCode::InvalidArgument);
    auto shared =
        rocks::shader::MakeDevelopmentMaterialBundle(allocator, Bundle("D3D12_SM6", d3d12));
    REQUIRE(shared);
    auto other = rocks::SharedPtr<rocks::shader::DevelopmentMaterialBundleSnapshot>::TryMake(
        allocator, allocator);
    REQUIRE(other);
    REQUIRE(other.Value()->AddShared(shared.Value()));
    auto third = rocks::SharedPtr<rocks::shader::DevelopmentMaterialBundleSnapshot>::TryMake(
        allocator, allocator);
    REQUIRE(third);
    REQUIRE(third.Value()->AddShared(shared.Value()));
    CHECK(other.Value()->Bundles()[0].Get() == third.Value()->Bundles()[0].Get());
    CHECK(third.Value()->Contains("D3D12_SM6", rocks::shader::MaterialShaderBundleId(d3d12)));

    auto published = table.Publish(made.Value());
    REQUIRE(published);
    CHECK(published.Value() == 1);
    CHECK(table.WaitForChange(0, 0));
    CHECK(!table.WaitForChange(1, 0));
    rocks::shader::DevelopmentMaterialBundleCurrent current = table.Current();
    CHECK(current.generation == 1);
    CHECK(current.snapshot.Get() == made.Value().Get());

    // 다른 스레드: gate를 연 뒤에만 올리므로 기다리는 쪽이 받는 것은 그 Publish다.
    Publisher publisher;
    publisher.table = &table;
    publisher.snapshot = made.Value();
    rocks::platform::Thread thread;
    REQUIRE(thread.Start(&Publisher::Entry, &publisher, rocks::platform::ThreadOptions{}) ==
            rocks::platform::ThreadStatus::Success);
    publisher.go.Signal();
    CHECK(table.WaitForChange(1, PublishWaitLimitMilliseconds));
    (void)thread.Join();
    CHECK(publisher.published);
    CHECK(table.Generation() == 2);

    table.Reset();
    current = table.Current();
    CHECK(!current.snapshot);
    CHECK(current.generation == 2);
}

// 칸 둘(머티리얼, 노드 미리보기): 한 칸을 올리거나 놓아도 다른 칸의 묶음은 남고, 읽는 쪽은 이은
// 목록 하나를 본다. 묶음이 있는 칸이 하나면 그 snapshot 그대로다.
TEST(DevelopmentMaterialBundles_ChannelsStayApart) {
    using namespace rocks::shader;
    using Snapshot = rocks::SharedPtr<DevelopmentMaterialBundleSnapshot>;
    rocks::Allocator& allocator = TestAllocator();
    DevelopmentMaterialBundleTable table;
    const auto snapshotOf = [&](rocks::Span<const rocks::uint8> seeds) noexcept {
        auto made = Snapshot::TryMake(allocator, allocator);
        for (const rocks::uint8 seed : seeds) {
            CHECK(made && made.Value()->Add(Bundle("D3D12_SM6", SetId(seed))));
        }

        return made ? made.Value() : Snapshot();
    };
    const auto holds = [&](rocks::Span<const rocks::uint8> seeds) noexcept {
        const DevelopmentMaterialBundleCurrent current = table.Current();
        if (!current.snapshot || current.snapshot->Bundles().Size() != seeds.Size()) {
            return false;
        }

        for (rocks::usize index = 0; index < seeds.Size(); ++index) {
            if (!(current.snapshot->Bundles()[index]->shaderSetId == SetId(seeds[index]))) {
                return false;
            }
        }

        return true;
    };

    constexpr DevelopmentMaterialChannel Previews = DevelopmentMaterialChannel::NodePreviews;
    constexpr DevelopmentMaterialChannel Materials = DevelopmentMaterialChannel::Materials;
    const rocks::uint8 firstMaterials[] = {1, 2};
    const rocks::uint8 firstPreviews[] = {10};
    REQUIRE(table.Publish(snapshotOf(firstPreviews), Previews));
    CHECK(holds(firstPreviews));
    CHECK(table.Current().GenerationOf(Previews) == 1);
    CHECK(table.Current().GenerationOf(Materials) == 0);

    REQUIRE(table.Publish(snapshotOf(firstMaterials)));
    const rocks::uint8 joined[] = {1, 2, 10};
    CHECK(holds(joined));
    CHECK(table.Current().GenerationOf(Previews) == 1);
    CHECK(table.Current().GenerationOf(Materials) == 2 && table.Generation() == 2);

    // 다시 올린 칸만 바뀐다.
    const rocks::uint8 nextPreviews[] = {11, 12};
    REQUIRE(table.Publish(snapshotOf(nextPreviews), Previews));
    const rocks::uint8 rejoined[] = {1, 2, 11, 12};
    CHECK(holds(rejoined));
    CHECK(table.Current().GenerationOf(Materials) == 2);

    // 빈 칸은 없는 것과 같다.
    const Snapshot materials = snapshotOf(firstMaterials);
    REQUIRE(table.Publish(snapshotOf({}), Previews));
    REQUIRE(table.Publish(materials));
    CHECK(table.Current().snapshot.Get() == materials.Get());

    REQUIRE(table.Publish(snapshotOf(nextPreviews), Previews));
    table.Reset(Materials);
    CHECK(holds(nextPreviews));
    table.Reset(Previews);
    CHECK(!table.Current().snapshot);
}

// 앞 결과는 그 묶음을 가진 칸을 다시 올릴 때까지 맞다. 다른 칸을 올려도 판정은 그대로다.
TEST(DevelopmentMaterialBundles_JudgedPerChannel) {
    using namespace rocks::shader;
    using Snapshot = rocks::SharedPtr<DevelopmentMaterialBundleSnapshot>;
    rocks::Allocator& allocator = TestAllocator();
    constexpr DevelopmentMaterialChannel Previews = DevelopmentMaterialChannel::NodePreviews;
    constexpr rocks::uint8 MaterialSeed = 1;
    constexpr rocks::uint8 PreviewSeed = 10;
    const rocks::uint64 material = MaterialShaderBundleId(SetId(MaterialSeed));
    const rocks::uint64 preview = MaterialShaderBundleId(SetId(PreviewSeed));
    DevelopmentMaterialBundleTable table;
    const auto publish = [&](rocks::uint8 seed, DevelopmentMaterialChannel channel) noexcept {
        auto made = Snapshot::TryMake(allocator, allocator);
        return made && made.Value()->Add(Bundle("D3D12_SM6", SetId(seed))) &&
               table.Publish(made.Value(), channel);
    };
    REQUIRE(publish(MaterialSeed, DevelopmentMaterialChannel::Materials));
    const rocks::uint64 built = table.Generation();
    CHECK(table.Current().IsJudged("D3D12_SM6", material, built));
    CHECK(!table.Current().IsJudged("D3D12_SM6", material, built - 1));
    CHECK(!table.Current().IsJudged("VULKAN_SM5", material, built));

    REQUIRE(publish(PreviewSeed, Previews));
    CHECK(table.Current().IsJudged("D3D12_SM6", material, built));
    CHECK(!table.Current().IsJudged("D3D12_SM6", preview, built));

    REQUIRE(publish(MaterialSeed, DevelopmentMaterialChannel::Materials));
    CHECK(!table.Current().IsJudged("D3D12_SM6", material, built));
}

// 결과는 묶음 snapshot과 따로 바뀐다. 처음엔 없고, 올리거나 놓을 때마다 순번이 오르며, 실패와
// 셰이더 수를 형식과 묶음 id로 찾는다.
TEST(DevelopmentMaterialBundles_ResultsFollowTheirOwnRevision) {
    using namespace rocks::shader;
    rocks::Allocator& allocator = TestAllocator();
    DevelopmentMaterialBundleTable table;
    CHECK(!table.Results().results && table.ResultsRevision() == 0);
    CHECK(table.PublishResults(nullptr, 1).Error() == rocks::ErrorCode::InvalidArgument);

    auto results = rocks::SharedPtr<DevelopmentMaterialResults>::TryMake(allocator, allocator);
    REQUIRE(results);
    rocks::Array<ShaderDiagnostic> diagnostics(allocator);
    REQUIRE(
        ParseShaderDiagnostics("/Engine/Generated/Material.rsh:7:3: error: broken", diagnostics));
    constexpr rocks::uint64 FailedBundle = 42;
    constexpr rocks::uint64 RebuiltGeneration = 3;
    REQUIRE(results.Value()->AddFailure(
        "D3D12_SM6", FailedBundle, ShaderBundleDropReason::JobFailed, rocks::Move(diagnostics)));
    const DevelopmentMaterialFailure* found =
        results.Value()->FindFailure("D3D12_SM6", FailedBundle);
    REQUIRE(found != nullptr && found->diagnostics.Size() == 1);
    CHECK(found->diagnostics[0].line == 7);
    CHECK(results.Value()->FindFailure("VULKAN_SM5", FailedBundle) == nullptr);
    CHECK(results.Value()->FindFailure("D3D12_SM6", FailedBundle + 1) == nullptr);

    // 형식마다 묶음 id가 같아도 수는 다르다.
    constexpr rocks::uint64 CompiledBundle = 43;
    rocks::Array<ShaderBundleShaderCount> first(allocator);
    rocks::Array<ShaderBundleShaderCount> second(allocator);
    REQUIRE(first.TryPushBack({.bundleId = CompiledBundle, .shaders = 12}));
    REQUIRE(second.TryPushBack({.bundleId = CompiledBundle, .shaders = 7}));
    REQUIRE(results.Value()->AddCompiled("D3D12_SM6", rocks::Move(first)));
    REQUIRE(results.Value()->AddCompiled("VULKAN_SM5", rocks::Move(second)));
    CHECK(results.Value()->ShaderCount("D3D12_SM6", CompiledBundle) == 12);
    CHECK(results.Value()->ShaderCount("VULKAN_SM5", CompiledBundle) == 7);
    CHECK(results.Value()->ShaderCount("D3D11_SM5", CompiledBundle) == 0);
    CHECK(results.Value()->ShaderCount("D3D12_SM6", FailedBundle) == 0);

    auto published = table.PublishResults(results.Value(), RebuiltGeneration);
    REQUIRE(published);
    CHECK(published.Value() == 1 && table.ResultsRevision() == 1);
    CHECK(table.Results().results.Get() == results.Value().Get());
    CHECK(table.Results().generation == RebuiltGeneration && table.Generation() == 0);
    CHECK(table.Results().finishedGeneration == RebuiltGeneration);
    // 취소한 다시 만들기는 앞 결과를 남긴다.
    table.NoteStopped(RebuiltGeneration + 1);
    CHECK(table.Results().generation == RebuiltGeneration && table.ResultsRevision() == 1);
    CHECK(table.Results().finishedGeneration == RebuiltGeneration + 1);
    table.NoteStopped(RebuiltGeneration);
    CHECK(table.Results().finishedGeneration == RebuiltGeneration + 1);
    table.ResetResults();
    CHECK(!table.Results().results && table.Results().generation == 0 &&
          table.ResultsRevision() == 2);
}

} // namespace development_material_bundle_table_tests
