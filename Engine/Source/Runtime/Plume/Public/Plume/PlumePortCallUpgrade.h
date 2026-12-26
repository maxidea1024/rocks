#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/NamePool.h>
#include <Plume/PlumePortPinRename.h>
#include <Plume/PlumePortSpecifierValue.h>

namespace rocks {

// 포트 함수 판 올림 하나의 편집 자리다(Docs/Design/Plume/09-DataPorts/
// 09.7-Pu8aPortFoundation.ko.md 9.7.4절, UE UpgradeFunctionCall이 고치는 서명). 갱신 함수는
// renames에 바뀐 핀 이름을 더하고 specifiers를 고쳐 쓴다(새 Name은 names로 만든다). 수명: 갱신 함수
// 호출 동안만 유효하다.
struct PlumePortCallUpgrade {
    PlumePortCallUpgrade(Allocator& allocator, Array<PlumePortSpecifierValue>& nodeSpecifiers,
                         NamePool& namePool) noexcept
        : renames(allocator), specifiers(nodeSpecifiers), names(namePool) {
    }

    Array<PlumePortPinRename> renames;
    Array<PlumePortSpecifierValue>& specifiers;
    NamePool& names;
};

} // namespace rocks
