#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 쿠킹 형상의 형식 식별이다(Docs/Design/PhysicsModule 7.1.30절 PH6e3a, 계획 16.4절 cook — PC05).
// 쿠킹한 물리 라이브러리 직렬화 byte가 어떤 라이브러리 판·쿠킹 규칙·좌표 변환·설정으로 만들어졌는지
// 담는다. 실행 파일은 자기 값(Physics CurrentCookedShapeFormat)과 하나라도 다르면 그 byte를 쓰지
// 않는다(거부 — 개발 구성은 원천이 있으면 원인 Warning 뒤 실행 중 만들기).
//
// 사용 예(쿠커 — 쿠킹 API가 채운다):
//   CookedShape cooked(allocator);
//   if (auto made = CookConvexShape(points, settings, cooked); !made) { ... }
//   mesh.cookedFormat = cooked.format;   // 쿠킹 패키지 속성(PH6e3b)
ROCKS_STRUCT()
struct CookedShapeFormat {
    ROCKS_GENERATED_BODY()

    // 물리 라이브러리 판과 직렬화에 영향을 주는 build 기능 bit다(Jolt JPH_VERSION_ID).
    ROCKS_PROPERTY() uint64 libraryVersion = 0;
    // 라이브러리 원본 commit의 앞 64 bit다.
    ROCKS_PROPERTY() uint64 libraryCommit = 0;
    // Rocks 수정(patch) 판이다.
    ROCKS_PROPERTY() uint32 libraryPatch = 0;
    // 어댑터 쿠킹 schema 판이다(직렬화 대상·라이브러리 형상 설정·byte 배치).
    ROCKS_PROPERTY() uint32 schema = 0;
    // 축 사상 판이다(Rocks 축 → 라이브러리 축).
    ROCKS_PROPERTY() uint32 axisMapping = 0;
    // 단위 변환 판이다(cm → 라이브러리 길이 단위).
    ROCKS_PROPERTY() uint32 unitConversion = 0;
    // cook parameter: hull convex radius를 정하는 margin 설정이다(PhysicsSettings
    // collisionMarginFraction·collisionMarginMax — bit 값으로 비교한다).
    ROCKS_PROPERTY() float collisionMarginFraction = 0.0f;
    ROCKS_PROPERTY() float collisionMarginMax = 0.0f;
};

} // namespace rocks
