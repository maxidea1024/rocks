#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialCollectionEntry.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 컬렉션 base 사슬의 최대 단계 수다(순환 방어 — 정상 사슬은 몇 단계다).
inline constexpr usize MaxParameterCollectionChain = 64;

// 펼친 파라미터 컬렉션이다(FlattenParameterCollection).
struct FlattenedParameterCollection {
    explicit FlattenedParameterCollection(Allocator& allocator) noexcept
        : entries(allocator), names(allocator), levels(allocator), vectors(allocator) {
    }

    // 파라미터마다의 자리다(가장 깊은 base부터 — 한 컬렉션 안에서는 scalar 다음 vector).
    Array<material::MaterialCollectionEntry> entries;
    // entries와 순서가 같은 파라미터 이름이다(컬렉션을 가진 Registry의 이름 pool). 같은 이름이
    // 둘이면 levels가 큰 쪽이 이름으로 찾는 값이다(UE GetScalarParameterByName — 자기 것 먼저).
    Array<Name> names;
    // entries와 순서가 같은 상속 단계다. 가장 깊은 base가 0이고 펼친 컬렉션 자신이 가장 크다.
    Array<uint32> levels;
    // layout 순서의 기본값이다(크기 = UE GetTotalVectorStorage). 쓰지 않는 scalar 칸은 0이다.
    Array<Vec4> vectors;
};

// 파라미터 컬렉션 에셋의 base 상속을 펼쳐 layout과 기본값을 만든다(Docs/Design/MaterialSystem
// 9.7절, Docs/Design/Ignis 결정 IGD54). 가장 깊은 base부터 [scalar 넷씩 묶은 float4][vector
// float4]를 쌓고 자기 것이 맨 끝이다(UE GetParameterIndex·GetTotalVectorStorage —
// ParameterCollection.cpp:681–732). 값은 자기 기본값이고, 상속한 컬렉션의 base override가 있으면
// collection에 가장 가까운 것이 이긴다(UE GetParameterData — :836–). 머티리얼 쿠킹의 layout, 조명
// 굽기의 값, 런타임 컬렉션 버퍼가 이 함수 하나를 쓴다(같은 배치를 두 곳에서 계산하지 않는다).
//
// 사용 예:
//   FlattenedParameterCollection flat(allocator);
//   if (auto done = FlattenParameterCollection(registry, access, collection, flat); !done) { ... }
//   const Vec4 fog = flat.vectors[flat.entries[0].vector];
//
// 오류: collection이 null이면 InvalidArgument, ParameterCollection이 아니면 TypeMismatch, base
// 사슬이 순환하거나 MaxParameterCollectionChain을 넘으면 CorruptData, 객체를 열지 못함(Resolve의
// 오류), 할당 실패. 실패하면 out 내용은 정해지지 않는다. 스레드: Registry 소유 스레드 전용이다.
ROCKS_MATERIAL_API Result<void>
FlattenParameterCollection(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle collection, FlattenedParameterCollection& out) noexcept;

} // namespace rocks
