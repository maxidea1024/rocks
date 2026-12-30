#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::material {

class MaterialLoweringContext;

// 노드 하나를 IR로 내리는 함수다. 입력 값을 요청하고 출력 핀마다 값을 낸다.
//
// 오류: 그래프의 잘못은 context.Error로 진단하고 성공을 돌려준다(출력을 내지 않으면 받는 쪽은
// NoIrValue를 본다). 실패로 돌려주는 것은 할당 실패 같은 시스템 오류뿐이고, 번역 전체가 멈춘다.
// 스레드: 여러 번역이 같은 함수를 함께 부른다. 정적 상태를 두지 않는다.
using MaterialLoweringFn = Result<void> (*)(MaterialLoweringContext& context) noexcept;

// 노드 종류 하나의 lowering이다.
struct MaterialLoweringEntry {
    // MaterialNodeDefinition::type과 같은 이름이다(ASCII 대소문자를 구분하지 않는다).
    StringView type;
    MaterialLoweringFn fn = nullptr;
    // 참이면 입력을 미리 번역하지 않고 함수가 요청할 때 번역한다. 번역 때 고르는 노드(스위치, 쓰는
    // layer만 섞는 노드)가 쓴다. 요청하지 않은 입력은 진단도, 텍스처 slot 수에 세는 일도 없다.
    // eagerInputs의 핀만 예외로 미리 번역하고, 동적 핀은 모두 늦은 입력이다.
    bool lazyInputs = false;
    // lazyInputs가 참일 때만 쓰는 정적 입력 핀 키다(늘 읽는 입력).
    Span<const StringView> eagerInputs = {};
};

} // namespace rocks::material
