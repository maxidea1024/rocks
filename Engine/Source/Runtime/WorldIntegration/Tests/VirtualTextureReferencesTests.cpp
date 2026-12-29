// 가상 텍스처 목록을 렌더 데이터로 바꾸는 규칙의 시험이다(Docs/Design/VirtualTexture 8.1절).
#include <WorldIntegration/Rendering/VirtualTextureReferences.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

namespace rocks::test::virtual_texture_references_tests_file {

namespace {

constexpr uint64 ReferencesHigh = 0x7674726566000000ull;

AssetId ReferencesAsset(uint64 number) noexcept {
    return AssetId{Guid{ReferencesHigh, number}};
}

void AddReference(Array<SoftObjectRef<Object>>& references, AssetId asset,
                  const char* objectPath = "") noexcept {
    SoftObjectRef<Object> reference(references.GetAllocator());
    reference.asset = asset;
    REQUIRE(reference.objectPath.TryAssign(StringView(objectPath)));
    REQUIRE(references.TryPushBack(Move(reference)));
}

} // namespace

// 그릴 수 없는 항목과 되풀이된 항목은 빼고 순서를 지킨다.
TEST(VirtualTextureReferences_SkipsUnusable) {
    SystemAllocator allocator;
    Array<SoftObjectRef<Object>> references(allocator);
    CHECK(CollectVirtualTextures(references.View()).View().IsEmpty());
    AddReference(references, ReferencesAsset(2));
    AddReference(references, AssetId{});
    AddReference(references, ReferencesAsset(1), "Inner");
    AddReference(references, ReferencesAsset(1));
    AddReference(references, ReferencesAsset(2));
    const VirtualTextureIds textures = CollectVirtualTextures(references.View());
    REQUIRE(textures.View().Size() == 2);
    CHECK(textures.View()[0].asset == ReferencesAsset(2) &&
          textures.View()[1].asset == ReferencesAsset(1));
}

// 물체 하나의 상한까지만 담는다. 쓸 수 없는 항목은 세지 않는다.
TEST(VirtualTextureReferences_StopsAtTheLimit) {
    SystemAllocator allocator;
    Array<SoftObjectRef<Object>> references(allocator);
    constexpr usize limit = render::RenderMaxVirtualTexturesPerInstance;
    AddReference(references, AssetId{});
    for (usize index = 0; index < limit + 2; ++index) {
        AddReference(references, ReferencesAsset(index + 1));
    }

    const VirtualTextureIds textures = CollectVirtualTextures(references.View());
    REQUIRE(textures.View().Size() == limit);
    CHECK(textures.View()[limit - 1].asset == ReferencesAsset(limit));
}

} // namespace rocks::test::virtual_texture_references_tests_file
