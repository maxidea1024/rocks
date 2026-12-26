#pragma once

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Functions/MaterialFunctionInstanceSettings.h"
#include "../Private/Instances/MaterialInstanceAssets.h"
#include "../Private/Instances/MaterialInstanceCreation.h"
#include "../Private/Instances/MaterialInstancePreview.h"

#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorMaterial/EditorMaterial.module.generated.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialAssetHooks.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialModule.h>
#include <MaterialSchema/ScalarParameterOverride.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>

// 머티리얼 인스턴스 에셋 시험의 장면이다: 엔진 Content에 에셋 하나가 있는 디스크 프로젝트의 에셋
// 세션과 머티리얼 하나.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_asset_test {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::AssetOperationReport;

inline constexpr StringView RockPath = "/Game/Rocks/M_Rock";
inline constexpr StringView RockInstancePath = "/Game/Rocks/MI_Rock";
inline constexpr StringView EngineAssetPath = "/Engine/Shapes/M_Engine";
inline constexpr Guid MossParameter{0x4d4941, 1};
inline constexpr float MossValue = 0.75f;

struct InstanceAssetBench {
    InstanceAssetBench() noexcept
        : sources(env.allocator), scene(env, "instance-assets", "instance-assets-engine"),
          registrations(env.allocator), report(env.allocator) {
        ok = Make();
    }

    bool Make() noexcept {
        if (!env.Ready() || !RegisterMaterialTypes(env.modules) ||
            !generated::EditorMaterial::RegisterModuleTypes(env.modules) ||
            !RegisterMaterialAssetHooks(scene.hooks, registrations) || !MakeSources(env, sources) ||
            !scene.Prepare(env, nullptr) ||
            !WriteContentFile(env.allocator, scene.engine, "Shapes/M_Engine.rasset",
                              sources.leaf.View()) ||
            !scene.Open(env)) {
            return false;
        }

        rock = MakeAsset<Material>(RockPath);
        return !rock.IsNull();
    }

    EditorAssetSession& Session() noexcept {
        return scene.session;
    }

    EditorPackageSet& Packages() noexcept {
        return scene.session.Packages();
    }

    // 빈 T 에셋을 만들어 저장한다. 못 만들면 null id다.
    template <class T>
    AssetId MakeAsset(StringView path) noexcept {
        const bool made =
            Session()
                .CreateAsset(path, ObjectTypeIdOf<T>(), editor::AssetCreateInitializer{}, report)
                .IsOk();
        return made ? report.id : AssetId{};
    }

    // path에 parent의 인스턴스를 만든다.
    AssetId MakeInstance(StringView path, AssetId parent, AssetId parametersFrom = {}) noexcept {
        const Result<AssetId> made = editor::CreateMaterialInstance(
            Session(), {.path = path, .parent = parent, .parametersFrom = parametersFrom}, report);
        return made ? made.Value() : AssetId{};
    }

    // asset의 T 객체를 body(T&)로 고치거나 읽는다(저장하지 않는다).
    template <class T, class Body>
    bool With(AssetId asset, Body&& body) noexcept {
        const Result<ObjectHandle> object = editor::OpenMaterialAsset(Packages(), asset);
        return object &&
               WithBorrow<T>(Packages().Registry(), object.Value(), static_cast<Body&&>(body));
    }

    // 함수 인스턴스의 부모다.
    AssetId FunctionParentOf(AssetId asset) noexcept {
        const Result<AssetId> parent = editor::ReadFunctionInstanceParent(Packages(), Open(asset));
        return parent ? parent.Value() : AssetId{};
    }

    // 색인이 아는 asset의 타입이다.
    bool HasType(StringView path, TypeId type) noexcept {
        const AssetIndexEntry* entry = scene.Entry(path);
        return entry != nullptr && entry->type == type;
    }

    ObjectHandle Open(AssetId asset) noexcept {
        const Result<ObjectHandle> object = editor::OpenMaterialAsset(Packages(), asset);
        return object ? object.Value() : ObjectHandle{};
    }

    AssetId ParentOf(AssetId asset) noexcept {
        const Result<AssetId> parent = editor::ReadMaterialInstanceParent(Packages(), Open(asset));
        return parent ? parent.Value() : AssetId{};
    }

    // 스칼라 하나와 속성 하나를 덮는다(저장하지 않는다).
    bool Override(AssetId asset) noexcept {
        return With<MaterialInstance>(asset, [&](MaterialInstance& value) noexcept {
            material::ScalarParameterOverride item(Packages().Registry().ObjectAllocator());
            item.key.ownerAssetId = rock;
            item.key.parameterId = MossParameter;
            item.value = MossValue;
            value.traitOverrides.blendMode = BlendMode::Masked;
            return value.scalarOverrides.TryPushBack(Move(item)).IsOk();
        });
    }

    // 덮은 스칼라가 Override의 것인가다.
    bool HasParameter(AssetId asset) noexcept {
        return With<MaterialInstance>(asset, [&](MaterialInstance& value) noexcept {
            return value.scalarOverrides.Size() == 1 &&
                   value.scalarOverrides[0].key.ownerAssetId == rock &&
                   value.scalarOverrides[0].key.parameterId == MossParameter &&
                   value.scalarOverrides[0].value == MossValue;
        });
    }

    bool HasTrait(AssetId asset) noexcept {
        return With<MaterialInstance>(asset, [](MaterialInstance& value) noexcept {
            return value.traitOverrides.blendMode.HasValue();
        });
    }

    AssetEnv env;
    Sources sources;
    SessionScene scene;
    Array<AssetTypeHookRegistration> registrations;
    AssetOperationReport report;
    AssetId rock{};
    bool ok = false;
};

} // namespace material_instance_asset_test

#endif // ROCKS_WITH_EDITOR_DATA
