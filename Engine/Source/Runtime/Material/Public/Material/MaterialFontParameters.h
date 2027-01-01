#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <MaterialSchema/ParameterKey.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 머티리얼의 글꼴 파라미터 키를 모두 out에 담는다(Docs/Design/MaterialSystem 6.15절 5항, UE
// GetAllFontParameterInfo). 글로 그리는 컴포넌트가 자기 글꼴의 페이지 텍스처를 넣을 자리를 찾는다.
// - material은 Material이나 MaterialInstance다. 인스턴스면 부모를 따라 파라미터 표의 주인(static
//   변형이면 그 인스턴스)을 찾고 그 표를 본다. 그래서 부모까지 모두 읽힌 뒤에 부른다.
// - 함수와 레이어 안의 파라미터도 든다. 보통 텍스처 파라미터는 들지 않는다.
// - 순서는 ParameterKey 순이다. 글꼴 파라미터가 없으면 out은 비고 성공이다.
// 쿠킹 표를 보므로 쿠킹하지 않은 편집용 머티리얼에서는 비어 있다. 에셋 Registry 접근 범위 안에서
// 부른다.
//
// 사용 예:
//   Array<material::ParameterKey> fonts(allocator);
//   if (auto listed = ListMaterialFontParameters(registry, access, material, fonts); listed) {
//       for (const material::ParameterKey& key : fonts) {
//           // key의 텍스처 파라미터에 지금 글자가 든 페이지의 텍스처를 넣는다.
//       }
//   }
//
// 오류: material이 null이면 InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch,
// 부모가 없는 인스턴스는 NotFound, 사슬이 MaxMaterialInstanceChain을 넘거나 표가 잘못됐으면
// CorruptData(Error Log), 객체를 열지 못함(Resolve의 오류), 할당 실패. 실패하면 out 내용은 정해지지
// 않는다.
ROCKS_MATERIAL_API Result<void>
ListMaterialFontParameters(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle material, Array<material::ParameterKey>& out) noexcept;

} // namespace rocks
