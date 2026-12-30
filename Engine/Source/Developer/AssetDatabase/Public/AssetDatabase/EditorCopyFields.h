#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

// 사본 쓰기(EditorPackageSet::WriteCopy)가 사본 직렬화에만 넣는 저장
// 필드다(Docs/Design/RocksStrata/ 19-EditDocuments.ko.md 19.7절·19.9절 6 — 레벨 사본 모드: 레벨
// 본문 ref·지문 표·의존 표). 집합의 객체는 사본 쓰기 뒤 그대로다.
//
// 계약: WriteCopy가 hook·직렬화 전에 Write를 한 번 부르고, 직렬화 뒤(성공·실패, Write 실패 포함)
// Restore를 한 번 부른다. Write는 기록·통지·dirty를 만들지 않는다(값은 ResolveForWrite, 참조는
// Registry 참조 API — EditorPackageSet::WriteSaveFields와 같은 규칙). Restore는 실패할 수 없어야
// 한다: 이전 값을 Write가 쥐어 두고(필요한 자리도 그때 잡는다) Restore는 되돌리기만 한다. Write가
// 실패하면 그때까지 쓴 것을 Restore가 되돌린다.
//
// 사용 예(이전 값을 쥐었다가 되돌린다):
//   class LevelCopyFields final : public EditorCopyFields {
//   public:
//       Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
//                          ObjectHandle asset) noexcept override {
//           ... previous_ = 지금 값, 새 값 쓰기 ...
//       }
//       void Restore(ObjectRegistry& registry, const ObjectAccessContext& access,
//                    ObjectHandle asset) noexcept override {
//           ... previous_를 되돌려 쓴다 ...
//       }
//   };
namespace rocks {

class EditorCopyFields {
public:
    // 대표 에셋 asset에 저장 필드를 쓴다. 오류는 WriteCopy의 오류다(진단 None).
    virtual Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle asset) noexcept = 0;

    // Write가 쓴 것을 되돌린다(실패하지 않는다).
    virtual void Restore(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle asset) noexcept = 0;

protected:
    ~EditorCopyFields() = default;
};

} // namespace rocks
