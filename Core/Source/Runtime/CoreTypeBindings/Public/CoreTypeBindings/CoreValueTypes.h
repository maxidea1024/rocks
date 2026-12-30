#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Interval.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <Core/Time/FrameRate.h>
#include <Meta/Annotations.h>

// Core 값 타입의 리플렉션 미러 선언이다(Docs/Design/ReflectionFoundations.ko.md 4.5절, UE
// NoExportTypes 방식). 각 미러는 ROCKS_STRUCT(Binds = "<실제 타입>")로 실제 Core 타입의 공개 데이터
// 멤버를 같은 이름·형식·선언 순서로 나열한다(Binds 철자는 전역 기준 완전 한정 이름이다). 생성
// 코드는 미러가 아니라 실제 타입(예: rocks::Vector3<float>)의 GeneratedType을 내고, 멤버
// 이름, 형식, 개수, 순서(같은 형식 멤버끼리의 순서 포함)가 실제 타입과 다르거나 멤버가 base에
// 있으면 생성 헤더가 컴파일되지 않는다. 스키마 이름은 미러 이름이다. 저장은 다른 struct와 같은
// 태그형 중첩 Record다(4.4절).
//
// 미러 22종 중 Transform(멤버 단위 TRS)을 뺀 21종은 Atomic(통째 단위 — TypeFlags::Atomic,
// Docs/Design/ReflectionExtensions.ko.md 3.1·3.2절)이다: 차이 저장은 성분 하나라도 기준과
// 다르면 모든 성분을 쓰고, override 집합·되돌리기의 단위가 그 값 필드 경로다(차이 쓰기 구현은
// A5). UE가 수학 타입을 native Serializer나 Immutable 이진 직렬화로 통째 쓰는 결과를 따른다.
// Transform은 UE FTransform처럼 비Atomic(멤버 단위)이라 prefab·instance override에서 이동만 덮고
// 회전·크기는 기준 변경을 따라갈 수 있다 — 멤버 Quatd·Vec3d·Vec3d는 각각 Atomic이라 멤버마다
// 통째다. 로드·경로 접근은 Atomic과 무관하게 멤버 단위다.
//
// 사용 예(이 모듈에 의존하는 모듈의 리플렉션 클래스):
//   #include <Core/Math/Transform.h>
//   ROCKS_CLASS()
//   struct Marker : rocks::Object {
//       ROCKS_GENERATED_BODY()
//       ROCKS_PROPERTY() rocks::Vec3 offset;           // 미러 Vec3Binding으로 리플렉션된다
//       ROCKS_PROPERTY() rocks::Transform placement;    // 중첩 미러(Quatd·Vec3d·Vec3d)
//       ROCKS_PROPERTY() rocks::Transform3f pose;       // float TRS(Atomic)
//   };
// 미러 타입(…Binding)을 필드 형식으로 직접 쓰지 않는다 — 실제 타입을 쓴다.
namespace rocks::core_type_bindings {

ROCKS_STRUCT(Binds = "rocks::Vec2", Atomic, Version = 1)
struct Vec2Binding {
    ROCKS_PROPERTY(Edit, Category = "Vec2") float x = 0;
    ROCKS_PROPERTY(Edit, Category = "Vec2") float y = 0;
};

ROCKS_STRUCT(Binds = "rocks::Vec2d", Atomic, Version = 1)
struct Vec2dBinding {
    ROCKS_PROPERTY(Edit, Category = "Vec2") double x = 0;
    ROCKS_PROPERTY(Edit, Category = "Vec2") double y = 0;
};

// 3D 벡터다. 공간 위치·방향으로 쓰면 UE 5.8과 같은 왼손 +X 전방·+Y 오른쪽·+Z 위, 길이 cm다
// (Core/Math/MathUtility.h 머리 주석). 저장 형식에는 단위를 기록하지 않으며 필드 값을 바꾸지 않고
// UE FVector3f·FVector 값과 그대로 대응한다.
ROCKS_STRUCT(Binds = "rocks::Vec3", Atomic, Version = 1)
struct Vec3Binding {
    ROCKS_PROPERTY(Edit, Category = "Vec3") float x = 0;
    ROCKS_PROPERTY(Edit, Category = "Vec3") float y = 0;
    ROCKS_PROPERTY(Edit, Category = "Vec3") float z = 0;
};

ROCKS_STRUCT(Binds = "rocks::Vec3d", Atomic, Version = 1)
struct Vec3dBinding {
    ROCKS_PROPERTY(Edit, Category = "Vec3") double x = 0;
    ROCKS_PROPERTY(Edit, Category = "Vec3") double y = 0;
    ROCKS_PROPERTY(Edit, Category = "Vec3") double z = 0;
};

ROCKS_STRUCT(Binds = "rocks::Vec4", Atomic, Version = 1)
struct Vec4Binding {
    ROCKS_PROPERTY(Edit, Category = "Vec4") float x = 0;
    ROCKS_PROPERTY(Edit, Category = "Vec4") float y = 0;
    ROCKS_PROPERTY(Edit, Category = "Vec4") float z = 0;
    ROCKS_PROPERTY(Edit, Category = "Vec4") float w = 0;
};

ROCKS_STRUCT(Binds = "rocks::Vec4d", Atomic, Version = 1)
struct Vec4dBinding {
    ROCKS_PROPERTY(Edit, Category = "Vec4") double x = 0;
    ROCKS_PROPERTY(Edit, Category = "Vec4") double y = 0;
    ROCKS_PROPERTY(Edit, Category = "Vec4") double z = 0;
    ROCKS_PROPERTY(Edit, Category = "Vec4") double w = 0;
};

// quaternion이다. 성분 순서 (x, y, z, w)와 회전 의미(양의 각은 왼손 회전)가 UE FQuat와 같다
// (Core/Math/Quaternion.h).
ROCKS_STRUCT(Binds = "rocks::Quat", Atomic, Version = 1)
struct QuatBinding {
    ROCKS_PROPERTY(Edit, Category = "Quat") float x = 0;
    ROCKS_PROPERTY(Edit, Category = "Quat") float y = 0;
    ROCKS_PROPERTY(Edit, Category = "Quat") float z = 0;
    ROCKS_PROPERTY(Edit, Category = "Quat") float w = 1;
};

ROCKS_STRUCT(Binds = "rocks::Quatd", Atomic, Version = 1)
struct QuatdBinding {
    ROCKS_PROPERTY(Edit, Category = "Quat") double x = 0;
    ROCKS_PROPERTY(Edit, Category = "Quat") double y = 0;
    ROCKS_PROPERTY(Edit, Category = "Quat") double z = 0;
    ROCKS_PROPERTY(Edit, Category = "Quat") double w = 1;
};

// 회전은 pitch·yaw·roll 도(degree)다. UE FRotator와 필드 순서·단위·의미가 같다
// (Core/Math/Rotator.h).
ROCKS_STRUCT(Binds = "rocks::Rotator<float>", Atomic, Version = 1)
struct RotatorBinding {
    ROCKS_PROPERTY(Edit, Category = "Rotator") float pitch = 0;
    ROCKS_PROPERTY(Edit, Category = "Rotator") float yaw = 0;
    ROCKS_PROPERTY(Edit, Category = "Rotator") float roll = 0;
};

ROCKS_STRUCT(Binds = "rocks::Rotator<double>", Atomic, Version = 1)
struct RotatordBinding {
    ROCKS_PROPERTY(Edit, Category = "Rotator") double pitch = 0;
    ROCKS_PROPERTY(Edit, Category = "Rotator") double yaw = 0;
    ROCKS_PROPERTY(Edit, Category = "Rotator") double roll = 0;
};

// 8비트 unorm RGBA 색이다(색 공간은 기록하지 않는다 — Color.h).
ROCKS_STRUCT(Binds = "rocks::Color", Atomic, Version = 1)
struct ColorBinding {
    ROCKS_PROPERTY(Edit, Category = "Color") uint8 r = 0;
    ROCKS_PROPERTY(Edit, Category = "Color") uint8 g = 0;
    ROCKS_PROPERTY(Edit, Category = "Color") uint8 b = 0;
    ROCKS_PROPERTY(Edit, Category = "Color") uint8 a = 0;
};

// 선형 float 색(RGBA, straight alpha)이다.
ROCKS_STRUCT(Binds = "rocks::LinearColor", Atomic, Version = 1)
struct LinearColorBinding {
    ROCKS_PROPERTY(Edit, Category = "LinearColor") float r = 0;
    ROCKS_PROPERTY(Edit, Category = "LinearColor") float g = 0;
    ROCKS_PROPERTY(Edit, Category = "LinearColor") float b = 0;
    ROCKS_PROPERTY(Edit, Category = "LinearColor") float a = 0;
};

ROCKS_STRUCT(Binds = "rocks::IntVec2", Atomic, Version = 1)
struct IntVec2Binding {
    ROCKS_PROPERTY(Edit, Category = "IntVec2") int32 x = 0;
    ROCKS_PROPERTY(Edit, Category = "IntVec2") int32 y = 0;
};

ROCKS_STRUCT(Binds = "rocks::IntVec3", Atomic, Version = 1)
struct IntVec3Binding {
    ROCKS_PROPERTY(Edit, Category = "IntVec3") int32 x = 0;
    ROCKS_PROPERTY(Edit, Category = "IntVec3") int32 y = 0;
    ROCKS_PROPERTY(Edit, Category = "IntVec3") int32 z = 0;
};

// 1차원 구간(rocks::Interval<float> — UE FFloatInterval)이다. UE처럼 끝의 순서를 검증하지 않는다
// (Docs/Design/StateTree 11.6절 SRD99). 순서가 필요한 쪽은 Interval::IsValid로 확인한다.
ROCKS_STRUCT(Binds = "rocks::Interval<float>", Atomic, Version = 1)
struct FloatIntervalBinding {
    ROCKS_PROPERTY(Edit, Category = "Interval") float min = 0;
    ROCKS_PROPERTY(Edit, Category = "Interval") float max = 0;
};

// 축 정렬 상자(rocks::Box<double> — UE FBox의 Min·Max, IsValid 플래그는 두지 않는다 — Shapes.h)다.
// 메시 쿠킹 bounds가 쓴다(Docs/Design/MeshAnimationAssets 5.5.1절 7). 길이는 cm다.
ROCKS_STRUCT(Binds = "rocks::Box<double>", Atomic, Version = 1)
struct BoxdBinding {
    ROCKS_PROPERTY(Edit, Category = "Box") Vec3d min;
    ROCKS_PROPERTY(Edit, Category = "Box") Vec3d max;
};

// 4×4 float 행렬(rocks::Mat4 — UE FMatrix44f)이다. 원소는 행 우선 m[row * 4 + column]이고 기본은
// 단위 행렬이다(Core/Math/Matrix4.h). 굽기 결과의 광원 공간 행렬 등 저장 값에 쓴다.
ROCKS_STRUCT(Binds = "rocks::Mat4", Atomic, Version = 1)
struct Mat4Binding {
    ROCKS_PROPERTY(Edit, Category = "Matrix")
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

// 4×4 double 행렬(rocks::Mat4d — UE FMatrix44d·FMatrix)이다. 배치·기본은 Mat4Binding과 같다.
// 정적 그림자 깊이 맵의 World → 광원 행렬(Docs/Design/Ignis 14.6.3절)이 쓴다.
ROCKS_STRUCT(Binds = "rocks::Mat4d", Atomic, Version = 1)
struct Mat4dBinding {
    ROCKS_PROPERTY(Edit, Category = "Matrix")
    double m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

// 회전·이동·축별 scale이 모두 double인 TRS(rocks::Transform — UE FTransform)다. 멤버 순서는 UE
// FTransform과 같은 rotation·translation·scale이다(Core/Math/Transform.h). 멤버는 위 미러들이
// 결합한 실제 타입이다. 비Atomic(멤버 단위 — UE FTransform과 같다)이다. 세이브게임 포함
// 필터(includeFlags = SaveGame)는 멤버마다 자기 플래그를 보므로 멤버에 SaveGame을 단다(UE
// FTransform 멤버와 같다 — 리플렉션 B9h1). Atomic 미러의 멤버는 통째 단위라 표시하지 않는다. 필드
// ID는 이름 기반이라 순서· 정밀도를 바꿔도 그대로이고, 저장된 값이 없어 Version 1을 유지한다.
// translation은 cm, scale은 무차원 배율이다(UE FTransform과 같다). 검증 hook을 두지 않는다 — 무효
// 값을 경고와 함께 받는 저장 데이터(convex 요소 transform 등)가 decode에서 거부되지 않게
// (Docs/Design/WorldEditing.ko.md WE-D8).
ROCKS_STRUCT(Binds = "rocks::Transform", Version = 1)
struct TransformBinding {
    ROCKS_PROPERTY(SaveGame, Edit, Category = "Transform") Quatd rotation;
    ROCKS_PROPERTY(SaveGame, Edit, Category = "Transform") Vec3d translation;
    ROCKS_PROPERTY(SaveGame, Edit, Category = "Transform") Vec3d scale = Vec3d::One();
};

// 모든 성분이 float인 TRS(rocks::Transform3<float> — UE FTransform3f)다. 멤버 순서는 Core·UE 선언
// 순서 rotation·translation·scale이다(UE FTransform3f는 Rotation·Translation·Scale3D 순서의
// immutable 이진이라 반입은 멤버 이름으로 대응시킨다 — Transform.h 머리 주석).
ROCKS_STRUCT(Binds = "rocks::Transform3f", Atomic, Version = 1)
struct Transform3fBinding {
    ROCKS_PROPERTY(Edit, Category = "Transform") Quat rotation;
    ROCKS_PROPERTY(Edit, Category = "Transform") Vec3 translation;
    ROCKS_PROPERTY(Edit, Category = "Transform") Vec3 scale = Vec3::One();
};

// 모든 성분이 double인 TRS(rocks::Transform3<double> — UE FTransform3d)다. 멤버 순서는
// Transform3fBinding과 같다.
ROCKS_STRUCT(Binds = "rocks::Transform3d", Atomic, Version = 1)
struct Transform3dBinding {
    ROCKS_PROPERTY(Edit, Category = "Transform") Quatd rotation;
    ROCKS_PROPERTY(Edit, Category = "Transform") Vec3d translation;
    ROCKS_PROPERTY(Edit, Category = "Transform") Vec3d scale = Vec3d::One();
};

// 프레임 속도(rocks::FrameRate — UE FFrameRate)다. 초당 numerator / denominator 프레임이고 두 값은
// 양수다. Core FrameRate의 private 멤버를 GeneratedType friend로 읽고 쓰며(InterpCurve 미러와 같은
// 방식), 도구 이름은 UE와 같은 numerator·denominator다. 검증 hook Validate가 0·음수 값을 거부한다
// (FrameRate::TryCreate와 같은 불변식 — Docs/Design/MeshAnimationAssets 7.5절 3).
ROCKS_STRUCT(Binds = "rocks::FrameRate", Atomic, Version = 1)
struct FrameRateBinding {
    ROCKS_PROPERTY(Name = "numerator", Edit, Category = "FrameRate") int32 numerator_ = 60000;
    ROCKS_PROPERTY(Name = "denominator", Edit, Category = "FrameRate") int32 denominator_ = 1;

    static Result<void> Validate(const FrameRate& rate) noexcept {
        if (rate.Numerator() <= 0 || rate.Denominator() <= 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<void>::Success();
    }
};

} // namespace rocks::core_type_bindings
