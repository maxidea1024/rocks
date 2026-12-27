#pragma once

#include <Animation/AnimationClip.h>
#include <AnimationTools/ClipImportCurve.h>
#include <AnimationTools/ClipImportEvent.h>
#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>

// 클립, 컴포지션, 애니메이션 블렌드 임포트가 함께 쓰는 단계다(Docs/Design/MeshAnimationAssets
// 7.6.2절, Docs/Design/UnrealExchange 21.5, 23.5절). AnimationTools 모듈 안에서만 쓴다.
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

// clip이 ids에 없으면 열어서 ids와 handles의 끝에 더한다(두 배열의 번호가 같다). 그 번호를
// 돌려준다. AnimationClip이 아니면 TypeMismatch(detail = position)다.
Result<uint32> AddClip(AssetImportContext& context, AssetId clip, uint64 position,
                       Array<AssetId>& ids, Array<ObjectHandle>& handles) noexcept;

// 재생 설정을 지켜야 하는 재임포트인지 본다. T는 AnimationAsset 파생이다. 스켈레톤이 빈 출력은 아직
// 채운 적이 없으므로 첫 임포트로 본다.
template <class T>
Result<bool> KeepsSettings(AssetImportContext& context, ObjectHandle output,
                           bool replaceSettings) noexcept {
    if (!context.IsExistingOutput(output) || replaceSettings) {
        return Result<bool>::Success(false);
    }

    auto borrowed = context.Registry().template Resolve<T>(context.Access(), output);
    if (!borrowed) {
        (void)context.Fail(AssetDiagnosticCode::None, borrowed.Error(), 0);
        return Result<bool>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        (void)context.Fail(AssetDiagnosticCode::None, value.Error(), 0);
        return Result<bool>::Failure(value.Error());
    }

    return Result<bool>::Success(!value.Value()->skeleton.Handle().IsNull());
}

// 커브 표시를 복사한다.
template <class Target, class Source>
void CopyCurveFlags(const Source& source, Target& out) noexcept {
    out.editable = source.editable;
    out.metadata = source.metadata;
    out.disabled = source.disabled;
}

} // namespace rocks::animation_import
