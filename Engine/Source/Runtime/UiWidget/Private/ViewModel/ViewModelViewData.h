#pragma once

#include "../Core/WidgetPropertyAccess.h"
#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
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
    // GlobalCollection 모음 바뀜을 따른다(53.5.4절 2항).
    bool followCollection = false;
    String collectionName;
    Array<Guid> path;
    TypeId resolver{};
};

// 칸 넷짜리 struct(LinearColor·Vec4) 결합의 읽기·쓰기다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.07-Uh3Design.ko.md 53.7.5절 6항 c). components는 소스 struct의 칸 id(색 r·g·b·a, 여백
// x·y·z·w), write는 대상 위젯의 setter다(null이면 struct 결합이 아니다).
struct CompiledViewModelVector {
    Guid components[4] = {};
    Result<void> (*write)(ObjectRegistry& objects, ObjectHandle target,
                          Vec4 value) noexcept = nullptr;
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
    // 변환 번호다(ViewModelViewData::conversions — 변환이 없으면 IndexNone, 53.5.3절 7항). 변환이
    // 있으면 소스 칸(kind·source·경로·sourceField)은 쓰지 않는다.
    usize conversion = IndexNone;
    // 목록 items 대상 객체 배열 결합이다(53.7.4절 6항 b·c — forward는 비고, 실행은 소스 배열을
    // 읽어 SetListItems를 부른다).
    bool collection = false;
    // 칸 넷짜리 struct 결합이다(write가 null이 아니면 — forward는 비고, 실행이 소스를 읽어 쓴다).
    CompiledViewModelVector vector{};
};

// 목록 노드 하나의 items 결합 원소 클래스다(53.7.4절 6항 b·d). node는 template 노드 번호, types는
// 원소 클래스부터 기반 클래스 사슬(리플렉션 base가 없는 곳까지)이다 — 라이브러리가 엔트리 ViewModel
// 정의 클래스와 대조한다(RUI1021). 빈 사슬은 원소가 Object(ObjectRefArray<Object> — 스키마 원소
// 형식이 빈 값)라는 뜻이다(정보 없음이 아니다 — 구체 클래스 정의와는 맞지 않는다).
struct CompiledViewModelListItems {
    explicit CompiledViewModelListItems(Allocator& allocator) noexcept : types(allocator) {
    }

    usize node = 0;
    Array<TypeId> types;
};

// Compile한 변환 인자 하나다(53.5.3절 7항). constant가 참이면 constantValue(매개변수 형식으로
// 읽은 상수)이고, 아니면 kind·source·경로·field로 읽는다(결합 소스와 같은 뜻).
struct CompiledViewModelConversionArgument {
    explicit CompiledViewModelConversionArgument(Allocator& allocator) noexcept
        : constantValue(allocator) {
    }

    bool constant = false;
    FieldValue constantValue;
    ViewModelSourceKind kind = ViewModelSourceKind::Definition;
    usize source = 0;
    Guid path[MaxViewModelSourcePath] = {};
    usize pathLength = 0;
    Guid field;
};

// Compile한 변환 하나다(53.5.3절 7항). owner는 함수를 찾을 클래스, member는 UserWidget을 대상으로
// 부르는 멤버 함수인지다.
struct CompiledViewModelConversion {
    explicit CompiledViewModelConversion(Allocator& allocator) noexcept : arguments(allocator) {
    }

    TypeId owner;
    Guid function;
    bool member = false;
    Array<CompiledViewModelConversionArgument> arguments;
};

// ViewModel 확장 자료를 Compile한 값이다(UE UMVVMViewClass). 인스턴스(WidgetViewModels)와 템플릿이
// 함께 가진다. nodes는 노드 칸 번호 → 템플릿 노드 번호다(결합이 쓰는 위젯만).
struct ViewModelViewData {
    explicit ViewModelViewData(Allocator& allocator) noexcept
        : definitions(allocator), bindings(allocator), conversions(allocator), nodes(allocator),
          listItems(allocator) {
    }

    Array<CompiledViewModelDefinition> definitions;
    Array<CompiledViewModelBinding> bindings;
    Array<CompiledViewModelConversion> conversions;
    Array<usize> nodes;
    Array<CompiledViewModelListItems> listItems;
};

} // namespace rocks::ui
