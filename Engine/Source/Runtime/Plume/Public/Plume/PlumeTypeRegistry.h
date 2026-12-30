#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeStructOptions.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeLayout.h>

namespace rocks {

// enum 값 하나다. hidden은 편집기 목록·분기 경우에서 빼는 값이다(UE UMETA(Hidden) — 값은
// 그대로 유효하다). 등록할 때는 호출자 문자열을 가리키고, 조회 결과는 등록표가 가진 사본을
// 가리킨다.
struct PlumeEnumValue {
    StringView name;
    int32 value = 0;
    bool hidden = false;
};

// struct 성분 하나다. 타입은 Numeric·Enum·이미 등록한 Struct만 된다.
struct PlumeStructMember {
    StringView name;
    PlumeTypeId type;
};

// Plume 타입 등록표다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.1·5.8.1절, UE
// FNiagaraTypeRegistry). 프로세스에 하나이고 등록한 타입은 프로세스 끝까지 남는다.
//
// 사용 예:
//   const PlumeStructMember members[] = {{"Position", PlumeTypes::Position},
//                                        {"Normal", PlumeTypes::Vec3}};
//   auto hit = PlumeTypeRegistry::RegisterStruct("HitEvent", members);
//   if (!hit) { /* InvalidArgument·AlreadyExists·CapacityExceeded·OutOfMemory */ }
//   const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(hit.Value()); // float 성분 6개
//
// 스레드: 등록은 어느 스레드에서든 된다(내부 mutex). 조회(Layout·Name·EnumValues·StructMembers)는
// 잠그지 않으며 등록과 동시에 해도 된다. 조회 결과(포인터·Span·StringView)는 프로세스 끝까지
// 유효하다.
class ROCKS_PLUME_API PlumeTypeRegistry {
public:
    PlumeTypeRegistry() = delete;

    // 사용자 enum을 등록한다. 값은 하나 이상이고 값 이름은 서로 달라야 한다(비교는 ASCII 대소문자
    // 무시). 같은 이름이 같은 정의로 이미 있으면 그 번호를 돌려준다.
    // 오류: InvalidArgument(빈 이름·값 없음·값 이름 중복), AlreadyExists(내장 타입 이름이거나 같은
    // 이름의 다른 정의), CapacityExceeded(사용자 타입 MaxUserTypes 초과), OutOfMemory.
    static Result<PlumeTypeId> RegisterEnum(StringView name,
                                            Span<const PlumeEnumValue> values) noexcept;

    // 사용자 단순 struct를 등록한다. 성분은 하나 이상이고 이름이 서로 달라야 하며, 타입은
    // Numeric·Enum·Struct만 된다. 값 layout은 성분을 선언 순서로 자연 정렬해 놓고 크기를 4의
    // 배수로 올린다. 성분 struct는 펼친다. 같은 이름이 같은 정의로 이미 있으면 그 번호를 돌려준다
    // (값·성분 이름 비교도 ASCII 대소문자 무시, options도 같아야 한다). position 성분은 시뮬레이션
    // 공간 float 3개로 펼치며 저장소의 LWC tile 재계산 대상이 아니다(데이터셋 position 속성과 같다
    // — 5.8.1절). options는 PlumeStructOptions(clearEachFrame 등)다.
    // 오류: InvalidArgument(빈 이름·성분 없음·이름 중복·금지 성분 타입·값 크기 65535 byte 초과),
    // AlreadyExists(options만 다른 재등록 포함), CapacityExceeded, OutOfMemory.
    static Result<PlumeTypeId> RegisterStruct(StringView name,
                                              Span<const PlumeStructMember> members,
                                              PlumeStructOptions options = {}) noexcept;

    // 데이터 포트 타입을 등록한다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md
    // 9.7.3절). layout은 typeClass DataPort·값 byte 0이다. 포트 클래스 서술·검사는
    // PlumePortRegistry::Register가 맡고 이 함수는 그 안에서만 부른다(같은 class의 재등록은
    // PlumePortRegistry가 먼저 거른다).
    // 오류: InvalidArgument(빈 이름), AlreadyExists(같은 이름의 타입이 이미 있음 — 포트 타입 포함,
    // ASCII 대소문자 무시), CapacityExceeded, OutOfMemory.
    static Result<PlumeTypeId> RegisterDataPort(StringView name) noexcept;

    // 이름으로 찾는다(ASCII 대소문자 무시). 엔진 타입(PlumeEngineTypes.h·PlumeLibraryEnums.h)은
    // 처음 찾을 때 RegisterPlumeEngineTypes로 한꺼번에 등록한다.
    // 오류: NotFound, 엔진 타입 등록 오류(OutOfMemory·CapacityExceeded·AlreadyExists — 같은
    // 이름의 다른 사용자 정의가 먼저 있음).
    static Result<PlumeTypeId> Find(StringView name) noexcept;

    // 타입의 layout이다. 등록되지 않은 번호면 nullptr다.
    static const PlumeTypeLayout* Layout(PlumeTypeId type) noexcept;

    // 타입 이름이다. 등록되지 않은 번호면 빈 문자열이다.
    static StringView Name(PlumeTypeId type) noexcept;

    // enum 값 목록이다(enum이 아니면 빈 Span).
    static Span<const PlumeEnumValue> EnumValues(PlumeTypeId type) noexcept;

    // struct 성분 목록이다(사용자 struct가 아니면 빈 Span).
    static Span<const PlumeStructMember> StructMembers(PlumeTypeId type) noexcept;

    // clearEachFrame으로 등록한 struct인가(PlumeStructOptions — 그 밖의 타입·등록되지 않은
    // 번호는 거짓). 컴파일러가 갱신 단계 입력 읽기에서 본다.
    static bool ClearsEachFrame(PlumeTypeId type) noexcept;
};

} // namespace rocks
