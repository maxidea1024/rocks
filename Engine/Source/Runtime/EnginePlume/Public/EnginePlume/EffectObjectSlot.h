#pragma once

#include <Core/Text/Name.h>
#include <EnginePlume/EffectObjectLoad.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 효과 컴포넌트 객체 override 한 자리의 로드 기록이다(Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.4절 PU7d3b 구현 세부 — slot 맞추기). k번째 객체 override가
// ComponentAssetLoader slot ComponentPlumeUserObjectSlotFirst + k에서 무엇을 열었는지 남겨, 다시
// 맞출 때 이름·에셋·하위 경로·기대 타입·거절 여부가 같은 자리는 다시 열지 않는다. 컴포넌트 안에서만
// 쓰고 반사하지 않는다.
struct EffectObjectSlot {
    EffectObjectLoad state = EffectObjectLoad::Idle;
    // 맞출 때의 override 이름(World name pool 토큰 — 대소문자 무시 비교)이다.
    Name name{};
    AssetId asset{};
    // 참조에 하위 객체 경로가 있는가다(열지 않고 실패).
    bool subObject = false;
    // 로더 기대 타입을 정한 Plume 타입이다(선언을 알면 선언 타입, 모르면 남긴 타입).
    PlumeTypeId type{};
    // 선언을 아는데 이름이 없거나 선언과 맞지 않는 override인가다(열지 않고 실패 — 활성이 Warning).
    bool rejected = false;
    // 준비된 에셋 handle이다(준비 상태에서만 뜻이 있다 — 빈 handle은 객체 없음).
    ObjectHandle handle{};
};

// 같은 자리인가다(로드 상태와 handle은 보지 않는다).
inline bool SameEffectObjectSlot(const EffectObjectSlot& left,
                                 const EffectObjectSlot& right) noexcept {
    return left.name == right.name && left.asset == right.asset &&
           left.subObject == right.subObject && left.type == right.type &&
           left.rejected == right.rejected;
}

} // namespace rocks
