#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

class TypeRegistry;

// 데이터 포트 클래스 등록표다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md
// 9.7.3절). 포트 클래스마다 Plume 타입(PlumeTypeRegistry 사용자 타입 — typeClass DataPort)을 하나
// 만들고 서술을 쥔다. 컴파일러·편집기는 포트 객체 없이 타입으로 서명을 찾는다(PUD243).
//
// 사용 예(모듈 타입 등록 뒤):
//   auto type = PlumePortRegistry::Register(types, CurvePort::Describe());
//   if (!type) { return Result<void>::Failure(type.Error()); }
//   const PlumePortFunction* sample = PlumePortRegistry::FindFunction(type.Value(), "SampleCurve");
//
// 스레드: Register는 게임 스레드(모듈 시작)에서, 찾기는 어느 스레드에서도 된다. 찾기는 게시된 서술
// 전부를 보거나 아무것도 보지 않는다. 등록은 프로세스 끝까지 남는다(지우지 않는다).
class ROCKS_PLUME_API PlumePortRegistry {
public:
    // 포트 클래스를 등록하고 그 Plume 타입을 돌려준다. types로 desc.objectType의 lease를 얻어
    // 클래스를 검사한다. 타입 이름은 리플렉션 클래스 이름이다(namespace 뺌 — "CurvePort"). 같은
    // 서술(같은 objectType·functions 주소·크기·멤버 핀·대상·upgrade·인스턴스 데이터 크기·실행
    // bit·class flag·문제 종류 테이블 주소·크기·수집 함수)을 다시 주면 같은 타입이다. 오류(Error
    // 로그 한 줄 — 포트·함수·인자 이름): InvalidArgument(9.7.3절 검사, 인스턴스 데이터 크기
    // 상한·모르는 실행 bit — 9.10.2절, 문제 종류 검사 —
    // 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.2절: kind 겹침·빈 키·테이블과 수집 함수 한쪽만),
    // AlreadyExists(같은 objectType의 다른 서술, 타입 이름이 포트가 아닌 타입),
    // CapacityExceeded(포트 수·사용자 타입 상한), OutOfMemory, types 조회 오류(ShuttingDown 등).
    static Result<PlumeTypeId> Register(TypeRegistry& types,
                                        const PlumePortClassDesc& desc) noexcept;

    // Plume 타입의 서술이다. 포트 타입이 아니면 null이다. 수명: 프로세스 끝까지.
    static const PlumePortClassDesc* Find(PlumeTypeId type) noexcept;

    // 리플렉션 클래스의 Plume 타입이다. 등록 안 했으면 NotFound다.
    static Result<PlumeTypeId> FindByObjectType(TypeId objectType) noexcept;

    // 서술 안 함수(대소문자 구별)다. 포트 타입이 아니거나 함수가 없으면 null이다.
    static const PlumePortFunction* FindFunction(PlumeTypeId type, StringView function) noexcept;

    // 서술의 문제 종류(PlumePortIssue::kind)다. 포트 타입이 아니거나 종류가 없으면 null이다.
    // 수명: 프로세스 끝까지.
    static const PlumePortIssueKindDesc* FindIssueKind(PlumeTypeId type, uint32 kind) noexcept;

    // 게시된 포트 클래스 수다(09.23-Pu8hExternalPortAndIssues.ko.md 9.23.5절 — golden 목록 시험이
    // 훑는다). 게시는 더하기만 하므로 읽은 수 안의 차례는 바뀌지 않는다. Plume 엔진 포트는 첫
    // FindByObjectType(엔진 포트 class) 때, 다른 모듈의 포트는 그 모듈의 등록(EnginePlume은
    // RegisterEnginePlumePorts·모듈 시작) 때 게시된다.
    //
    // 사용 예:
    //   for (uint32 index = 0; index < PlumePortRegistry::PublishedCount(); ++index) {
    //       StringView name = PlumeTypeRegistry::Name(PlumePortRegistry::PublishedTypeAt(index));
    //   }
    static uint32 PublishedCount() noexcept;

    // 게시 차례 index의 Plume 타입이다. index가 PublishedCount() 이상이면 무효 타입(IsValid 거짓)
    // 이다.
    static PlumeTypeId PublishedTypeAt(uint32 index) noexcept;
};

// 등록표가 받는 포트 클래스 수 상한이다(넘으면 Register가 CapacityExceeded).
inline constexpr uint32 PlumeMaxPortClasses = 1024;

// 포트 함수 하나의 펼친 입력·출력 성분 수 상한이다(PlumeVm 외부 함수 입출력 수가 uint8).
inline constexpr uint32 PlumeMaxPortFunctionComponents = 255;

} // namespace rocks
