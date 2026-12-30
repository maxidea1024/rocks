#pragma once

#include <Ai/Eqs/EnvQueryTraceTypes.h>
#include <Collision/CollisionTypes.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// EQS Overlap 시험의 겹침 설정이다(UE FEnvOverlapData — Docs/Design/AiRuntime 12.2절). item 위치 +
// shapeOffset에 overlapShape(크기 extent)를 놓고 overlapChannel로 겹침을 본다.
//
// 사용 예:
//   overlapData.overlapShape = EnvOverlapShape::Sphere;
//   overlapData.extentX = 50.0f;
//   overlapData.shapeOffset = Vec3d(0.0, 0.0, 60.0);
ROCKS_STRUCT()
struct ROCKS_AI_API EnvOverlapData {
    ROCKS_GENERATED_BODY()

    // UE FEnvOverlapData 기본 크기다.
    static constexpr float DefaultExtent = 10.0f;

    // 모양 X 크기(cm — 구·캡슐 반경, 상자 반 크기)다(UE ExtentX).
    ROCKS_PROPERTY(Edit, Category = "Trace", Min = 0, Help = "Shape parameter for overlap.")
    float extentX = DefaultExtent;
    // 모양 Y 크기(cm — 상자 반 크기)다(UE ExtentY).
    ROCKS_PROPERTY(Edit, Category = "Trace", Min = 0, Help = "Shape parameter for overlap.")
    float extentY = DefaultExtent;
    // 모양 Z 크기(cm — 캡슐 반 높이, 상자 반 크기)다(UE ExtentZ).
    ROCKS_PROPERTY(Edit, Category = "Trace", Min = 0, Help = "Shape parameter for overlap.")
    float extentZ = DefaultExtent;
    // item 위치에서 모양을 옮기는 값(cm)이다(UE ShapeOffset — 바닥 겹침을 피할 때).
    ROCKS_PROPERTY(Edit, Category = "Trace",
                   Help = "Offset from the item location at which to test the overlap.")
    Vec3d shapeOffset{};
    // 겹침 채널이다(UE OverlapChannel — 기본 WorldStatic).
    ROCKS_PROPERTY(Edit, Category = "Overlap", Help = "Geometry trace channel used for overlap.")
    CollisionChannel overlapChannel = CollisionChannel::WorldStatic;
    // 겹침 모양이다(UE OverlapShape).
    ROCKS_PROPERTY(Edit, Category = "Overlap", Help = "Shape used for geometry overlap.")
    EnvOverlapShape overlapShape = EnvOverlapShape::Box;
    // 막는 겹침만 본다(UE bOnlyBlockingHits).
    ROCKS_PROPERTY(Edit, Category = "Overlap", Help = "Look only for blocking hits.")
    bool onlyBlockingHits = true;
    // 참이면 복잡 충돌로 본다(UE bOverlapComplex).
    ROCKS_PROPERTY(Edit, Category = "Overlap", Help = "Overlap against complex collision.")
    bool overlapComplex = false;
    // 참이면 querier Actor의 겹침을 뺀다(UE bSkipOverlapQuerier).
    ROCKS_PROPERTY(Edit, Category = "Overlap", Help = "Skip hits on the querier.")
    bool skipOverlapQuerier = false;
};

} // namespace rocks
