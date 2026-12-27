#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/FindReplace/NameFinder.h"
#include "MorphTargetTestSupport.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <AnimationTools/AnimationTypeHooks.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Material/MaterialAssetHooks.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/VectorParameterProperties.generated.h>
#include <MeshTools/MeshTypeHooks.h>
#include <ObjectSerialization/StructRecord.h>

// Find/Replace의 시험이 함께 쓰는 재료다(Docs/Design/MeshEditor 17.12절).
namespace name_find_test {

using namespace morph_target_test;
using editor::NameFinder;
using editor::NameFindResult;
using editor::NameFindSettings;

constexpr uint64 WaveId = 7441;
constexpr uint64 InstanceId = 7442;

// MorphScene에 이름을 더 넣고 저장 태그의 hook을 건 장면이다. 모두 열려 있다.
// - BodySkeleton: 커브 정보 "Smile"
// - Body: 커브 정보 "Smile_L", morph "Blink"·"Smile"·"Frown", 슬롯 0의 머티리얼 MI_Red
// - MI_Red: 부모 M_Red, M_Red: 스칼라 파라미터 "SmileGlow"
// - Wave(클립): 커브 "Smile"·"Walk", 이벤트 "Step", 동기 마커 "Foot_L"
struct NameScene {
    NameScene() noexcept : tokens(morphs.assets.scene.allocator) {
        Scene& scene = morphs.assets.scene;
        if (!morphs.ready || !RegisterMeshTypeHooks(nullptr, scene.assets.hooks, tokens) ||
            !RegisterAnimationTypeHooks(nullptr, scene.assets.hooks, tokens) ||
            !RegisterMaterialAssetHooks(scene.assets.hooks, tokens) ||
            !scene.Create("/Game/Wave", ObjectTypeIdOf<AnimationClip>(), WaveId) ||
            !scene.Create("/Game/MI_Red", ObjectTypeIdOf<MaterialInstance>(), InstanceId)) {
            return;
        }

        EditorPackageSet& packages = Packages();
        wave = RepresentativeOf(packages, WaveId);
        instance = RepresentativeOf(packages, InstanceId);
        ready = FillMeshAssets() && FillClip() && FillMaterials();
    }

    Scene& Base() noexcept {
        return morphs.assets.scene;
    }

    EditorPackageSet& Packages() noexcept {
        return Base().assets.session.Packages();
    }

    template <class T, class U>
    bool Link(ObjectHandle owner, ObjectRef<T>& field, U target) noexcept {
        return Base().Registry().SetReference(Base().Access(), owner, field, target).IsOk();
    }

    // 메시의 첫 슬롯에 머티리얼을 건다(슬롯이 없으면 하나 더한다). 슬롯은 구조체 배열의 원소라
    // 원소용 함수로 쓴다.
    bool LinkFirstSlot(ObjectHandle owner, SkeletalMesh& mesh, ObjectHandle material) noexcept {
        if (mesh.materialSlots.IsEmpty() &&
            !Base().Registry().AddElement(Base().Access(), owner, mesh.materialSlots)) {
            return false;
        }

        return Base()
            .Registry()
            .SetElementReference(Base().Access(), owner, mesh.materialSlots, 0,
                                 mesh.materialSlots[0].material, material)
            .IsOk();
    }

    bool AddCurveInfo(Array<SkeletonCurveInfo>& curves, StringView name) noexcept {
        SkeletonCurveInfo curve(curves.GetAllocator());
        curve.name = Base().Intern(name);
        return curves.TryPushBack(Move(curve)).IsOk();
    }

    bool FillMeshAssets() noexcept {
        SkeletonScene& assets = morphs.assets;
        return assets.Change<Skeleton>(assets.skeleton, [this](Skeleton& value) noexcept {
            return AddCurveInfo(value.curves, "Smile");
        }) && assets.Change<SkeletalMesh>(Base().body, [this](SkeletalMesh& mesh) noexcept {
            return AddCurveInfo(mesh.curves, "Smile_L") &&
                   LinkFirstSlot(Base().body, mesh, instance);
        });
    }

    bool FillClip() noexcept {
        return morphs.assets.Change<AnimationClip>(wave, [this](AnimationClip& clip) noexcept {
            for (const StringView text : {StringView("Smile"), StringView("Walk")}) {
                ClipCurve curve(Base().Registry().ObjectAllocator());
                curve.name = Base().Intern(text);
                if (!clip.source.curves.TryPushBack(Move(curve))) {
                    return false;
                }
            }

            ClipEvent event;
            event.name = Base().Intern("Step");
            ClipSyncMarker marker;
            marker.name = Base().Intern("Foot_L");
            return clip.events.TryPushBack(Move(event)).IsOk() &&
                   clip.syncMarkers.TryPushBack(marker).IsOk() &&
                   Link(wave, clip.skeleton, morphs.assets.skeleton);
        });
    }

    bool FillMaterials() noexcept {
        return morphs.assets.Change<Material>(Base().red,
                                              [this](Material& value) noexcept {
                                                  value.graph.domain = Base().Intern("Material");
                                                  return AddScalarParameter(value.graph,
                                                                            "SmileGlow");
                                              }) &&
               morphs.assets.Change<MaterialInstance>(
                   instance, [this](MaterialInstance& value) noexcept {
                       return Link(instance, value.parent, Base().red);
                   });
    }

    bool AddScalarParameter(nodegraph::GraphDocument& document, StringView name) noexcept {
        material::ScalarParameterProperties properties;
        properties.parameterName = Base().Intern(name);
        return AddParameter(document, "Material.ScalarParameter", properties);
    }

    bool AddVectorParameter(nodegraph::GraphDocument& document, StringView name) noexcept {
        material::VectorParameterProperties properties(Base().allocator);
        properties.parameterName = Base().Intern(name);
        return AddParameter(document, "Material.VectorParameter", properties);
    }

    template <class Properties>
    bool AddParameter(nodegraph::GraphDocument& document, StringView type,
                      const Properties& properties) noexcept {
        ObjectRegistry& registry = Base().Registry();
        auto lease =
            Base().env.types.AcquireValueType(GeneratedType<Properties>::Id(), TypeKind::Struct);
        if (!lease) {
            return false;
        }

        auto saved = SaveStructRecord(Base().allocator, registry, Base().Access(), lease.Value(),
                                      &properties);
        if (!saved) {
            return false;
        }

        if (document.graphs.IsEmpty()) {
            nodegraph::Graph main(registry.ObjectAllocator());
            main.id = Guid{0x10, 1};
            document.mainGraph = main.id;
            if (!document.graphs.TryPushBack(Move(main))) {
                return false;
            }
        }

        nodegraph::GraphNode node(registry.ObjectAllocator());
        node.id = Guid{0x20, document.graphs[0].nodes.Size() + 1};
        node.type = Base().Intern(type);
        node.typeSchemaVersion = 1;
        return node.properties.bytes.TryAppend(saved.Value().View()).IsOk() &&
               document.graphs[0].nodes.TryPushBack(Move(node)).IsOk();
    }

    bool Save(uint64 id) noexcept {
        auto scope = Base().assets.session.BeginWrite();
        return Packages().MarkDirty(FixedId(id)).IsOk() && scope &&
               Packages().Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{}).IsOk();
    }

    // 이름을 가진 에셋을 모두 저장하고, 가리키는 쪽부터 닫는다.
    bool SaveAndClose() noexcept {
        for (const uint64 id : {BodySkeletonId, RedId, InstanceId, BodyId, WaveId}) {
            if (!Save(id)) {
                return false;
            }
        }

        for (const uint64 id : {WaveId, BodyId, InstanceId, RedId, BodySkeletonId}) {
            if (!Packages().Close(FixedId(id))) {
                return false;
            }
        }

        return true;
    }

    MorphScene morphs;
    // hook 테이블(장면)보다 먼저 사라진다.
    Array<AssetTypeHookRegistration> tokens;
    ObjectHandle wave;
    ObjectHandle instance;
    bool ready = false;
};

// 찾은 것을 "Body: Smile_L | Blink | SmileGlow; Wave: Smile"처럼 잇는다. 뒤의 둘은 morph와
// 파라미터이고, 뒤에서부터 비면 줄인다.
inline bool ShowResults(const editor::NameTextTable& texts, Span<const NameFindResult> results,
                        StringView expected) noexcept {
    SystemAllocator allocator;
    StringBuilder text(allocator);
    const auto append = [&texts, &text](Span<const editor::NameTextId> list) noexcept {
        for (usize index = 0; index < list.Size(); ++index) {
            if ((index != 0 && !text.TryAppend(",")) || !text.TryAppend(texts.At(list[index]))) {
                return false;
            }
        }

        return true;
    };
    for (usize index = 0; index < results.Size(); ++index) {
        const NameFindResult& result = results[index];
        if ((index != 0 && !text.TryAppend("; ")) || !text.TryAppend(result.Name()) ||
            !text.TryAppend(": ") || !append(result.names.View())) {
            return false;
        }

        const bool parameters = !result.parameters.IsEmpty();
        if ((parameters || !result.morphs.IsEmpty()) &&
            (!text.TryAppend(" | ") || !append(result.morphs.View()))) {
            return false;
        }

        if (parameters && (!text.TryAppend(" | ") || !append(result.parameters.View()))) {
            return false;
        }
    }

    return text.View() == expected;
}

} // namespace name_find_test

#endif
