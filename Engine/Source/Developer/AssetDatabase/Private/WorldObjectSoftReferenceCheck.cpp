#include <AssetDatabase/WorldObjectSoftReferenceCheck.h>

#include <AssetRuntime/AssetDiagnosticCode.h>

// World 객체를 가리키는 Soft 참조 값 검사다(Docs/Design/LevelPackage 4.3절).
namespace rocks {

Result<void> WorldObjectSoftReferenceCheck::Check(const SoftReferenceInfo& info,
                                                  AssetDiagnosticCode& code) noexcept {
    if (info.asset.IsNull() || info.objectPath.IsEmpty()) {
        return Result<void>::Success();
    }

    auto entry = index_.FindById(info.asset);
    if (!entry) {
        return entry.Error() == ErrorCode::NotFound || entry.Error() == ErrorCode::AlreadyExists
                   ? Result<void>::Success()
                   : Result<void>::Failure(entry.Error());
    }

    auto value = hooks_.IsValueGraphRepresentative(entry.Value()->type);
    if (!value) {
        // 이 프로세스에 없는 대표 타입(로드되지 않은 모듈)은 판정할 수 없다 — 그 타입이 값 본문
        // 에셋이면 그 모듈이 hook을 등록한다.
        return value.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                    : Result<void>::Failure(value.Error());
    }

    if (!value.Value()) {
        return Result<void>::Success();
    }

    code = AssetDiagnosticCode::WorldObjectSoftReference;
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
