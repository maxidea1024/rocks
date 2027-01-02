#pragma once

#include <Base/Types.h>

namespace rocks {

// 시스템 override 매개변수 컬렉션 인스턴스 검사의 문제 종류다(Docs/Design/Plume/
// 12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md 12.12.10절). Empty·NotRead는 경고(그
// 원소를 건너뛴다), 나머지는 오류다. 값은 쿠킹 진단의 detail·setting이다(바꾸지 않는다).
enum class PlumeCollectionOverrideIssueKind : uint8 {
    None = 0,
    // 빈 원소(경고).
    Empty = 1,
    // 시스템이 읽지 않는 컬렉션의 인스턴스(경고).
    NotRead = 2,
    // 인스턴스의 collection이 null(오류).
    NoCollection = 3,
    // 같은 컬렉션의 override가 둘 이상(오류 — UE는 첫 것을 고른다).
    Duplicate = 4,
    // 인스턴스가 자기 패키지의 에셋이 아니다(컬렉션 패키지 안 기본 인스턴스 등 — 오류, World 사본을
    // 인스턴스 AssetId로 찾는다).
    NotAsset = 5,
};

// 문제 하나다: 종류와 override 목록 안 번호.
struct PlumeCollectionOverrideIssue {
    PlumeCollectionOverrideIssueKind kind = PlumeCollectionOverrideIssueKind::None;
    uint32 index = 0;
};

} // namespace rocks
