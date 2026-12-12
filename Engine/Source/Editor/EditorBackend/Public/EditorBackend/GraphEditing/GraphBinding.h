#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

// 객체 하나의 그래프 필드 주소다(Docs/Design/NodeGraph 8.7절). 객체가 살아 있는 동안 고정이다.
// 쓰거나 읽는 동안 호출자가 그 객체의 Borrow를 쥔다(GraphEditSession이 맡는다).
struct GraphFields {
    nodegraph::GraphDocument* document = nullptr;
    nodegraph::GraphDocumentLayout* layout = nullptr;
};

// object에서 그래프 필드를 꺼낸다. 오류: 객체 조회 오류(StaleHandle·Destroyed·WrongThread 등),
// 타입이 다르면 TypeMismatch.
using GraphFieldsFunction = Result<GraphFields> (*)(ObjectRegistry& registry,
                                                    const ObjectAccessContext& access,
                                                    ObjectHandle object) noexcept;

// 도메인 편집기가 정하는 그래프 결합이다(8.7절 "도메인 결합"). MakeGraphBinding으로 만든다.
//
// 수명: registry·ids는 이 결합으로 연 세션보다 오래 산다.
struct GraphBinding {
    // 그래프 필드를 꺼내는 함수다(native 타입 T — MakeGraphBinding).
    GraphFieldsFunction fields = nullptr;
    // 두 필드의 리플렉션 id다(override 기록 — 19.4절). T가 직접 선언한 필드여야 한다.
    Guid documentField{};
    Guid layoutField{};
    // 문서 도메인의 등록표다. Name pool은 에셋 Registry가 Name을 만드는 pool과 같아야 한다.
    nodegraph::NodeTypeRegistry* registry = nullptr;
    // 노드 id 발급기다. 비우면 세션이 무작위 발급기를 쓴다(시험·결정적 도구는 seed 발급기).
    nodegraph::GraphIdSource* ids = nullptr;

    bool operator==(const GraphBinding&) const noexcept = default;

    // 필드 함수·두 필드 id·등록표가 있는지다.
    bool IsValid() const noexcept {
        return fields != nullptr && documentField != Guid{} && layoutField != Guid{} &&
               registry != nullptr;
    }
};

namespace detail {

// schema가 직접 선언한 name 필드의 id다(없으면 0).
ROCKS_EDITORBACKEND_API Guid FindDeclaredFieldId(const TypeSchema& schema,
                                                 StringView name) noexcept;

template <class T, auto DocumentMember, auto LayoutMember>
Result<GraphFields> ResolveGraphFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle object) noexcept {
    auto borrow = registry.Resolve<T>(access, object);
    if (!borrow) {
        return Result<GraphFields>::Failure(borrow.Error());
    }

    auto value = borrow.Value().Get();
    if (!value) {
        return Result<GraphFields>::Failure(value.Error());
    }

    T& typed = *value.Value();
    return Result<GraphFields>::Success(
        GraphFields{&(typed.*DocumentMember), &(typed.*LayoutMember)});
}

} // namespace detail

// native 객체 타입 T의 그래프 결합을 만든다. documentName·layoutName은 두 필드의 리플렉션 이름이다.
// 이름이 없으면 그 id가 0이라 결합이 유효하지 않다(GraphEditing::Open이 InvalidArgument).
//
// 사용 예(머티리얼 편집기):
//   GraphBinding binding = MakeGraphBinding<Material, &Material::graph, &Material::layout>(
//       materialNodeTypes, "graph", "layout");
//   auto session = graphs.Open(document.Id(), material, binding);
template <class T, auto DocumentMember, auto LayoutMember>
GraphBinding MakeGraphBinding(nodegraph::NodeTypeRegistry& registry, StringView documentName,
                              StringView layoutName,
                              nodegraph::GraphIdSource* ids = nullptr) noexcept {
    const TypeSchema& schema = GeneratedType<T>::Schema();
    GraphBinding binding;
    binding.fields = &detail::ResolveGraphFields<T, DocumentMember, LayoutMember>;
    binding.documentField = detail::FindDeclaredFieldId(schema, documentName);
    binding.layoutField = detail::FindDeclaredFieldId(schema, layoutName);
    binding.registry = &registry;
    binding.ids = ids;
    return binding;
}

} // namespace rocks::editor
