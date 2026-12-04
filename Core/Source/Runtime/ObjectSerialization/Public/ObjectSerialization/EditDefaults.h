#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Meta/PropertyPathSchema.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectAccessContext.h>

// 편집 기본값 범위 검사다(Docs/Design/EditorMetadata 4.4절 — CU1e1). 필드 기본값은 생성자·멤버
// 초기화가 정하므로 MetaCompiler가 모른다. 실행 중에 등록된 타입의 기본값을 읽어 강제 범위(Min·Max)
// 밖인 값을 진단으로 돌려준다(이관한 모듈의 실수를 잡는다). 편집 데이터 조합에만 있다.
#if ROCKS_WITH_EDITOR_DATA
namespace rocks {

class ObjectRegistry;
class Allocator;

// 위반 하나다. path는 그 타입 스키마 기준 경로(필드 → struct 멤버)다. error가 None이면 기본값이
// 강제 범위 밖이고, 아니면 그 기본값을 읽거나 검사하지 못한 오류다(조용히 건너뛰지 않는다).
struct EditDefaultViolation {
    TypeId type{};
    PathStep path[MaxPropertyPathSteps]{};
    usize steps = 0;
    ErrorCode error = ErrorCode::None;
};

// registry의 TypeRegistry에 등록된 클래스·struct의 기본값을 검사해 위반을 out에 붙인다. 클래스는
// 기본값 레코드(AcquireClassDefaults — 레코드 없는 정상 타입은 건너뛴다), struct는 기본 생성 값을
// 읽는다. 검사 대상은 강제 범위가 있는 숫자 필드와 숫자 struct 필드의 멤버(바깥 필드 범위와 멤버
// 자기 범위 둘 다)다. 컨테이너(배열·정적 배열·Map·Set)는 기본값 위치가 없어 검사하지 않는다(A5a —
// 기본값은 대개 비어 있다).
//
// 오류: 타입 목록·lease 획득 실패, 할당 실패 OutOfMemory. 타입별 읽기 실패는 out의 위반으로
// 남는다(error).
//
// 사용 예(엔진 시험):
//   Array<EditDefaultViolation> violations(allocator);
//   REQUIRE(CheckEditDefaults(registry, access, allocator, violations));
//   CHECK(violations.IsEmpty());
ROCKS_OBJECTSERIALIZATION_API Result<void>
CheckEditDefaults(ObjectRegistry& registry, const ObjectAccessContext& access, Allocator& scratch,
                  Array<EditDefaultViolation>& out) noexcept;

} // namespace rocks
#endif
