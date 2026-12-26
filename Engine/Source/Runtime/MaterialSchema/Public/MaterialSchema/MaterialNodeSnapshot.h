#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialNodeGroup.h>

namespace rocks::material {

// 어느 한 때의 등록 노드 전부다(Docs/Design/Terrain 14.6.1절). 만든 뒤 바뀌지 않으므로 여러
// 스레드가 함께 읽는다. 첫 묶음은 늘 엔진 노드(BuiltinMaterialNodeGroups)이고 나머지는 등록
// 순서다. MaterialNodeLibrary::Current가 만든다.
//
// 수명: 묶음마다 lease 사본을 쥐므로 스냅숏이 사는 동안 등록한 모듈의 정의와 코드가 내려가지
// 않는다. 등록이 바뀐 뒤 오래 쥐고 있으면 모듈 내리기가 끝나지 않는다.
class ROCKS_MATERIALSCHEMA_API MaterialNodeSnapshot {
public:
    MaterialNodeSnapshot(Allocator& allocator, uint64 revision) noexcept;

    MaterialNodeSnapshot(const MaterialNodeSnapshot&) = delete;
    MaterialNodeSnapshot& operator=(const MaterialNodeSnapshot&) = delete;

    // 이 스냅숏을 만들 때의 라이브러리 번호다. 번호가 같으면 묶음도 같다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    Span<const MaterialNodeGroup> Groups() const noexcept {
        return groups_.View();
    }

    // 엔진 노드가 아닌 묶음이다(등록 순서).
    Span<const MaterialNodeGroup> RegisteredGroups() const noexcept {
        return groups_.View().Mid(1);
    }

    // 종류 이름의 정의다(ASCII 대소문자를 구분하지 않는다 — NamePool 비교 규칙). 없으면 null이다.
    const MaterialNodeDefinition* Find(StringView type) const noexcept;

    // 등록한 묶음(엔진 노드 제외)에 있는 종류 type의 사용자 출력이다. 없으면 null이다. 번역 키와
    // 설정 키가 출력 정의를 쓸 때 부른다.
    const MaterialCustomOutputKind* FindRegisteredCustomOutput(StringView type) const noexcept;

private:
    friend class MaterialNodeLibrary;

    uint64 revision_;
    Array<MaterialNodeGroup> groups_;
};

} // namespace rocks::material
