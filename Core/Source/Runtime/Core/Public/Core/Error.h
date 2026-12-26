#pragma once

#include <Base/Types.h>

namespace rocks {

// 예외 대신 API 경계를 통과하는 실패 분류다. None만 성공 상태를 나타낸다.
// 세부 원인·재시도 가능성·실패 후 소유권은 각 API 계약에서 별도로 정한다.
// enum의 선언 순서를 영속 저장 포맷이나 외부 ABI 버전으로 간주하지 않는다.
enum class ErrorCode : uint32 {
    None,
    InvalidArgument,
    OutOfMemory,
    Overflow,
    Busy,
    NotFound,
    AlreadyExists,
    StaleHandle,
    WrongThread,
    WrongContext,
    Destroyed,
    Unsupported,
    CapacityExceeded,
    DependencyFailed,
    Cancelled,
    ShuttingDown,
    TypeMismatch,
    // 인증·무결성 검증 실패다. 메시지에서 온 byte의 tag·MAC·서명·commitment 불일치, 잘린 스트림,
    // 잘못된 키, 복호 경로의 형식 위반이 모두 이 값 하나다(어느 검사가 실패했는지 드러내지 않는다).
    // 호출자가 소유한 버퍼의 길이 오류 같은 API 오용은 InvalidArgument로
    // 구분한다(Docs/Design/Crypto.ko.md 2·11절).
    AuthenticationFailed,
    // 의존 그래프에 간선을 더하면 순환이 생겨 거부했다(예: Tick 선행 의존). 상태는 바뀌지 않는다.
    // 다른 InvalidArgument(자기 자신·다른 단계)와 구분해 호출자가 순환만 따로 진단할 수 있다.
    CycleDetected,
    // 대상 장치·backend·기능 집합이 이 요청에 필요한 능력을 갖추지 않았다(예: 셰이더 형식을 만들 수
    // 없는 backend, 아직 계약만 있는 ReadyMask::Render). 인자는 올바르며 능력이 있는 대상에서는
    // 성공한다. 기능 자체를 구현하지 않은 Unsupported와 구분한다(Docs/Design/AssetSystem 1절
    // A1, Docs/Design/ShaderSystem 5.2절).
    UnsupportedCapability,
    // 한 번만 등록할 수 있는 자리에 이미 등록되어 있다(예: LoadTicket 하나에 OnReady 두 번). 상태는
    // 바뀌지 않으며 두 번째 등록의 인자(callback 소유권 등)는 호출자에게
    // 남는다(AssetSystem 11.1절).
    AlreadyRegistered,
    // 요청이 속한 수명 범위(AssetScope 등)가 닫혔다(Revoke). 그 범위의 새 접근·발급은 거부되고 진행
    // 중이던 callback은 이 값을 한 번 받는다(AssetSystem 11.1절).
    ScopeClosed,
    // 대상이나 그 전제 상태가 아직 준비되지 않았다. 나중에(준비된 뒤) 같은 요청이 성공할 수 있다.
    // 예: 에셋이 로드 중이거나 상주하지 않음 — 호출자가 명시 실패 정책을 골랐을 때(보류·우선 로드는
    // 다른 정책이다, AssetSystem 11.7절 9), 마이크 권한을 아직 묻지 않았거나 응답을 기다리는
    // 중(AudioSystem 3.57.45절).
    NotReady,
    // 입출력이 실패했는데 그 층이 원인 오류를 주지 않았다(예: 너겟 캐시 backend가 실패만 알린
    // 경우 — AssetSystem 12.14절). 원인 오류가 있으면 그것을 그대로 올린다. 파일 API 대응
    // (FileErrorCode)의 그 밖 IO 실패는 아직 DependencyFailed다.
    IoError,
    // 읽은 데이터가 손상됐거나 형식 규칙을 어긴다(파일·패키지·bulk·스트림·디코드 입력의 크기·필드
    // 불일치, 비유한 표본 등 — 예: SoundClip 원본 bulk 크기가 형식 필드와 다름,
    // AudioSystem 3.36.4절). 호출자 인자 오용은 InvalidArgument, 인증·무결성 검증(tag·MAC·서명)
    // 실패는 AuthenticationFailed로 구분한다. 데이터를 다시 만들거나 받으면 성공할 수 있다.
    CorruptData,
    // 사용자나 OS 정책이 보호 자원(마이크 등) 접근을 거부했다(예: 마이크 권한 거부 — AudioSystem
    // 3.57.45절). 인자는 올바르며 사용자가 설정에서 허용하면 성공할 수 있다. 장치 없음은 NotFound,
    // 플랫폼에 기능이 없으면 Unsupported·UnsupportedCapability, 권한을 아직 묻지 않았으면
    // NotReady로 구분한다. 외부 스크립트 모듈이 자기 권한 밖의 기능을 쓸 때도 이 오류다.
    PermissionDenied
};

// 진단 출력용 열거자 이름이다(예: ErrorCode::NotFound → "NotFound"). 모르는 값은 "Unknown"이다.
// 반환 문자열은 정적 수명이며 NUL로 끝난다.
//
// 사용 예:
//   printf("load failed: %s\n", ErrorCodeName(result.Error()));
constexpr const char* ErrorCodeName(ErrorCode code) noexcept {
    switch (code) {
    case ErrorCode::None:
        return "None";
    case ErrorCode::InvalidArgument:
        return "InvalidArgument";
    case ErrorCode::OutOfMemory:
        return "OutOfMemory";
    case ErrorCode::Overflow:
        return "Overflow";
    case ErrorCode::Busy:
        return "Busy";
    case ErrorCode::NotFound:
        return "NotFound";
    case ErrorCode::AlreadyExists:
        return "AlreadyExists";
    case ErrorCode::StaleHandle:
        return "StaleHandle";
    case ErrorCode::WrongThread:
        return "WrongThread";
    case ErrorCode::WrongContext:
        return "WrongContext";
    case ErrorCode::Destroyed:
        return "Destroyed";
    case ErrorCode::Unsupported:
        return "Unsupported";
    case ErrorCode::CapacityExceeded:
        return "CapacityExceeded";
    case ErrorCode::DependencyFailed:
        return "DependencyFailed";
    case ErrorCode::Cancelled:
        return "Cancelled";
    case ErrorCode::ShuttingDown:
        return "ShuttingDown";
    case ErrorCode::TypeMismatch:
        return "TypeMismatch";
    case ErrorCode::AuthenticationFailed:
        return "AuthenticationFailed";
    case ErrorCode::CycleDetected:
        return "CycleDetected";
    case ErrorCode::UnsupportedCapability:
        return "UnsupportedCapability";
    case ErrorCode::AlreadyRegistered:
        return "AlreadyRegistered";
    case ErrorCode::ScopeClosed:
        return "ScopeClosed";
    case ErrorCode::NotReady:
        return "NotReady";
    case ErrorCode::IoError:
        return "IoError";
    case ErrorCode::CorruptData:
        return "CorruptData";
    case ErrorCode::PermissionDenied:
        return "PermissionDenied";
    }
    return "Unknown";
}

} // namespace rocks
