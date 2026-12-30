#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Object/ObjectRegistry.h>
#include <UiWidget/Core/WidgetCompileDiagnostic.h>

namespace rocks::ui {

// 에셋 확장 자료의 Compile이 보는 값이다(53.5.1절 1항). source는 에셋 Registry, allocator는
// 템플릿 자료를 만들 allocator, controller는 사슬 컨트롤러 클래스다. nodes는 트리 위젯 안정 id →
// 노드 번호(WidgetTemplateExtension::CreateInstance의 nodes 순서), nodeTypes는 노드 번호별
// 클래스다. diagnostic이 있으면 실패 때 원인 코드와 대상을 쓴다(WidgetAsset::Compile과 같은 규칙).
struct WidgetExtensionCompileContext {
    ObjectRegistry& source;
    Allocator& allocator;
    TypeId controller;
    const HashMap<Guid, usize>& nodes;
    Span<const TypeId> nodeTypes;
    WidgetCompileDiagnostic* diagnostic = nullptr;
};

} // namespace rocks::ui
