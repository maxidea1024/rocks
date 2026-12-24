#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeParameterBinding.h>

namespace rocks {

// 이름이 비면 쓰는 기본값을 가진 매개변수 binding이다(UE FNiagaraParameterBindingWithValue — Docs/
// Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절, PUD218). value는
// binding.type의 byte 표현이고 인코딩은 PlumeStoredParameter.value와 같다(타입 등록표 크기, 작은
// 끝). 쓰는 자리가 기본 타입을 정한다(UE SetDefaultParameter). 값 읽기는 PlumeReadBindingInt 등이
// 타입을 검사한다.
//
// 사용 예:
//   PlumeParameterBindingWithValue lod(allocator, "int");
//   (void)PlumeSetBindingInt(lod, 2);
//
// 수명: 문자열·값 byte는 allocator에서 빌린다.
ROCKS_STRUCT()
struct ROCKS_PLUME_API PlumeParameterBindingWithValue {
    ROCKS_GENERATED_BODY()

    explicit PlumeParameterBindingWithValue(Allocator& allocator) noexcept
        : binding(allocator), value(allocator) {
    }

    // 빈 이름, typeName 타입의 0 값이다. 값 byte를 잡지 못하면 value가 빈다(PlumeSetBinding*으로
    // 다시 채운다).
    PlumeParameterBindingWithValue(Allocator& allocator, StringView typeName) noexcept;

    ROCKS_PROPERTY() PlumeParameterBinding binding;
    ROCKS_PROPERTY() Array<uint8> value;
};

} // namespace rocks
