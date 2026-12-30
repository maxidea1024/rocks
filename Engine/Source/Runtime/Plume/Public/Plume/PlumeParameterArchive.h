#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeStoredParameter.h>

namespace rocks {

class PlumeParameterStore;

// 실행 저장소의 매개변수를 자산 저장 형식으로 옮긴다(Docs/Design/Plume/04-AssetModel.ko.md
// 4.11.2절, UE FNiagaraParameterStore의 직렬화). parameters는 저장소 순서이고 objects는 Object·
// DataPort 타입 매개변수의 값(handle)을 그 순서로 담는다. 이름·타입 이름은 names에 intern한다.
//
// 사용 예(편집기가 User 매개변수를 자산에 쓸 때):
//   Array<PlumeStoredParameter> stored(allocator);
//   Array<ObjectHandle> objects(allocator);
//   if (auto saved = SavePlumeParameters(store, names, stored, objects); !saved) { ... }
//   // stored를 PlumeSystem::userParameters에, objects를 userParameterObjects에 쓴다
//
// 오류(매개변수 이름을 담은 Error 로그와 함께, 출력은 비운다): World 공간 객체 값(World handle은
// 저장할 수 없다 — PUD314) InvalidArgument, intern·할당 실패(OutOfMemory 등). 읽기는 늘 Asset
// 공간이다.
ROCKS_PLUME_API Result<void> SavePlumeParameters(const PlumeParameterStore& store, NamePool& names,
                                                 Array<PlumeStoredParameter>& parameters,
                                                 Array<ObjectHandle>& objects) noexcept;

// 자산 저장 형식의 매개변수를 store에 더하고 값을 쓴다. 전부 검사한 뒤 더하므로 실패하면 store는
// 부르기 전 그대로다(이미 더한 것은 지운다). 이름·타입 원문은 names(자산을 읽은 registry의 pool)
// 에서 lease로 읽는다.
//
// 사용 예(인스턴스가 User 매개변수 저장소를 만들 때):
//   if (auto loaded = LoadPlumeParameters(system.userParameters.View(), handles, names, store);
//       !loaded) { /* 시스템을 활성하지 않는다 */ }
//
// store는 결합이 없어야 한다(원본도 대상도 아님 — 결합이 있으면 더할 때마다 값이 옮겨져 되돌릴 수
// 없다). bool 값은 0 또는 -1, enum 값은 그 enum이 선언한 값이어야 한다(struct 성분은 보지 않는다).
//
// 오류(매개변수 이름을 담은 Error 로그와 함께): 결합이 있는 store InvalidArgument, pool에서 이름을
// 읽지 못함(그 pool의 오류 — 다른 pool의 토큰은 StaleHandle), 모르는 타입 이름 NotFound, 값 byte
// 수가 타입과 다름·bool·enum 값이 그 타입의 값이 아님·objects 수가 Object·DataPort 매개변수 수와
// 다름 CorruptData, 저장소에 넣을 수 없는 타입 InvalidArgument, 같은 이름이 이미 있음(store 또는
// 목록 안) AlreadyExists, 할당 실패.
ROCKS_PLUME_API Result<void> LoadPlumeParameters(Span<const PlumeStoredParameter> parameters,
                                                 Span<const ObjectHandle> objects, NamePool& names,
                                                 PlumeParameterStore& store) noexcept;

} // namespace rocks
