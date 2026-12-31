#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeMaterialStaticBoolParameter.h>
#include <Plume/PlumeMeshMaterialSwap.h>

namespace rocks {

// static bool 머티리얼 교체 하나다(PlumeStaticSwitchCook).
// - Sprite·Ribbon(mesh 거짓): material은 교환 전에는 쿠킹 값(파생 instance), 교환 뒤에는 편집
//   값(원래 머티리얼)을 쥔다.
// - Mesh(mesh 참): pairs는 쿠킹 사본 staticSwitchMaterials에 넣을 {원본, 파생 instance} 쌍이다
//   (Docs/Design/Plume/10-Renderers/10.21-Pu7eRenderConnection.ko.md 10.21.6절 PU7e5b). 교환은
//   원소를 더하고 되돌리기는 모두 뺀다(편집 값은 늘 빈 목록).
// bindings는 두 경우 모두 교환 전에는 쿠킹 값(빈 목록), 교환 뒤에는 편집 값(렌더러의 static bool
// binding)이다. exchanged는 지금 렌더러가 쿠킹 값을 쥐었는가다(되돌리기가 실패한 job만 다시
// 되돌린다).
//
// 수명: PlumeStaticSwitchCook이 가진다. 이동만 된다.
struct PlumeStaticSwitchCookJob {
    explicit PlumeStaticSwitchCookJob(Allocator& allocator) noexcept
        : pairs(allocator), bindings(allocator) {
    }

    ObjectHandle renderer{};
    ObjectHandle material{};
    bool mesh = false;
    Array<PlumeMeshMaterialSwap> pairs;
    Array<PlumeMaterialStaticBoolParameter> bindings;
    bool exchanged = false;
};

} // namespace rocks
