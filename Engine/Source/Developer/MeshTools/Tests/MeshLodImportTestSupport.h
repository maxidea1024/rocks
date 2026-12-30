#pragma once

#include "SkinnedMeshTestSupport.h"

#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <MeshTools/Import/MeshLodImport.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <TestSupport/Test.h>

// 메시 객체 하나를 편집 명령처럼 고치는 시험 장면이다(Docs/Design/MeshEditor 10.14절 8·11.7절).
namespace rocks::mesh_lod_import_test {

template <class T>
struct LodScene {
    LodScene() noexcept
        : types(allocator), registration(types, allocator), names(allocator), bulk(allocator) {
        ready = RegisterMeshTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x4c4f4449ull, 1}, options);
        if (made) {
            registry = Move(made.Value());
        }

        if (!ready || registry.Get() == nullptr) {
            ready = false;
            return;
        }

        access = registry->OwnerAccess();
        auto object = registry->template NewObject<T>(access, TypeIdOf<T>());
        ready = object.IsOk();
        if (ready) {
            mesh = object.Value().Handle();
            root = Move(object.Value());
        }
    }

    ~LodScene() noexcept {
        root.Reset();
        registry.Reset();
        CHECK(registration.Unregister());
    }

    // 메시의 쓰기 Borrow를 쥔 채 edit(mesh, context)를 부른다(편집 명령과 같다).
    template <class Fn>
    bool Edit(Fn&& edit) noexcept {
        auto borrowed = registry->template ResolveForWrite<T>(access, mesh);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return false;
        }

        const MeshLodImportContext context{*registry, access, mesh, names};
        edit(*value.Value(), context);
        return true;
    }

    bool AddSlot(T& value, StringView name) noexcept {
        auto added = registry->AddElement(access, mesh, value.materialSlots);
        if (!added) {
            return false;
        }

        value.materialSlots[added.Value()].slotName = Intern(name);
        value.materialSlots[added.Value()].importedSlotName = Intern(name);
        return true;
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    // quad 원본을 담은 입력이다.
    MeshLodImportInput Input(const MeshSource& source, Span<const StringView> groups,
                             Span<const StringView> previous) noexcept {
        MeshLodImportInput input{.source = MeshSourceData(allocator),
                                 .groups = groups,
                                 .previousGroups = previous,
                                 .file = MeshLodImportFile(allocator)};
        CHECK(source.Store(bulk, names, input.source));
        CHECK(input.file.root.TryAssign("Project") && input.file.path.TryAssign("Art/Lod.glb"));
        return input;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    MemoryBulkSource bulk;
    UniquePtr<ObjectRegistry> registry;
    ObjectAccessContext access{};
    ObjectHandle mesh{};
    RootRef<T> root;
    bool ready = false;
};

} // namespace rocks::mesh_lod_import_test
