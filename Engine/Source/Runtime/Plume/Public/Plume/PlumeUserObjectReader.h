#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeSimUserParameter.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumeUserObjectBinding.h>
#include <Plume/PlumeUserObjectValue.h>

namespace rocks {

class PlumeParameterStore;

// 렌더러 binding이 가리키는 User 객체 매개변수(메시·머티리얼)를 읽는다(UE 렌더러의
// UNiagaraUserParameterBinding·FNiagaraParameterBinding 객체 읽기 — Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.5절). Build가 시스템 User 선언으로 원소마다 이름을 정하고,
// 인스턴스는 저장소 번호를 풀어 두고 Read로 handle을 읽는다. Mesh 렌더러와 PU6c Sprite 머티리얼
// binding이 같이 쓴다.
//
// 사용 예:
//   PlumeUserObjectReader reader(allocator);
//   if (auto built = reader.Build(bindings, settings.userParameters, "Sky.Sparks"); !built) {
//       return built;
//   }
//   Array<int32> indices(allocator); // reader.Count()개
//   reader.ResolveUsers(instance.Users(), indices.View()); // 저장소 LayoutVersion이 바뀌면 다시
//   const ObjectHandle mesh = reader.Read(&instance.Users(), indices.View(), 0);
//
// 수명: bindings·users를 가리키지 않는다(이름·타입을 복사). 스레드: 한 스레드에서 쓴다.
class ROCKS_PLUME_API PlumeUserObjectReader {
public:
    explicit PlumeUserObjectReader(Allocator& allocator) noexcept;

    // bindings 원소마다 User 선언(이름 ASCII 대소문자 무시, 타입 같음)을 찾는다. 이름이 비면 없음
    // (경고 없음)이고, 이름이 있는데 선언이 없거나 타입이 다르면 Warning 한 번 뒤 없음이다(PUD236).
    // label은 경고에 쓰는 사용처 이름이다(예: "Sky.Sparks"). 다시 부르면 앞 결과를 지운다.
    //
    // 오류: OutOfMemory. 오류면 원소가 0개인 상태로 돌아간다.
    Result<void> Build(Span<const PlumeUserObjectBinding> bindings,
                       Span<const PlumeSimUserParameter> users, StringView label) noexcept;

    // 위와 같은 규칙으로 인스턴스 User 저장소의 선언(이름·타입)을 본다(Docs/Design/Plume/
    // 09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.4절 — 묶음 생성 뒤의 포트가 쓴다).
    // 오류: OutOfMemory. 오류면 원소가 0개인 상태로 돌아간다.
    Result<void> Build(Span<const PlumeUserObjectBinding> bindings,
                       const PlumeParameterStore& users, StringView label) noexcept;

    // 원소마다 users 저장소 번호를 indices에 둔다(이름·타입이 같은 것, 없으면 −1). 인스턴스 User
    // 저장소의 LayoutVersion()이 바뀌면 다시 부른다. indices 크기가 Count()와 다르면 Fatal(호출자
    // 계약).
    void ResolveUsers(const PlumeParameterStore& users, Span<int32> indices) const noexcept;

    // 원소 element의 객체 handle이다. users가 null이거나 번호 −1·범위 밖·타입이 다르거나 값의
    // 공간이 binding 공간과 다르면 빈 handle이다. indices 크기가 Count()와 다르거나 element가 범위
    // 밖이면 Fatal(호출자 계약).
    ObjectHandle Read(const PlumeParameterStore* users, Span<const int32> indices,
                      usize element) const noexcept;

    // Read와 같고, 공간이 어긋난 값을 wrongSpace·stored로 알린다(읽는 쪽이 경고한다 — Docs/Design/
    // Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.4절, PUD314).
    PlumeUserObjectValue ReadValue(const PlumeParameterStore* users, Span<const int32> indices,
                                   usize element) const noexcept;

    // 원소가 찾은 User 이름이다(찾지 못했거나 비었으면 빈 view — 경고 문구에 쓴다). 다음 Build나
    // 이동 전까지만 유효하다. element가 범위 밖이면 Fatal.
    StringView NameAt(usize element) const noexcept;

    usize Count() const noexcept {
        return types_.Size();
    }

private:
    // 선언 찾기가 다른 두 Build의 본체다(find는 이름의 선언 이름·타입을 내거나 거짓).
    template <class Find>
    Result<void> BuildWith(Span<const PlumeUserObjectBinding> bindings, StringView label,
                           Find&& find) noexcept;

    Array<String> names_;
    Array<PlumeTypeId> types_;
    Array<PlumeObjectSpace> spaces_;
};

} // namespace rocks
