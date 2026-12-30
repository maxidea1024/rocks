#pragma once

#include <Base/Types.h>

namespace rocks {

// 머티리얼이 읽는 텍스처의 큰 mip을 끝내 읽지 못했을 때 어떻게 하는가다
// (RenderSceneConnection::RequireLatestMaterial). 올라오는 중인 mip은 어느 쪽이든 기다린다.
enum class MissingMips : uint8 {
    // 실패로 본다. 결과를 오래 저장하는 쪽이 쓴다(지형 grass map). 뭉갠 값을 저장하면 안 된다.
    Fail,
    // 지금 있는 mip으로 그린다. 화면의 물체와 같다(머티리얼로 render target 그리기).
    UseResident
};

} // namespace rocks
