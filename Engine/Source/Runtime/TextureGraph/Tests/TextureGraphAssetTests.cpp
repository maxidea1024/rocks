#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <TextureGraph/TextureGraph.generated.h>
#include <TextureGraph/TextureGraph.h>
#include <TextureGraph/TextureGraphModuleTypes.h>

// TextureGraph 에셋 시험이다(Docs/Design/TextureGraph.ko.md 3장): 모듈이 타입을 등록하고, 새 에셋의
// 문서는 비었고, 등록을 되돌릴 수 있다.
namespace texture_graph_asset_tests_file {

using namespace rocks;

TEST(TextureGraph_RegistersAnEmptyAsset) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterTextureGraphTypes(registration));
    auto isAsset = types.IsA(ObjectTypeIdOf<TextureGraph>(), ObjectTypeIdOf<Asset>());
    CHECK(isAsset && isAsset.Value());
    {
        ObjectRegistry objects(allocator, types, {0x5458475241534554ull, 1});
        auto made =
            objects.NewObject<TextureGraph>(objects.OwnerAccess(), ObjectTypeIdOf<TextureGraph>());
        REQUIRE(made);
#if ROCKS_WITH_EDITOR_DATA
        {
            auto borrowed =
                objects.Resolve<TextureGraph>(objects.OwnerAccess(), made.Value().Handle());
            REQUIRE(borrowed && borrowed.Value().Get());
            const TextureGraph& graph = *borrowed.Value().Get().Value();
            CHECK(graph.document.graphs.IsEmpty() && graph.layout.graphs.IsEmpty());
        }
#endif

        made.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(registration.Unregister().IsOk());
}

} // namespace texture_graph_asset_tests_file
