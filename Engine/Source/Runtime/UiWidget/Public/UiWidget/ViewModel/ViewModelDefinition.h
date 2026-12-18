#pragma once

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <UiWidget/ViewModel/ViewModelCreation.h>
#include <UiWidget/ViewModel/ViewModelResolver.h>

namespace rocks::ui {

// WidgetAsset이 쓰는 ViewModel 하나의 정의다(53.5.1절 2항 — UE FMVVMBlueprintViewModelContext).
// id는 에셋 파생 사슬 안에서 유일하고 결합이 소스로 가리킨다. name은 코드가 수동 설정·조회에
// 쓰는 이름이다(사슬 안 유일 — ASCII 대소문자를 구분한다). type은 소스 객체 클래스의 타입
// id다(어떤 리플렉션 클래스든 된다 — ClassRef<Object>는 메타가 거부한다).
//
// settable은 Manual이 아닌 정의도 코드가 SetViewModel로 바꿀 수 있게 한다(UE
// bCreateSetterFunction). Manual은 늘 설정할 수 있고 늘 선택(optional)이다 — 소스가 비어 있어도
// 경고하지 않는다(UE MVVMViewBlueprintCompiler.cpp 2781–2785행).
//
// 생성 방식 자료(53.5.1절 10항): GlobalCollection은 collectionName(모음 안 이름), PropertyPath는
// path(UserWidget에서 시작하는 필드 id 사슬 — 끝이 아닌 단계는 객체 참조), Resolver는
// resolver(해석기 클래스 — 인스턴스마다 객체 하나)를 쓴다. 다른 생성 방식에서는 무시한다.
//
// 사용 예:
//   ViewModelDefinition health(allocator);
//   health.id = healthId;
//   (void)health.name.TryAssign("Health");
//   health.type = GeneratedType<HealthModel>::Id();
//   health.creation = ViewModelCreation::CreateInstance;
ROCKS_STRUCT()
struct ViewModelDefinition {
    ROCKS_GENERATED_BODY()

    explicit ViewModelDefinition(Allocator& allocator) noexcept
        : name(allocator), collectionName(allocator), path(allocator) {
    }

    ROCKS_PROPERTY() Guid id {};
    ROCKS_PROPERTY() String name;
    ROCKS_PROPERTY() Guid type {};
    ROCKS_PROPERTY() ViewModelCreation creation = ViewModelCreation::Manual;
    ROCKS_PROPERTY() bool optional = false;
    ROCKS_PROPERTY() bool settable = false;
    ROCKS_PROPERTY() String collectionName;
    ROCKS_PROPERTY() Array<Guid> path;
    ROCKS_PROPERTY() ClassRef<ViewModelResolver> resolver;
    // GlobalCollection 정의가 모음 바뀜을 따라 소스를 다시 찾는가다(UE
    // bGlobalViewModelCollectionUpdate — 기본 거짓, 53.5.4절 2항). 다른 생성 방식에서는 무시한다.
    ROCKS_PROPERTY() bool followCollection = false;
};

} // namespace rocks::ui
