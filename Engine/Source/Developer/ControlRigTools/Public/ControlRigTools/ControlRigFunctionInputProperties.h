#pragma once

#include <ControlRig/ControlRigVariable.h>
#include <ControlRigTools/ControlRigFunctionPin.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// 함수가 시작하는 노드의 속성이다(Docs/Design/ControlRig 16.2절). 함수의 이름과 입력과 지역 변수가
// 여기 있다. 출력은 ControlRigFunctionOutputProperties에 있다.
ROCKS_STRUCT()
struct ControlRigFunctionInputProperties {
    ROCKS_GENERATED_BODY()

    explicit ControlRigFunctionInputProperties(Allocator& allocator) noexcept
        : category(allocator), keywords(allocator), tooltip(allocator), inputs(allocator),
          locals(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Function") Name name;
    // 노드 메뉴에 보이는 것들이다.
    ROCKS_PROPERTY(Edit, Category = "Function") String category;
    ROCKS_PROPERTY(Edit, Category = "Function") String keywords;
    ROCKS_PROPERTY(Edit, Category = "Function") String tooltip;
    // 다른 rig 에셋도 부를 수 있는지다.
    ROCKS_PROPERTY(Edit, Category = "Function") bool isPublic = false;
    // 실행 핀이 없는 함수인지다. 쓰일 때 계산하고 아무것도 바꾸지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Function") bool isPure = false;
    ROCKS_PROPERTY(Edit, Category = "Function") Array<ControlRigFunctionPin> inputs;
    // 부를 때마다 처음 값으로 시작하는 변수다. isPublic은 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Function") Array<ControlRigVariable> locals;
};

} // namespace rocks
