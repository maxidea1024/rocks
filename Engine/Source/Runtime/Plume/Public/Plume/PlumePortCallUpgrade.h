#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumePortPinRename.h>
#include <Plume/PlumePortSpecifierValue.h>

namespace rocks {

// 포트 함수 판 올림 하나의 편집 자리다(Docs/Design/Plume/09-DataPorts/
// 09.7-Pu8aPortFoundation.ko.md 9.7.4절, UE UpgradeFunctionCall이 고치는 서명). 갱신 함수는
// renames에 바뀐 핀 이름을 더하고 specifiers를 고쳐 쓴다(새 Name은 names로 만든다).
//
// 함수 이름이 바뀌면 renamedTo에 새 이름을 둔다(9.13.4절). 빈 값은 이름 그대로다. 새 이름은
// 서술 테이블의 정적 글이어야 하고 그 함수의 판이 노드 판보다 높아야 한다(아니면
// PlumeUpgradePortCalls가 InvalidArgument). 서술에서 찾지 못한 함수 이름(옛 이름)으로도 갱신 함수가
// 불린다.
//
// 사용 예(갱신 함수 안):
//   if (from < 1 && function == "GetNum") { edit.renamedTo = "Length"; return true; }
//
// 수명: 갱신 함수 호출 동안만 유효하다.
struct PlumePortCallUpgrade {
    PlumePortCallUpgrade(Allocator& allocator, Array<PlumePortSpecifierValue>& nodeSpecifiers,
                         NamePool& namePool) noexcept
        : renames(allocator), specifiers(nodeSpecifiers), names(namePool) {
    }

    Array<PlumePortPinRename> renames;
    Array<PlumePortSpecifierValue>& specifiers;
    NamePool& names;
    StringView renamedTo;
};

} // namespace rocks
