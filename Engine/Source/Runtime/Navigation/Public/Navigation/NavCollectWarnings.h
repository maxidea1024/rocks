#pragma once

#include <Core/Containers/HashSet.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// navigation 수집 Warning의 종류다(같은 대상의 다른 종류 문제는 따로 알린다).
enum class NavCollectWarningKind : uint8 {
    // 형상 원소(삼각형)를 건너뜀.
    Geometry,
    // area modifier(장애물·modifier volume·원소 modifier)를 건너뜀. nav 관여 컴포넌트 수집 거부도
    // 여기다.
    Modifier,
    // nav 관여 컴포넌트가 주인 Primitive·충돌 원소 하나를 건너뜀(Docs/Design/Navigation 2.7.1절).
    OwnerElement,
    // nav 관여 컴포넌트가 모양 원천을 찾지 못함(spline modifier의 spline — 2.7.1절).
    Source,
};

// navigation 수집 Warning을 남긴 (대상 컴포넌트, 종류) 집합이다(Docs/Design/Navigation 4.10절
// NV4a3b — 증분 빌드는 같은 대상을 자주 다시 모으므로 대상·종류마다 처음 한 번만 남긴다).
// CollectNavElements에 넘기면 그 수집의 대상별 Warning을 거른다. subsystem은 전체 빌드마다 비워
// 고쳤다 다시 깨진 문제를 다시 알린다. 집합은 NavigationAllocator를 쓴다.
//
// 사용 예:
//   NavCollectWarnings warnings;
//   (void)CollectNavElements(world, physics, areas, handles, geometry, &warnings);
//
// 스레드: 한 스레드 전용이다(수집과 같은 게임 스레드).
class ROCKS_NAVIGATION_API NavCollectWarnings {
public:
    NavCollectWarnings() noexcept;

    // target의 kind Warning을 남길지다: 처음이면 기록하고 참, 이미 남겼으면 거짓이다. 기록에
    // 실패하면(할당 실패) 참이다(Warning을 잃지 않는다 — 다음에도 남을 수 있다).
    bool MarkWarned(ObjectHandle target, NavCollectWarningKind kind) noexcept;

    // target의 kind Warning을 이미 남겼는지다.
    bool HasWarned(ObjectHandle target, NavCollectWarningKind kind) const noexcept;

    // 기록을 모두 지운다(World가 바뀔 때·전체 빌드마다).
    void Clear() noexcept;

private:
    HashSet<ObjectHandle>& SetOf(NavCollectWarningKind kind) noexcept;
    const HashSet<ObjectHandle>& SetOf(NavCollectWarningKind kind) const noexcept;

    HashSet<ObjectHandle> warnedGeometry_;
    HashSet<ObjectHandle> warnedModifier_;
    HashSet<ObjectHandle> warnedOwnerElement_;
    HashSet<ObjectHandle> warnedSource_;
};

} // namespace rocks
