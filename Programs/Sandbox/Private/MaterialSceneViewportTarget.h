#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>

// 장면 Z(view 출력 대상 — Docs/Design/Renderer 41.6a절 RS14a)다. 장면 X의 상자를 view 아홉으로
// 그린다: 기준 셋(대상 없음 — 전체 256², 왼쪽 반, 오른쪽 반), 대상 A에 전체, 대상 B에 왼쪽·오른쪽
// 반, 대상 C에 가운데 128²(지우기 색 빨강), 대상 D와 E에 전체. D의 view에는 D 자신을 읽는 디버그
// sprite가, E의 view에는 A를 읽는 디버그 sprite가 있다. 대상은 RGBA8 sRGB 렌더 타깃(UI 렌더 타깃과
// 같은 형식)이다.
namespace sandbox {

// 장면 크기의 반(분할 view 폭·가운데 view 한 변)과 가운데 view 왼쪽 위다.
inline constexpr rocks::int32 ViewportTargetHalf = 128;
inline constexpr rocks::int32 ViewportTargetCenterMin = 64;

// run readback이다(모두 RGBA8 sRGB, 빈틈 없는 행): 기준 전체·왼쪽 반(128×256)·오른쪽 반(256² 표시
// 텍스처의 오른쪽 반), 대상 A–E(256²).
struct ViewportTargetReadback {
    explicit ViewportTargetReadback(rocks::Allocator& allocator) noexcept
        : referenceFull(allocator), referenceLeft(allocator), referenceRight(allocator),
          targetA(allocator), targetB(allocator), targetC(allocator), targetD(allocator),
          targetE(allocator) {
    }

    bool present = false;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> referenceFull;
    rocks::Array<rocks::uint8> referenceLeft;
    rocks::Array<rocks::uint8> referenceRight;
    rocks::Array<rocks::uint8> targetA;
    rocks::Array<rocks::uint8> targetB;
    rocks::Array<rocks::uint8> targetC;
    rocks::Array<rocks::uint8> targetD;
    rocks::Array<rocks::uint8> targetE;
};

using ViewportTargetCheck = void (*)(bool, const char*) noexcept;

// (a) 대상 A = 기준 전체(byte). (b) 대상 B 왼쪽 반 = 기준 왼쪽, 오른쪽 반 = 기준 오른쪽(한 번만
// 지움 — 오른쪽 view가 왼쪽을 지우지 않는다). (c) 대상 C는 가운데 사각형 밖이 지우기 색 빨강이고
// 안에는 빨강 픽셀이 없다. (d) 대상 D = 기준 전체: 자기 대상을 읽는 sprite는 그리지 않고 view는
// 그대로 그린다. (e) 디버그 그리기가 있는 빌드에서 대상 E는 기준과 다르다: 다른 대상을 읽는
// sprite는 그린다.
void CheckViewportTargetScene(const ViewportTargetReadback& run,
                              ViewportTargetCheck check) noexcept;

} // namespace sandbox
