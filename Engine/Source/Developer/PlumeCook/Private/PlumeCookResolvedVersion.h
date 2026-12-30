#pragma once

#include <Base/Guid.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 쿠킹 해석기가 푼 스크립트 판 하나다(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md
// 9.9.6절 "주인 찾기"). version은 실제로 고른 판 id(빈 판 요청이면 노출 판)이고 handle은 그
// PlumeScriptVersion 객체다. 해석기의 Borrow가 풀린 뒤에도 포트 객체 사본이 주인을 찾는 데 쓴다.
struct PlumeCookResolvedVersion {
    AssetId script;
    Guid version;
    ObjectHandle handle;
};

} // namespace rocks
