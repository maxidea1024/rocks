#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 이름 구성 요소 규칙 검사와 대소문자 무시 비교 키다(Docs/Design/AssetSystem 4.2절,
// Docs/Design/ObjectFoundations.ko.md 1.1절). 객체 이름(ObjectRegistry의 Outer 아래 이름)과 A2 논리
// 경로의 구성 요소가 같은 규칙을 쓴다.
//
// 언제 쓰나: 사람이 입력한 이름을 Registry·경로에 넣기 전에 검사할 때, 같은 이름 공간 안의 유일성을
// 대소문자·정규화 형태와 무관하게 비교할 때. 검사·키 함수는 정규화하지 않는다 — 비 NFC 입력은
// 거부하고 정규화는 입력 계층(경로 정책·명령행)이 한다. 아무 이름을 규칙에 맞게 고치는
// AppendCleanNameComponent만 NFC로 정규화한다(입력 계층 도우미다).
//
// 규칙: UTF-8 NFC, 1–64 byte, 허용 문자는 General_Category L*·N*·M*와 '_'·'-'(첫 문자는 L*·N*),
// Default_Ignorable_Code_Point 거부(L*·M*이어도), Windows 예약 이름(대소문자 무시 CON PRN AUX NUL
// COM0–9 LPT0–9 COM¹²³ LPT¹²³) 거부. 따라서 '.'·'/'·공백은 들어갈 수 없다.
namespace rocks {

// 이름 구성 요소의 byte 상한이다.
inline constexpr usize MaxNameComponentBytes = 64;

// ValidateNameComponent가 거부한 사유다.
enum class NameComponentError : uint8 {
    None,              // 위반 없음(성공 또는 할당 실패)
    Empty,             // 빈 문자열
    TooLong,           // 64 byte 초과
    NotNfc,            // NFC가 아니다(분해형 등)
    InvalidFirst,      // 첫 문자가 L*·N*가 아니다
    InvalidCharacter,  // 허용하지 않는 문자 또는 잘못된 UTF-8
    DefaultIgnorable,  // Default_Ignorable_Code_Point(보이지 않는 문자)
    ReservedDeviceName // Windows 예약 장치 이름
};

// component가 이름 구성 요소 규칙을 지키는지 검사한다. 할당 없는 검사(길이·UTF-8·문자·예약 이름)를
// 먼저 하고 마지막에 NFC를 본다. ASCII만으로 된 이름은 NFC 검사도 할당하지 않으며, 비ASCII 이름도
// NFC 빠른 검사로 판정되면 할당하지 않는다(애매한 결합 문자 구간과, offset을 받을 때의 NotNfc 위치
// 계산만 scratch로 정규화한다).
//
// 인자:
// - component: 검사할 UTF-8 byte 열(호출 동안만 빌린다).
// - scratch: NFC 판정·위치 계산의 임시 저장소. 반환 전에 모두 돌려준다.
// - reason: null이 아니면 결과 사유를 쓴다(성공·할당 실패는 None).
// - offset: null이 아니면 위반 위치(byte)를 쓴다(TooLong은 64, NotNfc는 정규화 결과와 처음 달라지는
//   code point 시작, 잘못된 UTF-8은 유효한 앞부분의 길이, 예약 이름은 0, 성공·할당 실패는 0).
//   null이면 NotNfc 위치를 계산하지 않는다(그 정규화 할당도 없다).
//
// 반환: 규칙 위반은 InvalidArgument, NFC 판정 scratch 할당 실패는 그 오류(OutOfMemory 등)다.
//
// 사용 예:
//   NameComponentError reason{};
//   usize offset = 0;
//   if (auto valid = ValidateNameComponent(name, scratch, &reason, &offset); !valid) {
//       // 도구 계층이 reason·offset으로 InvalidPath 진단을 만든다
//   }
ROCKS_CORE_API Result<void> ValidateNameComponent(StringView component, Allocator& scratch,
                                                  NameComponentError* reason = nullptr,
                                                  usize* offset = nullptr) noexcept;

// 이름 구성 요소의 대소문자 무시 비교 키를 out 뒤에 붙인다. 키는 TryMakeCaselessKey와 같다
// (NFC(simple case folding(NFD(x))) — Core/Text/Unicode.h). ASCII만으로 된 이름은 ASCII 소문자화로
// 같은 키를 할당 없이 만든다(out의 용량이 모자랄 때만 out이 늘어난다). 비ASCII 이름은 결합 문자가
// 길게 이어질 때만 정규화 임시 저장소를 out의 allocator로 할당한다.
//
// component는 ValidateNameComponent를 통과한 이름이어야 한다(그 밖의 입력은 TryMakeCaselessKey 규칙
// 대로 잘못된 UTF-8이면 InvalidArgument다). 빈 이름의 키는 빈 문자열이다. 실패하면 out은 호출 전
// 내용 그대로이고, 할당 실패는 그 오류(OutOfMemory 등)다.
//
// 사용 예:
//   StringBuilder<128> key(allocator);
//   if (auto made = TryMakeNameComponentKey(name, key); !made) {
//       return made;
//   }
//   // "Body"·"BODY"·"body"는 같은 키 "body"다.
ROCKS_CORE_API Result<void> TryMakeNameComponentKey(StringView component,
                                                    StringBuilderBase& out) noexcept;

// 이름 경로(`/Game/Props/Door` — '/'로 시작하고 '/'로 나눈 이름 구성 요소들)를 검사하고 대소문자
// 무시 비교 키를 key 뒤에 붙인다. 키는 구성 요소마다 '/'와 TryMakeNameComponentKey다. 에셋 경로의
// 런타임 조회(AssetRuntime)와 Sparks 컴파일 대조가 같은 키로 판정하게 하는 공용
// 규칙이다(Docs/Design/ ScriptRuntime/25-EI4-Plan.ko.md 29.34절 c5-D2). byte 상한·구성 요소 수 같은
// 쓰임새의 규칙은 부르는 쪽이 본다.
//
// 인자:
// - path: 검사할 경로(호출 동안만 빌린다).
// - scratch: 구성 요소 검사(ValidateNameComponent)의 임시 저장소.
// - key: 키를 붙일 곳(비ASCII 정규화 임시 저장소도 key의 allocator로 할당한다).
//
// 반환: 구성 요소 수. 오류: 빈 경로·'/'로 시작하지 않음·빈 구성 요소·구성 요소 규칙 위반은
// InvalidArgument, 할당 실패는 그 오류다. 실패하면 key의 내용은 정해지지 않는다.
//
// 사용 예:
//   StringBuilder<128> key(allocator);
//   auto components = TryMakeNamePathKey("/Game/Props/Door", allocator, key);
//   // 성공이면 components.Value() == 3, key.View() == "/game/props/door"
ROCKS_CORE_API Result<usize> TryMakeNamePathKey(StringView path, Allocator& scratch,
                                                StringBuilderBase& key) noexcept;

// 아무 UTF-8 이름(파일 이름 줄기·다른 엔진의 경로 구성 요소)을 이름 구성 요소 규칙의 문자에 맞게
// 고쳐 out 뒤에 붙인다(UE ObjectTools::SanitizeObjectName에 해당 — Docs/Design/RocksStrata 23.3절,
// UnrealExchange 9.1절). 순서: NFC 정규화 → 받지 않는 code point(Default_Ignorable 포함)를 '_'로 →
// 정리한 첫 문자가 L*·N*가 아니면 prefix를 앞에 → Windows 예약 이름이면 prefix를 앞에 → 다시 NFC
// (prefix 뒤 결합 문자가 합성될 수 있다). 빈 입력은 prefix만이다. 길이는 자르지 않는다 — 64 byte를
// 넘을 수 있으므로 호출자가 자르거나(code point 경계) 해시 접미를 붙인다.
//
// 인자:
// - original: 고칠 이름(호출 동안만 빌린다). 잘못된 UTF-8은 InvalidArgument다.
// - prefix: 앞에 붙일 이름이다. 그 자체로 이름 구성 요소 규칙을 지켜야 한다(아니면
//   InvalidArgument).
// - out: 결과를 붙일 곳(임시 저장소도 out의 allocator로 할당한다). 실패하면 호출 전 내용 그대로다.
//
// 반환: 문자 바꾸기·prefix 붙이기를 했으면 참, 아니면 거짓(NFC 정규화만으로 byte가 달라진 것은
// 거짓 — 같은 이름의 다른 표기다). 할당 실패는 그 오류다.
//
// 사용 예:
//   StringBuilder<64> name(allocator);
//   auto cleaned = AppendCleanNameComponent("My Rock.v2", "Asset", name);   // "My_Rock_v2", 참
//   (void)AppendCleanNameComponent("_Shared", "U", other);                // "U_Shared", 참
ROCKS_CORE_API Result<bool> AppendCleanNameComponent(StringView original, StringView prefix,
                                                     StringBuilderBase& out) noexcept;

} // namespace rocks
