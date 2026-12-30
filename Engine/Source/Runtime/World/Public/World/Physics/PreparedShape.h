#pragma once

namespace rocks {

// 작업 스레드에서 미리 만든 원소의 안쪽 물리 형상이다(Docs/Design/DynamicMesh 2.5절 — UE
// CreatePhysicsMeshesAsync가 만드는 Chaos 형상). 물리 모듈의 PrepareBodyShape가 만들어
// BodyShapeElement::prepared에 넣고, 안쪽은 물리 모듈만 안다. body를 만들 때 hull 계산과 메시 BVH
// 구축을 건너뛴다. 저장하지 않는다(쿠킹한 에셋은 CookedShape다).
class PreparedShape {
public:
    virtual ~PreparedShape() = default;

    PreparedShape(const PreparedShape&) = delete;
    PreparedShape& operator=(const PreparedShape&) = delete;

protected:
    PreparedShape() noexcept = default;
};

} // namespace rocks
