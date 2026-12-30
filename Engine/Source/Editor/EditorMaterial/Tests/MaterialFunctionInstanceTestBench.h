#pragma once

#include "../Private/Functions/MaterialFunctionCreate.h"
#include "MaterialInstanceTestBench.h"

#include <Base/Compiler.h>
#include <Core/Optional.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <MaterialSchema/MaterialGraphTypes.h>

// 머티리얼 함수 인스턴스 편집의 시험대다: 스칼라 하나가 출력인 함수 둘과 부모·자식 인스턴스.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

inline constexpr uint64 BaseFunctionId = 4710;
// Gloss의 이름만 같은(대소문자가 다른) 파라미터를 가진 함수다.
inline constexpr uint64 NextFunctionId = 4711;
inline constexpr uint64 ParentFunctionInstanceId = 4712;
inline constexpr uint64 ChildFunctionInstanceId = 4713;

// 함수 Gloss ← 부모 인스턴스(Gloss = ParentGloss) ← 자식 인스턴스다.
struct FunctionInstanceBench : MaterialInstanceBench {
    FunctionInstanceBench() noexcept {
        ok = ok && MakeFunctions();
    }

    bool MakeFunctions() noexcept {
        return MakeAsset<MaterialFunction>("MF_Base", BaseFunctionId) &&
               MakeAsset<MaterialFunction>("MF_Next", NextFunctionId) &&
               MakeAsset<MaterialFunctionInstance>("MFI_Parent", ParentFunctionInstanceId) &&
               MakeAsset<MaterialFunctionInstance>("MFI_Child", ChildFunctionInstanceId) &&
               FillFunction(BaseFunctionId, "Gloss", GlossParameter, BaseGloss) &&
               FillFunction(NextFunctionId, "gloss", NextGlossParameter, NextGloss) &&
               SetFunctionParent(ParentFunctionInstanceId, BaseFunctionId) &&
               SetFunctionParent(ChildFunctionInstanceId, ParentFunctionInstanceId) &&
               OverrideFunctionScalar(ParentFunctionInstanceId, BaseFunctionId, GlossParameter,
                                      ParentGloss);
    }

    // 함수를 스칼라 파라미터 하나가 출력인 그래프로 채운다.
    bool FillFunction(uint64 id, StringView name, Guid parameter, float value) noexcept {
        const Name result = Intern("Result");
        const Name input = Intern("A");
        const Name output = Intern(material::MaterialFunctionOutputNodeTypeName);
        return WithBorrow<MaterialFunction>(
            set->Registry(), RepresentativeOf(*set, id), [&](MaterialFunction& function) noexcept {
                if (!editor::FillNewMaterialFunctionGraph(catalog,
                                                          material::MaterialFunctionUsage::General,
                                                          function.graph, function.layout) ||
                    !AddScalar(function, name, parameter, value)) {
                    return false;
                }

                Graph& graph = function.graph.graphs[0];
                GraphEdge edge;
                edge.fromNode = parameter;
                edge.fromPin = result;
                edge.toPin = input;
                for (const GraphNode& node : graph.nodes) {
                    if (node.type == output) {
                        edge.toNode = node.id;
                    }
                }

                return !(edge.toNode == Guid{}) && graph.edges.TryPushBack(edge).IsOk();
            });
    }

    // 함수 둘을 레이어로 바꾼다. 인스턴스의 창은 레이어와 혼합에서만 부모 줄을 보인다.
    bool MakeLayers() noexcept {
        const auto change = [&](uint64 id) noexcept {
            return WithBorrow<MaterialFunction>(
                set->Registry(), RepresentativeOf(*set, id), [](MaterialFunction& value) noexcept {
                    value.usage = material::MaterialFunctionUsage::Layer;
                    return true;
                });
        };
        return change(BaseFunctionId) && change(NextFunctionId);
    }

    template <class Body>
    bool WithFunction(uint64 instance, Body&& body) noexcept {
        return WithBorrow<MaterialFunctionInstance>(
            set->Registry(), RepresentativeOf(*set, instance), static_cast<Body&&>(body));
    }

    // parent가 0이면 부모를 비운다.
    bool SetFunctionParent(uint64 instance, uint64 parent) noexcept {
        return WithFunction(instance, [&](MaterialFunctionInstance& value) noexcept {
            return set->Registry()
                .SetReference(set->Access(), RepresentativeOf(*set, instance), value.parent,
                              parent == 0 ? ObjectHandle{} : RepresentativeOf(*set, parent))
                .IsOk();
        });
    }

    // 기록 없이 override를 넣는다.
    bool OverrideFunctionScalar(uint64 instance, uint64 owner, Guid parameter,
                                float number) noexcept {
        return WithFunction(instance, [&](MaterialFunctionInstance& value) noexcept {
            material::ScalarParameterOverride item(set->Registry().ObjectAllocator());
            item.key.ownerAssetId = FixedId(owner);
            item.key.parameterId = parameter;
            item.value = number;
            return value.scalarOverrides.TryPushBack(Move(item)).IsOk();
        });
    }

    // instance가 스스로 덮은 스칼라다. 덮지 않았으면 비어 있다.
    Optional<float> StoredInFunction(Guid parameter,
                                     uint64 instance = ChildFunctionInstanceId) noexcept {
        Optional<float> found;
        CHECK(WithFunction(instance, [&](MaterialFunctionInstance& value) noexcept {
            for (const material::ScalarParameterOverride& item : value.scalarOverrides) {
                if (item.key.parameterId == parameter) {
                    found = item.value;
                }
            }

            return true;
        }));
        return found;
    }

    // instance의 부모가 parent인가다(0이면 부모가 없는가다).
    bool HasFunctionParent(uint64 instance, uint64 parent) noexcept {
        const ObjectHandle expected = parent == 0 ? ObjectHandle{} : RepresentativeOf(*set, parent);
        return WithFunction(instance, [&](MaterialFunctionInstance& value) noexcept {
            return value.parent.Handle() == expected;
        });
    }
};

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
