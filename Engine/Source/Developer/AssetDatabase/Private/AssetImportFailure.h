#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Result.h>

namespace rocks {

namespace asset_database_detail {

template <class T>
Result<T> FailImport(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                     AssetId asset = {}, uint64 detail = 0) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
        failure->detail = detail;
    }

    return Result<T>::Failure(error);
}

// 지정 id 점유 실패다(7.1절 22 A2g — related = 그 id).
template <class T>
Result<T> FailTakenId(AssetDiagnostic* failure, AssetId id, AssetId asset = {}) noexcept {
    auto failed = FailImport<T>(failure, AssetDiagnosticCode::DuplicateAssetId,
                                ErrorCode::AlreadyExists, asset);
    if (failure != nullptr) {
        failure->related = id;
    }

    return failed;
}

} // namespace asset_database_detail

} // namespace rocks
