#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <MaterialCompiler/MaterialInnerSite.h>

namespace rocks::material {

// 함수·MaterialSample·레이어를 펼쳐 만든 사본 노드가 원본 그래프의 어디인가다. IR 값의 원인
// 위치(IrSite)와 원문 줄 표(MaterialSourceLocation)는 사본의 id를 쓰는데, 그 id는 어느 그래프에도
// 없다. 이 표로 화면에 보일 노드를 찾는다.
struct MaterialExpandedSite {
    explicit MaterialExpandedSite(Allocator& allocator) noexcept : path(allocator) {
    }

    // 사본의 id다.
    Guid site;
    // 머티리얼 그래프에서 그것을 부른 가장 바깥 노드다.
    Guid node;
    // 그 노드가 부른 함수 안의 자리다. 레이어 합성처럼 번역기가 만든 노드면 비었다.
    MaterialInnerSite inner;
    // 번역 진단과 같은 접두다. "(Function F|G) (Node CustomHlsl) "처럼 빈칸으로 끝난다. 레이어 합성
    // 호출이면 비었다.
    String path;
};

} // namespace rocks::material
