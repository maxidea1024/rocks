#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Object/ObjectHandle.h>

// 리플렉션 밖 편집 데이터(native 편집 데이터)를 구조 스냅샷·복제·레벨 저장에 싣는 타입 hook 짝의
// 형식과 노드 목록 블록이다(Docs/Design/ChangeNotification.ko.md CN-D30, Docs/Design/RocksStrata/
// 40-PeerRequests.ko.md 40.6절, Docs/Design/LevelPackage/07-ComponentData.ko.md 7.3절 — UE는
// FTransaction이 Serialize로 객체를 통째로 기록해 리플렉션 밖 데이터도 실린다). writer·reader
// 형식은 모든 빌드에 있고(함수표 칸 배치가 조합마다 같게), 노드·블록 함수는 에디터 데이터
// 빌드만이다.
//
// LevelSave 용도의 byte는 레벨 패키지에 남아 다른 빌드가 읽는다. 그래서 형은 자기 byte 안에 형식 판
// 번호를 두고, 이 코드보다 새 판이면 Unsupported, 손상이면 CorruptData를 돌려준다(아래 예의
// FormatVersion). 다른 용도의 byte는 같은 프로세스 안에서만 쓰인다.
//
// 형의 hook 짝(둘 다 선언한다 — 하나만이면 RMC2906):
//   Result<void> WriteNativeEditData(NativeEditDataWriter& out) const noexcept {
//       const uint8 header[] = {FormatVersion};
//       if (auto written = out.Write(header); !written) { return written; }
//       return out.Write(Span<const uint8>(heights_.Data(), heights_.Size()));
//   }
//   Result<void> ReadNativeEditData(NativeEditDataReader& in) noexcept {
//       const Span<const uint8> bytes = in.Bytes();
//       if (bytes.Size() == 0 || bytes[0] != FormatVersion) {
//           ResetEditData();   // 형이 정한 빈 상태
//           return Result<void>::Failure(ErrorCode::CorruptData);
//       }
//       ...
//   }
namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// native 편집 데이터를 쓰고 읽는 용도다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.8절 1 —
// UE PPF_DuplicateForPIE·PPF_Duplicate 대응). hook은 writer·reader의 Purpose()로 보고 용도마다 다른
// byte를 써도 된다 — 같은 용도의 write·read가 짝이다(블록은 용도를 적지 않는다).
enum class NativeEditDataPurpose : uint8 {
    // 구조 스냅샷(삭제 undo·생성 redo — 40.6절)이다.
    Undo,
    // Tryout World 복제(40.8절)다.
    Tryout,
    // 편집 복제·붙여넣기(NP3)다.
    Duplicate,
    // 레벨 패키지 저장·열기(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.3절 — UE
    // ULandscapeComponent::Serialize의 패키지 저장 몫)다. byte가 디스크에 남으므로 형식 판을
    // 싣는다.
    LevelSave
};

// write hook이 byte를 붙이는 곳이다(끝에 붙이기만 한다). 형식과 판 번호는 형이 정해 자기 byte 안에
// 둔다. hook 동안만 유효하다.
class ROCKS_OBJECTRUNTIME_API NativeEditDataWriter {
public:
    explicit NativeEditDataWriter(
        Array<uint8>& out, NativeEditDataPurpose purpose = NativeEditDataPurpose::Undo) noexcept
        : out_(out), start_(out.Size()), purpose_(purpose) {
    }

    NativeEditDataWriter(const NativeEditDataWriter&) = delete;
    NativeEditDataWriter& operator=(const NativeEditDataWriter&) = delete;

    // bytes를 끝에 붙인다. 오류: 할당 실패(OutOfMemory — 붙인 것은 없다).
    Result<void> Write(Span<const uint8> bytes) noexcept;

    // 앞으로 붙일 additional byte 자리를 미리 잡는다. 오류: 지금 크기와 합이 usize를 넘음
    // CapacityExceeded, 할당 실패.
    Result<void> Reserve(usize additional) noexcept;

    // 이 hook이 지금까지 붙인 byte 수다.
    usize Size() const noexcept {
        return out_.Size() - start_;
    }

    // 이 쓰기의 용도다.
    NativeEditDataPurpose Purpose() const noexcept {
        return purpose_;
    }

private:
    Array<uint8>& out_;
    usize start_ = 0;
    NativeEditDataPurpose purpose_ = NativeEditDataPurpose::Undo;
};

// read hook이 받는 byte다(그 형이 write hook으로 쓴 byte 전체). hook 동안만 유효하다 — byte를
// 붙잡아 두지 말고 hook 안에서 자기 상태로 옮긴다.
//
// 사용 예(read hook 안):
//   const Span<const uint8> bytes = in.Bytes();
//   if (bytes.Size() == 0 || bytes[0] != FormatVersion) {
//       return Result<void>::Failure(ErrorCode::CorruptData);
//   }
class NativeEditDataReader {
public:
    explicit NativeEditDataReader(Span<const uint8> bytes, NativeEditDataPurpose purpose =
                                                               NativeEditDataPurpose::Undo) noexcept
        : bytes_(bytes), purpose_(purpose) {
    }

    NativeEditDataReader(const NativeEditDataReader&) = delete;
    NativeEditDataReader& operator=(const NativeEditDataReader&) = delete;

    // 그 형이 쓴 byte 전체다(빈 형이면 크기 0 — write hook이 아무것도 붙이지 않았다).
    Span<const uint8> Bytes() const noexcept {
        return bytes_;
    }

    // 이 읽기의 용도다(그 byte를 쓴 용도와 같다).
    NativeEditDataPurpose Purpose() const noexcept {
        return purpose_;
    }

private:
    Span<const uint8> bytes_;
    NativeEditDataPurpose purpose_ = NativeEditDataPurpose::Undo;
};

// node의 형에 native 편집 데이터 write hook이 있는지다(노드 목록을 고르는 쪽 — 40.8절 2). 에디터
// 데이터 빌드가 아니면 늘 거짓이다. 오류: 타입 조회의 오류(StaleHandle 등).
//
// 사용 예:
//   auto hooked = HasNativeEditData(registry, access, component);
//   if (hooked && hooked.Value()) { ... }   // 노드 목록에 넣는다
ROCKS_OBJECTRUNTIME_API Result<bool> HasNativeEditData(ObjectRegistry& registry,
                                                       const ObjectAccessContext& access,
                                                       ObjectHandle node) noexcept;

#if ROCKS_WITH_EDITOR_DATA

// node의 write hook이 쓴 byte를 out 끝에 붙인다(노드 하나 — 레벨 저장 7.3절). 객체 소유 스레드·접근
// 문맥에서 부른다.
//
// 오류: write hook 없음 NotFound, 타입 조회·Resolve의 오류(StaleHandle 등), hook 오류(형 이름·
// handle과 Error 로그), 할당 실패. 실패하면 out은 호출 전 크기로 되돌린다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   if (auto written = WriteNodeNativeEditData(registry, access, component,
//                                              NativeEditDataPurpose::LevelSave, bytes);
//       !written) {
//       return written;
//   }
ROCKS_OBJECTRUNTIME_API Result<void> WriteNodeNativeEditData(ObjectRegistry& registry,
                                                             const ObjectAccessContext& access,
                                                             ObjectHandle node,
                                                             NativeEditDataPurpose purpose,
                                                             Array<uint8>& out) noexcept;

// node의 read hook에 bytes(같은 용도의 write hook이 쓴 byte 전체)를 준다(노드 하나 — 레벨 열기
// 7.3절). 객체 소유 스레드·접근 문맥에서 부른다.
//
// 오류: read hook 없음 NotFound, 타입 조회·Resolve의 오류, hook 오류(형이 그 객체를 빈 상태로
// 둔다 — 형 이름·handle과 Error 로그).
//
// 사용 예:
//   if (auto read = ReadNodeNativeEditData(registry, access, component,
//                                          NativeEditDataPurpose::LevelSave, bytes.View());
//       !read) {
//       ...   // 객체는 있고 native 상태만 빈 상태다
//   }
ROCKS_OBJECTRUNTIME_API Result<void> ReadNodeNativeEditData(ObjectRegistry& registry,
                                                            const ObjectAccessContext& access,
                                                            ObjectHandle node,
                                                            NativeEditDataPurpose purpose,
                                                            Span<const uint8> bytes) noexcept;

// nodes 순서대로 write hook이 있는 객체마다 레코드를 out 끝에 붙인다(형식 판 1 — 40.6절 2). hook
// 있는 노드가 없으면 아무것도 붙이지 않는다(빈 블록). purpose는 writer가 싣는다(읽는 쪽도 같은
// 용도를 넘긴다). 객체 소유 스레드·접근 문맥에서 부른다.
//
// 오류: 타입 조회·Resolve의 오류(StaleHandle 등), hook 오류(형 이름·handle과 Error 로그), 노드
// 색인·형 이름 길이·데이터 길이가 uint32를 넘음 CapacityExceeded(Error 로그), 할당 실패. 실패하면
// out은 호출 전 크기로 되돌린다.
//
// 사용 예(구조 스냅샷 — 리플렉션 graph 뒤):
//   Array<uint8> nativeData(allocator);
//   if (auto appended = AppendNativeEditData(registry, access, nodes, nativeData); !appended) {
//       return appended;
//   }
ROCKS_OBJECTRUNTIME_API Result<void>
AppendNativeEditData(ObjectRegistry& registry, const ObjectAccessContext& access,
                     Span<const ObjectHandle> nodes, Array<uint8>& out,
                     NativeEditDataPurpose purpose = NativeEditDataPurpose::Undo) noexcept;

// AppendNativeEditData가 같은 노드 목록(같은 순서 — 되살린 같은 handle 또는 대응하는 새 객체)으로
// 만든 block을 읽어 레코드마다 nodes[색인]의 read hook을 부른다. 빈 block은 성공이다. 한 레코드가
// 실패해도 나머지 레코드를 읽고 첫 오류를 돌려준다(블록 머리가 깨졌으면 아무것도 읽지 않고,
// 레코드가 잘리면 그 앞 레코드까지 읽는다). purpose는 쓸 때의 용도다(reader가 싣는다). 복제 쪽이
// 찾지 못한 노드는 null handle로 둔다(40.8절 2 — 그 레코드는 NotFound로 건너뛴다).
//
// 오류(모두 Error 로그): 형식 오류(판·길이 잘림·남는 byte·노드 색인이 늘 올라가지 않음)·색인 범위
// 밖·지금 형 이름이 기록과 다름·read hook 없음 CorruptData, null 노드 NotFound, 타입 조회·Resolve의
// 오류, hook의 오류(형이 그 객체를 빈 상태로 둔다).
//
// 사용 예(되살린 뒤):
//   if (auto applied = ApplyNativeEditData(registry, access, nodes, nativeData.View()); !applied) {
//       ...   // 객체는 있고 native 상태만 빈 상태다
//   }
ROCKS_OBJECTRUNTIME_API Result<void>
ApplyNativeEditData(ObjectRegistry& registry, const ObjectAccessContext& access,
                    Span<const ObjectHandle> nodes, Span<const uint8> block,
                    NativeEditDataPurpose purpose = NativeEditDataPurpose::Undo) noexcept;

#endif

} // namespace rocks
