#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ClassDefaults.h>

namespace rocks {

// 클래스 하나의 기본값이 저장한 값에 주는 영향을 한 지문으로 줄인
// 것이다(ResolvePackageClassDefaults).
struct PackageClassDefaultsState {
    // WithoutRecord면 비교할 기준이 없는 타입이다(패키지는 값을 전부 담고 행을 쓰지 않는다).
    ClassDefaultsAvailability availability = ClassDefaultsAvailability::Failed;
    // Present일 때 지문이다.
    ContentHash fingerprint{};
    // 그 밖의 이유다.
    ClassDefaultsDiagnostic diagnostic{};
};

// 패키지 Summary의 ClassDefaults 행 하나에 들어갈 값을 구한다(Docs/Design/AssetSystem 5.8절 "기본값
// 지문"). 패키지 writer와 reader, 쿠커의 키가 같은 함수를 부른다. 계산이 갈리면 늘 다시 쿠킹하거나
// 낡은 값을 읽는다.
//
// 선언 subobject가 없는 타입의 지문은 그 클래스 기본값 레코드의 지문 그대로다. 있는 타입은 자기
// 레코드와 표의 항목마다의 SubobjectGuid·타입·객체 이름·타입의 기본값·소유 클래스가 정한 기본값을
// 함께 해시한다. 자기 레코드가 없어도 표가 있으면 Present다. 어느 하나의 기본값을 만들 수 없으면
// (자기 레코드나 소유 클래스가 정한 값) Failed다.
//
// 오류: 다시 부르면 풀릴 수 있는 실패(할당, 종료 중인 TypeRegistry, 아직 등록되지 않은 타입 등)만
// 돌려준다. 어느 스레드에서나 부른다.
//
// 사용 예:
//   auto state = ResolvePackageClassDefaults(types, lease, ClassDefaultsConfiguration::Cooked,
//                                            allocator);
//   if (state && state.Value().availability == ClassDefaultsAvailability::Present) {
//       row.fingerprint = state.Value().fingerprint;
//   }
[[nodiscard]] ROCKS_ASSETRUNTIME_API Result<PackageClassDefaultsState>
ResolvePackageClassDefaults(TypeRegistry& types, const TypeLease& lease,
                            ClassDefaultsConfiguration configuration, Allocator& scratch) noexcept;

} // namespace rocks
