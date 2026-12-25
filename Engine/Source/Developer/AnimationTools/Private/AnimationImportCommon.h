#pragma once

#include <Animation/AnimationClip.h>
#include <AnimationTools/ClipImportCurve.h>
#include <AnimationTools/ClipImportEvent.h>
#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/NamePool.h>

// 클립 임포트와 컴포지션 임포트가 함께 쓰는 단계다(Docs/Design/MeshAnimationAssets 7.6.2절,
// Docs/Design/UnrealExchange 21.5절). AnimationTools 모듈 안에서만 쓴다.
//
// 실패하면 모두 context.Fail을 한 번 부른 뒤 그 오류를 돌려준다.
namespace rocks::animation_import {

// 명세 값이 틀렸다는 실패다(InvalidSetting).
Result<void> Invalid(AssetImportContext& context, uint64 detail,
                     ErrorCode error = ErrorCode::InvalidArgument) noexcept;

// 할당 실패다(진단 코드 없이).
Result<void> OutOfMemory(AssetImportContext& context) noexcept;

// text를 intern한다(실패는 InvalidSetting과 원래 오류).
Result<Name> InternChecked(AssetImportContext& context, NamePool& names, StringView text,
                           uint64 detail) noexcept;

// id의 대표 객체를 열고 그 타입이 expected 파생인지 본다. null id는 null 핸들이다. output이 null이
// 아니면 id 대신 그 객체를 본다. 타입이 다르면 TypeMismatch(detail = position)다.
Result<ObjectHandle> OpenTyped(AssetImportContext& context, AssetId id, TypeId expected,
                               uint64 position, ObjectHandle output = {}) noexcept;

// 명세 이벤트를 out 뒤에 더한다(명세 순서 — 정렬은 호출자). 버린 속성 수는 dropped에 더한다.
Result<void> AppendEvents(AssetImportContext& context, NamePool& names,
                          Span<const ClipImportEvent> events, Array<ClipEvent>& out,
                          uint64& dropped) noexcept;

// 이름 목록을 intern해 out 뒤에 더한다.
Result<void> AppendNames(AssetImportContext& context, NamePool& names, Span<const StringView> texts,
                         Array<Name>& out) noexcept;

// 명세 커브를 복사해 out 뒤에 더한다. curve가 null이면 InvalidSetting(detail = 커브 번호)이다.
Result<void> AppendCurves(AssetImportContext& context, NamePool& names,
                          Span<const ClipImportCurve> curves, Array<ClipCurve>& out) noexcept;

// 커브 표시를 복사한다.
template <class Target, class Source>
void CopyCurveFlags(const Source& source, Target& out) noexcept {
    out.editable = source.editable;
    out.metadata = source.metadata;
    out.disabled = source.disabled;
}

} // namespace rocks::animation_import
