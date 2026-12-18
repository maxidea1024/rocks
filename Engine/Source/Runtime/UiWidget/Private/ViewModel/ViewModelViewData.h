#pragma once

#include "../Core/WidgetPropertyAccess.h"
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <UiWidget/ViewModel/ViewModelBinding.h>
#include <UiWidget/ViewModel/ViewModelBindingMode.h>
#include <UiWidget/ViewModel/ViewModelExecution.h>
#include <UiWidget/ViewModel/ViewModelCreation.h>
#include <UiWidget/ViewModel/ViewModelSourceKind.h>

namespace rocks::ui {

// Compile한 ViewModel 정의 하나다(53.5.1절 2·10항). Manual·Context는 optional이 늘 참이다.
// resolver는 해석기 클래스 TypeId다(Resolver가 아니면 0).
struct CompiledViewModelDefinition {
    explicit CompiledViewModelDefinition(Allocator& allocator) noexcept
        : name(allocator), collectionName(allocator), path(allocator) {
    }

    Guid id;
    String name;
    TypeId type;
    ViewModelCreation creation = ViewModelCreation::Manual;
    bool optional = false;
    bool settable = false;
    String collectionName;
    Array<Guid> path;
    TypeId resolver{};
};

// Compile한 결합 하나다. source는 kind가 Definition이면 정의 번호, Widget이면 노드 칸 번호다(Self는
// 쓰지 않는다). target은 노드 칸 번호다. forward는 대상 setter(OneWayToSource는 비어 있다),
// reverse는 위젯 소스의 TwoWay·OneWayToSource 역방향 setter다(모델 소스는 reverse 없이 경로 쓰기 —
// 40.3절).
struct CompiledViewModelBinding {
    Guid id;
    ViewModelSourceKind kind = ViewModelSourceKind::Definition;
    usize source = 0;
    // 소스에서 끝 객체까지의 객체 참조 단계다(앞 sourcePathLength칸 — 53.5.3절 6항).
    Guid sourcePath[MaxViewModelSourcePath] = {};
    usize sourcePathLength = 0;
    Guid sourceField;
    usize target = 0;
    Guid targetField;
    ViewModelBindingMode mode = ViewModelBindingMode::OneWay;
    // 푼 실행 시점이다(Auto는 Compile이 Immediate·Delayed로 바꾼다).
    ViewModelExecution execution = ViewModelExecution::Immediate;
    bool enabled = true;
    WidgetPropertyAccess forward{};
    bool hasReverse = false;
    WidgetPropertyAccess reverse{};
};

// ViewModel 확장 자료를 Compile한 값이다(UE UMVVMViewClass). 인스턴스(WidgetViewModels)와 템플릿이
// 함께 가진다. nodes는 노드 칸 번호 → 템플릿 노드 번호다(결합이 쓰는 위젯만).
struct ViewModelViewData {
    explicit ViewModelViewData(Allocator& allocator) noexcept
        : definitions(allocator), bindings(allocator), nodes(allocator) {
    }

    Array<CompiledViewModelDefinition> definitions;
    Array<CompiledViewModelBinding> bindings;
    Array<usize> nodes;
};

} // namespace rocks::ui
