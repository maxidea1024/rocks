#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

// 쿠킹 레벨 데이터 hook의 형식과 노드 함수다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절
// — 모든 빌드). 레벨 쿠킹이 행마다 그 형의 쿠커로 에디터 byte에서 쿠킹 byte를 만들고(7.4절), 레벨
// 로드가 편입 전(등록 hook보다 먼저)에 그 byte를 형의 hook에 넘긴다. byte 형식과 판 번호는 쿠커와
// hook이 함께 정한다(쿠커 판이 바뀌면 처리기 판·행 너겟 키가 바뀌어 옛 byte가 남지 않는다).
//
// 형의 hook(그 이름의 선언이 하나인데 모양이 다르면 RMC2907 — 값 매개변수·다른 매개변수 형식·
// static·파생의 이름 가림도. 계약 형식이 없는 오버로드 묶음은 hook이 아니다):
//   Result<void> ReadCookedLevelData(CookedLevelDataReader& in) noexcept {
//       const Span<const uint8> bytes = in.Bytes();
//       if (bytes.Size() < HeaderBytes || bytes[0] != CookedFormatVersion) {
//           ResetRuntimeData();   // 형이 정한 빈 상태
//           return Result<void>::Failure(ErrorCode::CorruptData);
//       }
//       ...
//   }
// hook은 base에서 물려받는다(파생 형이 base 쿠커로 쿠킹한 행을 읽는다).
namespace rocks {

class ObjectRegistry;
class TypeRegistry;
struct ObjectAccessContext;

// read hook이 받는 쿠킹 byte다(그 형의 쿠커가 만든 byte 전체 — 빈 byte일 수 있다). hook 동안만
// 유효하다. byte를 붙잡아 두지 말고 hook 안에서 자기 상태로 옮긴다.
//
// 사용 예(read hook 안):
//   const Span<const uint8> bytes = in.Bytes();
//   if (bytes.Size() == 0) { return Result<void>::Failure(ErrorCode::CorruptData); }
class CookedLevelDataReader {
public:
    explicit CookedLevelDataReader(Span<const uint8> bytes) noexcept : bytes_(bytes) {
    }

    CookedLevelDataReader(const CookedLevelDataReader&) = delete;
    CookedLevelDataReader& operator=(const CookedLevelDataReader&) = delete;

    // 쿠커가 만든 byte 전체다.
    Span<const uint8> Bytes() const noexcept {
        return bytes_;
    }

private:
    Span<const uint8> bytes_;
};

// node의 형(base 사슬에서 물려받은 것 포함)에 쿠킹 레벨 데이터 hook이 있는지다(로더·대조).
// 오류: 타입 조회의 오류(StaleHandle 등).
//
// 사용 예:
//   auto hooked = HasCookedLevelData(registry, access, component);
//   if (hooked && !hooked.Value()) { ... }   // 쿠킹 행을 읽을 곳이 없다
ROCKS_OBJECTRUNTIME_API Result<bool> HasCookedLevelData(ObjectRegistry& registry,
                                                        const ObjectAccessContext& access,
                                                        ObjectHandle node) noexcept;

// type(등록된 형)에 쿠킹 레벨 데이터 hook이 있는지다(쿠커 — 행을 쿠킹하기 전에 읽을 곳이 있는지
// 본다, 7.4절 순서 3). 오류: 등록되지 않은 형 NotFound — "hook 없음"(false)과 다르다. 쿠커는 이것을
// 쿠킹 실패로 다룬다(로그 없음 — 호출자가 원인을 알린다).
//
// 사용 예:
//   auto hooked = TypeHasCookedLevelData(types, row.type);
//   if (!hooked) { return hooked.Error(); }
ROCKS_OBJECTRUNTIME_API Result<bool> TypeHasCookedLevelData(TypeRegistry& types,
                                                            TypeId type) noexcept;

// node의 hook에 bytes를 넘긴다(노드 하나 — 레벨 로드 7.6절). 객체 소유 스레드·접근 문맥에서 부르고
// bytes는 호출 동안 유효하다.
//
// hook은 access의 접근 범위 안에서 불린다(이 함수가 연다).
//
// 오류: hook 없음 NotFound, 타입 조회 오류(StaleHandle 등) — 둘은 로그가 없다(호출자가 행 키와 함께
// 알리고 바꾼다 — 레벨 로드는 CorruptPackage), Resolve 오류, hook 오류(형이 빈 상태로 둔다) — 이
// 둘은 형 이름·handle과 Error 로그.
//
// 사용 예:
//   if (auto read = ReadNodeCookedLevelData(registry, access, component, rowBytes); !read) {
//       return read;
//   }
ROCKS_OBJECTRUNTIME_API Result<void> ReadNodeCookedLevelData(ObjectRegistry& registry,
                                                             const ObjectAccessContext& access,
                                                             ObjectHandle node,
                                                             Span<const uint8> bytes) noexcept;

} // namespace rocks
