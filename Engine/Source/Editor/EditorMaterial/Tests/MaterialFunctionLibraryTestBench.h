#pragma once

#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "../Private/MaterialFunctionLibrary.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Material/MaterialAssetHooks.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialModule.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialPinType.h>
#include <MaterialSchema/Nodes/Functions/FunctionsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionsNodeEnums.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <TestSupport/Test.h>

// 머티리얼 함수를 만들어 저장하고 색인하는 시험 대역이다(함수 목록과 Palette 시험이 함께 쓴다).
// 함수는 실제로 저장해 색인이 태그를 읽게 한다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::editor::test {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::nodegraph;
using material::FunctionInputType;
using material::MaterialPinType;

inline constexpr Guid LibraryGraph{0x4c49, 1};
inline constexpr Guid LibraryInput{0x4c49, 2};
inline constexpr Guid LibraryOutput{0x4c49, 3};
// 호출 노드 id의 앞부분이다(뒤는 부르는 함수).
inline constexpr uint64 LibraryCallSeed = 0x4c4aull;

struct LibraryBench {
    LibraryBench() noexcept
        : root("material-function-library"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), registrations(env.allocator),
          catalog(env.allocator, env.names) {
        ok = Make();
    }

    ~LibraryBench() {
        library.Reset();
        set.Reset();
    }

    bool Make() noexcept {
        Allocator& allocator = env.allocator;
        if (!env.Ready() || !project.ready || !project.files.Ready() || !project.Rebuild() ||
            !root.made || !RegisterMaterialTypes(env.modules) || !catalog.Initialize() ||
            !RegisterMaterialAssetHooks(hooks, registrations)) {
            return false;
        }

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto packages = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator, config);
        if (!packages || !packages.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return false;
        }

        set = Move(packages.Value());
        auto made =
            UniquePtr<MaterialFunctionLibrary>::TryMake(allocator, allocator, project.index);
        auto type = env.names.TryIntern("Material.FunctionCall");
        if (!made || !type) {
            return false;
        }

        library = Move(made.Value());
        callType = type.Value();
        return true;
    }

    // 입력 하나와 출력(withOutput)을 가진 함수를 만들고 change로 고쳐 저장한다.
    template <class ChangeFunction>
    bool Add(StringView path, uint64 id, FunctionInputType input, bool withOutput,
             ChangeFunction&& change) noexcept {
        auto parsed = ParseLogicalPath(env.allocator, path);
        if (!parsed ||
            !set->Create(parsed.Value(), GeneratedType<MaterialFunction>::Id(), FixedId(id))) {
            return false;
        }

        const bool filled = WithBorrow<MaterialFunction>(
            set->Registry(), RepresentativeOf(*set, id), [&](MaterialFunction& value) noexcept {
                value.exposeToLibrary = true;
                value.graph.domain = Intern("MaterialFunction");
                value.graph.mainGraph = LibraryGraph;
                Graph main(set->Registry().ObjectAllocator());
                main.id = LibraryGraph;
                change(value);
                return AddPin(main, "Material.FunctionInput", LibraryInput, &input) &&
                       (!withOutput ||
                        AddPin(main, "Material.FunctionOutput", LibraryOutput, nullptr)) &&
                       value.graph.graphs.TryPushBack(Move(main)).IsOk();
            });
        return filled && Save(id);
    }

    template <class ChangeFunction>
    bool Edit(uint64 id, ChangeFunction&& change) noexcept {
        return WithBorrow<MaterialFunction>(set->Registry(), RepresentativeOf(*set, id),
                                            [&](MaterialFunction& value) noexcept {
                                                change(value);
                                                return true;
                                            }) &&
               set->MarkDirty(FixedId(id)) && Save(id);
    }

    bool Save(uint64 id) noexcept {
        return set->Save(FixedId(id), lock, EditorSaveOptions{}).IsOk();
    }

    bool AddPin(Graph& graph, StringView type, Guid id, const FunctionInputType* input) noexcept {
        const material::MaterialNodeDefinition* definition = catalog.Catalog().Find(Intern(type));
        if (definition == nullptr) {
            return false;
        }

        NodePropertyWriter writer(env.allocator, definition->propertiesSchema());
        const bool written = writer.WriteGuid("id", id) &&
                             (input == nullptr || writer.WriteEnum("inputType", *input));
        auto bytes = writer.Finish();
        GraphNode node(set->Registry().ObjectAllocator());
        node.id = id;
        node.type = Intern(type);
        node.typeSchemaVersion = 1;
        return written && bytes && node.properties.bytes.TryAppend(bytes.Value().View()).IsOk() &&
               graph.nodes.TryPushBack(Move(node)).IsOk();
    }

    // 함수 id가 target을 부르게 하고 저장한다.
    bool AddCall(uint64 id, uint64 target) noexcept {
        const TypeSchema& reference = GeneratedType<material::MaterialAssetReference>::Schema();
        const Name type = Intern("Material.FunctionCall");
        NodePropertyWriter called(env.allocator, reference);
        NodePropertyWriter writer(env.allocator, catalog.Catalog().Find(type)->propertiesSchema());
        if (!called.WriteGuid("assetId", FixedId(target).value)) {
            return false;
        }

        auto record = called.Finish();
        if (!record || !writer.WriteRecord("materialFunction", reference, record.Value().View())) {
            return false;
        }

        auto bytes = writer.Finish();
        bool added = false;
        return bytes &&
               Edit(id,
                    [&](MaterialFunction& value) noexcept {
                        GraphNode node(set->Registry().ObjectAllocator());
                        node.id = Guid{LibraryCallSeed, target};
                        node.type = type;
                        node.typeSchemaVersion = 1;
                        added = node.properties.bytes.TryAppend(bytes.Value().View()) &&
                                value.graph.graphs[0].nodes.TryPushBack(Move(node));
                    }) &&
               added;
    }

    Name Intern(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    bool Refresh() noexcept {
        auto refreshed = library->Refresh();
        CHECK(refreshed);
        return refreshed && refreshed.Value();
    }

    // 이 핀에서 연 메뉴에 이름이 name인 함수가 나오는지다.
    bool Offers(MaterialPinType pin, PinDirection direction, StringView name) noexcept {
        Array<GraphActionEntry> entries(env.allocator);
        CHECK(library->AppendConnectable(callType, ToPinTypeId(pin), direction, entries));
        for (const GraphActionEntry& entry : entries) {
            if (entry.displayName == name) {
                return true;
            }
        }

        return false;
    }

    AssetEnv env;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> registrations;
    MaterialCookCatalog catalog;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    UniquePtr<MaterialFunctionLibrary> library;
    Name callType;
    bool ok = false;
};

inline bool AddCategory(MaterialFunction& value, StringView category) noexcept {
    String text(value.libraryCategories.GetAllocator());
    return text.TryAssign(category) && value.libraryCategories.TryPushBack(Move(text));
}

} // namespace rocks::editor::test

#endif // ROCKS_WITH_EDITOR_DATA
