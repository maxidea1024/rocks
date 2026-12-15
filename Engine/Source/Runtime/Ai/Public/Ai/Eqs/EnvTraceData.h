#pragma once

#include <Ai/Eqs/EnvQueryTraceTypes.h>
#include <Base/Compiler.h>
#include <Collision/CollisionTypes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks {

// EQS 생성기·시험의 trace·투영 설정이다(UE FEnvTraceData — Docs/Design/AiRuntime 12.2절).
// traceMode가 방식을 고르고, Navigation은 navmesh raycast·투영, Geometry는 물리 trace(모양
// traceShape, 크기 extent), None은 하지 않는다. 투영은 점 위 projectUp에서 아래 projectDown까지
// 본다.
//
// 사용 예(노드 생성자):
//   projectionData.traceMode = EnvQueryTrace::GeometryByChannel;
//   projectionData.traceChannel = CollisionChannel::WorldStatic;
//   projectionData.postProjectionVerticalOffset = 20.0f;
//
// 수명: filter 배열은 소유 노드의 allocator로 잡는다.
ROCKS_STRUCT()
struct ROCKS_AI_API EnvTraceData {
    ROCKS_GENERATED_BODY()

    // UE FEnvTraceData 생성자 기본값이다.
    static constexpr float DefaultProjectDistance = 1024.0f;
    static constexpr float DefaultExtent = 10.0f;

    explicit EnvTraceData(Allocator& allocator) noexcept : navigationFilter(allocator) {
    }

    // 물리 trace만 고르게 한다(UE SetGeometryOnly — GeometryByChannel, 끄기 없음).
    void SetGeometryOnly() noexcept;
    // navmesh만 고르게 한다(UE SetNavmeshOnly — Navigation, 끄기 없음).
    void SetNavmeshOnly() noexcept;

    // 참이면 navigationFilter를 쓰고, 거짓이면 navmesh 기본 filter다(UE NavigationFilter None).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "Use the navigation filter below.")
    bool useNavigationFilter = false;
    // navmesh trace·투영 filter다(UE NavigationFilter).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "Navigation filter for tracing.")
    NavQueryFilter navigationFilter;
    // 점 아래로 찾는 거리(cm)다(UE ProjectDown).
    ROCKS_PROPERTY(Edit, Category = "Trace", Min = 0, Help = "Search height below the point.")
    float projectDown = DefaultProjectDistance;
    // 점 위로 찾는 거리(cm)다(UE ProjectUp).
    ROCKS_PROPERTY(Edit, Category = "Trace", Min = 0, Help = "Search height above the point.")
    float projectUp = DefaultProjectDistance;
    // 모양 X 크기(cm — 구·캡슐 반경, 상자 반 크기, 투영 수평 범위)다(UE ExtentX).
    ROCKS_PROPERTY(Edit, Category = "Trace", Min = 0, Help = "Shape parameter for the trace.")
    float extentX = DefaultExtent;
    // 모양 Y 크기(cm — 상자 반 크기)다(UE ExtentY).
    ROCKS_PROPERTY(Edit, Category = "Trace", Min = 0, Help = "Shape parameter for the trace.")
    float extentY = DefaultExtent;
    // 모양 Z 크기(cm — 캡슐 반 높이, 상자 반 크기)다(UE ExtentZ).
    ROCKS_PROPERTY(Edit, Category = "Trace", Min = 0, Help = "Shape parameter for the trace.")
    float extentZ = DefaultExtent;
    // 투영한 점 Z에 더하는 값(cm)이다(UE PostProjectionVerticalOffset).
    ROCKS_PROPERTY(Edit, Category = "Trace",
                   Help = "Value added to the projected location's height.")
    float postProjectionVerticalOffset = 0.0f;
    // 물리 trace 채널이다(UE TraceChannel — 기본 Visibility).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "Geometry trace channel.")
    CollisionChannel traceChannel = CollisionChannel::Visibility;
    // 물리 trace profile 이름이다(UE TraceProfileName — GeometryByProfile).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "Geometry trace profile.")
    Name traceProfileName;
    // 물리 trace 모양이다(UE TraceShape).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "Shape used for geometry tracing.")
    EnvTraceShape traceShape = EnvTraceShape::Line;
    // trace 방식이다(UE TraceMode).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "How points are traced or projected.")
    EnvQueryTrace traceMode = EnvQueryTrace::None;
    // 참이면 복잡 충돌로 trace한다(UE bTraceComplex).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "Trace against complex collision.")
    bool traceComplex = false;
    // 막는 hit만 본다(UE bOnlyBlockingHits — UE도 trace에서 읽지 않는다).
    ROCKS_PROPERTY(Edit, Category = "Trace", Help = "Look only for blocking hits.")
    bool onlyBlockingHits = true;
#if ROCKS_WITH_EDITOR_DATA
    // 편집기가 navmesh trace를 고르게 한다(UE bCanTraceOnNavMesh).
    ROCKS_PROPERTY(EditorOnly) bool canTraceOnNavMesh = true;
    // 편집기가 물리 trace를 고르게 한다(UE bCanTraceOnGeometry).
    ROCKS_PROPERTY(EditorOnly) bool canTraceOnGeometry = true;
    // 편집기가 None을 고르게 한다(UE bCanDisableTrace).
    ROCKS_PROPERTY(EditorOnly) bool canDisableTrace = true;
    // 편집기가 위·아래 투영 거리를 보인다(UE bCanProjectDown).
    ROCKS_PROPERTY(EditorOnly) bool canProjectDown = false;
#endif
};

} // namespace rocks
