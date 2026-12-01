#pragma once

#include <Object/RuntimeTypeOps.h>

// 객체 밖 필드(Docs/Design/ExternalFieldStorage.ko.md)의 등록 검증과 엔진 dispatcher다. 등록이 객체
// 밖 필드의 값 단위 칸(read·write·writeStaged·readStaged·encode·decode)을 이 함수들로 채운다
// (XF-D4) — 기존 호출자는 그 칸을 그대로 부른다. 경로·상자·게시는 경로 실행기의 명시 분기다(XF3).
namespace rocks::detail {

// 객체 밖 필드 함수표의 등록 규칙이다(XF-D4·XF-D5): 객체 안 접근 칸이 모두 비었고, host 연산이
// 갖춰졌고(단일 값은 slot read·write, aggregate는 둘 다 null과 enter), Registry 참조를 담는 형식이
// 아니다(강한 참조 원소·값, 강한 참조를 품은 struct 대상은 등록이 대상 해석 뒤 따로 본다).
bool IsValidExternalField(const FieldSchema& field, const RuntimeFieldOps& ops) noexcept;

// 등록된 복사본의 값 단위 칸을 dispatcher로 채운다(write는 FieldWriteOperation이 self로 판정).
void BindExternalDispatch(RuntimeFieldOps& ops) noexcept;

// 값 단위 dispatcher다(RuntimeFieldOps 칸과 같은 모양 — 본체는 XF3).
Result<void> ExternalRead(const RuntimeFieldOps& self, ObjectRegistry& registry,
                          const ObjectAccessContext& access, ObjectHandle handle,
                          FieldValue& out) noexcept;
Result<void> ExternalReadStaged(const RuntimeFieldOps& self, ConstructionContext& construction,
                                ObjectHandle handle, FieldValue& out) noexcept;
Result<void> ExternalWriteStaged(const RuntimeFieldOps& self, ConstructionContext& construction,
                                 ObjectHandle handle, const FieldValue& value) noexcept;
Result<uint32> ExternalEncode(const RuntimeFieldOps& self, ObjectRegistry* registry,
                              const ObjectAccessContext& access, ObjectHandle handle,
                              ArchiveWriter& payload, FieldEncodeContext& context) noexcept;
Result<void> ExternalDecode(const RuntimeFieldOps& self, ConstructionContext* construction,
                            ObjectHandle handle, const FieldView& field,
                            FieldDecodeContext& context) noexcept;

// 게시된 객체의 최상위 단일 값 쓰기다(FieldWriteOperation이 검증·정규화 뒤 부른다 — 통지·같은 값
// 비교는 호출자가 한다).
Result<void> ExternalWrite(const RuntimeFieldOps& self, ObjectRegistry& registry,
                           const ObjectAccessContext& access, ObjectHandle handle,
                           const FieldValue& value) noexcept;

} // namespace rocks::detail
