#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 함수 인스턴스의 부모 사슬이다(Docs/Design/MaterialSystem 12.9절 MS6c 1항).
struct MaterialFunctionChain {
    // 함수 인스턴스 사슬의 상한이다(순환 방어 — 정상 사슬은 몇 단계다).
    static constexpr usize MaxInstances = 64;

    Span<const ObjectHandle> Instances() const noexcept {
        return Span<const ObjectHandle>(instances, count);
    }

    // 시작한 인스턴스부터 부모 순이다. 함수에서 시작했으면 빈다.
    ObjectHandle instances[MaxInstances];
    usize count = 0;
    // 사슬 끝의 함수다. 끊긴 사슬이면 null이다.
    ObjectHandle function;
};

// function(MaterialFunctionBase)의 부모 사슬을 out에 채운다. 부모마다 context.opener가 정한 판을
// 따른다(FollowMaterialAsset). 끝이 함수 인스턴스가 아니기만 하면 그것을 function으로 준다 —
// MaterialFunction인지는 쓰는 쪽이 본다.
//
// 사용 예:
//   MaterialFunctionChain chain;
//   if (auto read = ReadMaterialFunctionChain(context, instance, chain); !read) { return read; }
//   if (chain.function.IsNull()) { /* 부모가 없다 */ }
//
// 스레드: Registry 소유 스레드 전용이다. 오류: 사슬이 돌거나 MaxInstances를 넘으면 CorruptData,
// Registry 조회 오류, opener의 오류.
ROCKS_MATERIALCOOK_API Result<void>
ReadMaterialFunctionChain(const MaterialCookGatherContext& context, ObjectHandle function,
                          MaterialFunctionChain& out) noexcept;

} // namespace rocks
