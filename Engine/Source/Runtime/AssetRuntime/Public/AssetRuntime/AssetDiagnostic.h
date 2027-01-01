#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

// 에셋 진단 코드다. 값의 목록은 <AssetRuntime/AssetDiagnosticCode.h>에 있고, 코드의 이름을 쓰는
// .cpp가 그 헤더를 include한다. 공개 헤더는 이 전방 선언만 쓰고 "진단 없음"을 {}로 적는다
// (Docs/Design/AssetSystem 4.6.1절).
enum class AssetDiagnosticCode : uint16;

// 진단 이름이다(예: CorruptPackage → "CorruptPackage"). 모르는 값은 "Unknown"이다. 반환 문자열은
// 정적 수명이다. 명령행 진단 줄 `<진단 코드>: <path>: <설명>`(AS 13절)과 로그가 쓴다.
ROCKS_ASSETRUNTIME_API const char* AssetDiagnosticName(AssetDiagnosticCode code) noexcept;

// 경고·정보 수준 진단인지다(4.6절·MeshAnimationAssets 11절·UnrealExchange 10.3절 표의 경고·정보 —
// 실패가 아니라 결과에 남는다). 임포터 경고(AssetImportContext::Warn)는 이 코드만 받는다.
ROCKS_ASSETRUNTIME_API bool AssetDiagnosticIsWarning(AssetDiagnosticCode code) noexcept;

// 실패 하나의 분류와 위치다. 실패한 호출이 out 인자로 채운다(성공하면 건드리지 않는다).
struct AssetDiagnostic {
    // 분류다. {}면 분류가 없다(None).
    AssetDiagnosticCode code{};
    // 원본 오류 코드다(호출이 돌려준 ErrorCode와 같다 — 예: 손상 판정의 InvalidArgument, 그래프
    // 검증이 낸 TypeMismatch, 버전 판정의 Unsupported).
    ErrorCode error = ErrorCode::None;
    // 진단 대상 에셋(패키지)이다. 모르면 null이다.
    AssetId asset{};
    // 다른 에셋이 원인이면 그 에셋이다(MissingDependency·TypeMismatch의 의존 대상). 없으면
    // null이다.
    AssetId related{};
    // 실패한 섹션 종류(PackageSectionKind 값, 0 = 헤더·섹션 표·섹션 밖)다.
    uint32 section = 0;
    // 섹션 안 위치(항목 index·byte offset 등 섹션마다 다르다 — 진단용)다.
    uint64 detail = 0;
    // 이 실패의 원인을 이미 Error 로그로 남겼다. 받은 쪽은 같은 실패를 다시 Error로 남기지 않고
    // Info로만 남긴다(AssetSystem 22.11절 EPS23). 실패의 종류나 결과는 바꾸지 않는다.
    bool reported = false;
};

// out이 있으면 진단을 채우고 error로 실패를 돌려준다. 패키지·매니페스트 reader의 실패 지점이 쓴다.
//
// 사용 예:
//   if (magicMismatch) {
//       return FailAsset<void>(diagnostic, AssetDiagnosticCode::CorruptPackage,
//                              ErrorCode::InvalidArgument, asset);
//   }
template <class T>
Result<T> FailAsset(AssetDiagnostic* out, AssetDiagnosticCode code, ErrorCode error,
                    AssetId asset = {}, uint32 section = 0, uint64 detail = 0,
                    AssetId related = {}) noexcept {
    if (out != nullptr) {
        out->code = code;
        out->error = error;
        out->asset = asset;
        out->related = related;
        out->section = section;
        out->detail = detail;
        out->reported = false;
    }

    return Result<T>::Failure(error);
}

} // namespace rocks
