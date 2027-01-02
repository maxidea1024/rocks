#pragma once

#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Matrix4.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::bake_extract {

// 정적 메시 컴포넌트에서 인스턴스 지문에 드는 값이다(Docs/Design/Ignis 14.9.10절 "값"). 추출과
// 판정(IgnisValidityProvider)이 같은 함수로 읽어 둘의 지문이 어긋나지 않게 한다. 메시 모양 키는
// 에디터 패키지에서 따로 만든다.
struct InstanceValues {
    // 빈 값이면 메시가 없다.
    AssetId mesh;
    Mat4d world;
    // 라이트맵 해상도 override다(overridesResolution이 거짓이면 값은 쓰지 않는다).
    bool overridesResolution = false;
    int32 overriddenResolution = 0;
    // 스플라인으로 휘는 메시의 곡선 값이다(메시 상자 없이 만든 해시 — 14.8.8절). 휘지
    // 않으면 0이다. BentMeshShapeKey가 메시 모양 키와 섞는다.
    ContentHash bend{};
    // ISM이다. 항목 하나가 인스턴스 모두를 대신하고, 지문은 InstancesFingerprint다.
    bool isInstanced = false;
    ContentHash placedHash{};
};

// component의 값을 out에 읽는다. 오류: 정적 메시 컴포넌트가 아니면 TypeMismatch, 객체 접근 오류.
Result<void> ReadInstanceValues(World& world, ObjectHandle component, InstanceValues& out) noexcept;

} // namespace rocks::bake_extract
