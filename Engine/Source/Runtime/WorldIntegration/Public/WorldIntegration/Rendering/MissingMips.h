#pragma once

#include <Base/Types.h>

namespace rocks {

// 머티리얼이 읽는 텍스처의 큰 mip을 끝내 읽지 못했을 때 어떻게 하는가다
// (RenderSceneConnection::RequireLatestMaterial). Ignore가 아니면 올라오는 중인 mip을 기다린다.
enum class MissingMips : uint8 {
    // 실패로 본다. 결과를 오래 저장하는 쪽이 쓴다(지형 grass map). 뭉갠 값을 저장하면 안 된다.
    Fail,
    // 지금 있는 mip으로 그린다. 화면의 물체와 같다(머티리얼로 render target 그리기).
    UseResident,
    // 올라오는 중인 mip도 기다리지 않는다. 모든 mip을 요구하지 않고 화면과 같은 답만 얻는 쪽이
    // 쓴다(표면의 물리 재질 — Docs/Design/MaterialSystem 21.7절).
    Ignore
};

} // namespace rocks
