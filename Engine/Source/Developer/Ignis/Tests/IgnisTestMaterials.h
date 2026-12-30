#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Math/Color.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialSchema/Nodes/Constants/Constant3Properties.generated.h>
#include <MaterialSchema/Nodes/Constants/Constant3Properties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/StructRecord.h>

// 굽기 시험 머티리얼이다(Docs/Design/Ignis 14.8.6절·14.9.7절 — 시험 지원, 공개 헤더가 아니다).
// 에디터 패키지 집합에 Material 패키지를 만든다. 그래프는 DefaultLit 표면(SurfaceFromShadingModel)
// → 출력이고, 표면 입력은 부르는 쪽이 노드를 더해 잇는다. Cornell box 벽·블록은 상수 색
// 머티리얼이다 (참조가 없어 참조 동기화가 늘 맞다).
namespace rocks::ignis_test {

// Cornell box 반사율이다(흰·빨강·초록 — 원래 장면의 측정값을 선형 RGB로 줄인 값).
inline constexpr LinearColor CornellWhite{0.73f, 0.73f, 0.73f, 1.0f};
inline constexpr LinearColor CornellRed{0.63f, 0.065f, 0.05f, 1.0f};
inline constexpr LinearColor CornellGreen{0.14f, 0.45f, 0.091f, 1.0f};

// 시험 머티리얼 그래프의 고정 id다. 부르는 쪽 노드는 TestMaterialNode(n)이다.
inline constexpr uint64 TestMaterialGraphHigh = 0x49474e4d47000000ull;
inline constexpr Guid TestMaterialGraphId{TestMaterialGraphHigh, 1};
inline constexpr Guid TestMaterialOutputNode{TestMaterialGraphHigh, 2};
inline constexpr Guid TestMaterialSurfaceNode{TestMaterialGraphHigh, 3};
inline constexpr uint64 TestMaterialNodeBase = 0x100;
inline constexpr uint32 TestMaterialNodeSchemaVersion = 1;

constexpr Guid TestMaterialNode(uint64 number) noexcept {
    return Guid{TestMaterialGraphHigh, TestMaterialNodeBase + number};
}

// 그래프를 채우는 동안의 값이다(Material·MaterialFunction 쓰기 borrow 안).
struct TestMaterialGraph {
    ObjectRegistry& registry;
    ObjectAccessContext access;
    nodegraph::GraphDocument& document;

    // type 노드를 더한다(속성 없음 — 노드 기본값).
    Result<void> Add(Guid id, StringView type) noexcept {
        nodegraph::GraphNode node(registry.ObjectAllocator());
        node.id = id;
        auto name = registry.Names()->TryIntern(type);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        node.type = name.Value();
        node.typeSchemaVersion = TestMaterialNodeSchemaVersion;
        return document.graphs[0].nodes.TryPushBack(Move(node));
    }

    // type 노드를 properties 속성으로 더한다.
    template <typename Properties>
    Result<void> Add(Guid id, StringView type, const Properties& properties) noexcept {
        if (auto added = Add(id, type); !added) {
            return added;
        }

        auto lease =
            registry.Types().AcquireValueType(GeneratedType<Properties>::Id(), TypeKind::Struct);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto saved = SaveStructRecord(registry.ObjectAllocator(), registry, access, lease.Value(),
                                      &properties);
        if (!saved) {
            return Result<void>::Failure(saved.Error());
        }

        Array<nodegraph::GraphNode>& nodes = document.graphs[0].nodes;
        return nodes[nodes.Size() - 1].properties.bytes.TryAppend(saved.Value().View());
    }

    Result<void> Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        auto fromName = registry.Names()->TryIntern(fromPin);
        auto toName = registry.Names()->TryIntern(toPin);
        if (!fromName || !toName) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = fromName.Value();
        edge.toNode = to;
        edge.toPin = toName.Value();
        return document.graphs[0].edges.TryPushBack(edge);
    }

    // from의 Result를 DefaultLit 표면 입력 pin에 잇는다.
    Result<void> ToSurface(Guid from, StringView pin) noexcept {
        return Connect(from, "Result", TestMaterialSurfaceNode, pin);
    }
};

namespace detail {

// 출력 노드와 DefaultLit 표면 노드, 표면 → 출력 간선이다.
inline Result<void> BeginLitGraph(TestMaterialGraph& graph) noexcept {
    nodegraph::GraphDocument& document = graph.document;
    auto domain = graph.registry.Names()->TryIntern("Material");
    if (!domain) {
        return Result<void>::Failure(domain.Error());
    }

    document.domain = domain.Value();
    document.mainGraph = TestMaterialGraphId;
    nodegraph::Graph main(graph.registry.ObjectAllocator());
    main.id = TestMaterialGraphId;
    if (auto pushed = document.graphs.TryPushBack(Move(main)); !pushed) {
        return pushed;
    }

    material::SurfaceFromShadingModelProperties surface;
    surface.shadingModelOverride = material::ShadingModelPreset::DefaultLit;
    if (auto added = graph.Add(TestMaterialOutputNode, "Material.Output"); !added) {
        return added;
    }

    if (auto added =
            graph.Add(TestMaterialSurfaceNode, "Material.SurfaceFromShadingModel", surface);
        !added) {
        return added;
    }

    return graph.Connect(TestMaterialSurfaceNode, "Result", TestMaterialOutputNode, "Surface");
}

} // namespace detail

// id·path의 DefaultLit Material 패키지를 set에 만든다. build(TestMaterialGraph&, Material&)가 표면
// 입력 노드를 더하고 traits를 바꾼다(Result<void>). 오류: 경로·패키지 만들기·그래프 쓰기·build
// 오류.
template <typename Build>
Result<void> MakeTestMaterial(EditorPackageSet& set, AssetId id, StringView path,
                              Build&& build) noexcept {
    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto logical = ParseLogicalPath(registry.ObjectAllocator(), path);
    if (!logical) {
        return Result<void>::Failure(logical.Error());
    }

    auto package = set.Create(logical.Value(), GeneratedType<Material>::Id(), id);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto representative = registry.FindChild(access, package.Value(), "");
    if (!representative) {
        return Result<void>::Failure(representative.Error());
    }

    auto borrowed = registry.ResolveForWrite<Material>(access, representative.Value());
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto material = borrowed.Value().Get();
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    // 새 머티리얼의 기본 사용 대상이다(MaterialSystem 8.4절 — UE bUsedWithStaticMesh 기본값).
    // 레벨의 컴포넌트에만 쓰인 머티리얼은 쿠커가 사용 대상을 유도하지 못한다.
    auto staticMesh = registry.Names()->TryIntern(material::StaticMeshVertexInputName);
    if (!staticMesh) {
        return Result<void>::Failure(staticMesh.Error());
    }

    if (auto added = material::AddVertexInput(material.Value()->usage, staticMesh.Value());
        !added) {
        return added;
    }

    TestMaterialGraph graph{registry, access, material.Value()->graph};
    if (auto begun = detail::BeginLitGraph(graph); !begun) {
        return begun;
    }

    return build(graph, *material.Value());
}

// 상수 색 DefaultLit Material이다(Constant3 → BaseColor).
inline Result<void> MakeConstantLitMaterial(EditorPackageSet& set, AssetId id, StringView path,
                                            const LinearColor& color) noexcept {
    return MakeTestMaterial(set, id, path, [&](TestMaterialGraph& graph, Material&) noexcept {
        material::Constant3Properties constant;
        constant.constant = color;
        const Guid node = TestMaterialNode(0);
        if (auto added = graph.Add(node, "Material.Constant3", constant); !added) {
            return added;
        }

        return graph.ToSurface(node, "BaseColor");
    });
}

// parent 아래 MaterialInstance 패키지를 set에 만든다. edit(ObjectRegistry&, const
// ObjectAccessContext&, ObjectHandle, MaterialInstance&)가 override를 채운다(Result<void>).
template <typename Edit>
Result<void> MakeTestInstance(EditorPackageSet& set, AssetId id, StringView path, AssetId parent,
                              Edit&& edit) noexcept {
    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto logical = ParseLogicalPath(registry.ObjectAllocator(), path);
    auto parentPackage = set.Open(parent);
    if (!logical || !parentPackage) {
        return Result<void>::Failure(!logical ? logical.Error() : parentPackage.Error());
    }

    auto parentObject = registry.FindChild(access, parentPackage.Value(), "");
    auto package = set.Create(logical.Value(), GeneratedType<MaterialInstance>::Id(), id);
    if (!parentObject || !package) {
        return Result<void>::Failure(!parentObject ? parentObject.Error() : package.Error());
    }

    auto instance = registry.FindChild(access, package.Value(), "");
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    auto borrowed = registry.ResolveForWrite<MaterialInstance>(access, instance.Value());
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    if (auto linked = registry.SetReference(access, instance.Value(), value.Value()->parent,
                                            parentObject.Value());
        !linked) {
        return linked;
    }

    return edit(registry, access, instance.Value(), *value.Value());
}

// override 없는 MaterialInstance다.
inline Result<void> MakeTestInstance(EditorPackageSet& set, AssetId id, StringView path,
                                     AssetId parent) noexcept {
    return MakeTestInstance(set, id, path, parent,
                            [](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                               MaterialInstance&) noexcept { return Result<void>::Success(); });
}

} // namespace rocks::ignis_test
