#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <PolyteBuild/PolyteCut.h>
#include <PolyteBuild/PolyteDag.h>
#include <PolyteBuild/PolyteFallback.h>

// Polyte 빌드 시험에 쓰는 메시다.
namespace rocks::polyte_test {

struct TestMesh {
    explicit TestMesh(Allocator& allocator) noexcept
        : positions(allocator), normals(allocator), texCoords(allocator), colors(allocator),
          indices(allocator), sections(allocator) {
    }

    PolyteDagInput Input() const noexcept;

    Array<Vec3> positions;
    Array<Vec3> normals;
    // 채널 하나다(비어 있으면 UV가 없다).
    Array<Vec2> texCoords;
    Array<Vec4> colors;
    Array<uint32> indices;
    Array<uint16> sections;
};

// 위치로 정한 본의 영향이다: 같은 자리의 정점은 같은 영향을 가진다. 본은 z를 따라 늘어서 있고
// 정점마다 가까운 influences개가 움직인다. 가중치의 합은 65535다.
struct TestSkin {
    explicit TestSkin(Allocator& allocator) noexcept : bones(allocator), weights(allocator) {
    }

    void Fill(const TestMesh& mesh, uint32 influenceCount, uint32 bonesInMesh);

    PolyteDagInput InputOf(const TestMesh& mesh) const noexcept;

    Array<uint16> bones;
    Array<uint16> weights;
    uint32 influences = 0;
    uint32 boneCount = 0;
};

// 반지름 100 cm 구다. 경도 이음매와 극에서 정점이 나뉜다. 섹션은 경도로 sectionCount개다.
void MakeSphere(TestMesh& mesh, uint32 rings, uint32 slices, uint32 sectionCount = 1);

// 큰 반지름 100 cm, 작은 반지름 30 cm 토러스다. 두 방향 모두 UV 이음매가 있다.
void MakeTorus(TestMesh& mesh, uint32 rings, uint32 slices);

// 한 변 200 cm인 정육면체다. 면마다 섹션과 법선이 다르고 가로세로 cells칸이다.
void MakeSectionBox(TestMesh& mesh, uint32 cells);

// 한 변 size cm인 울퉁불퉁한 바닥이다. 테두리가 열려 있다.
void MakeTerrain(TestMesh& mesh, uint32 cells, float size, float height);

// 서로 떨어진 잎사귀 카드(사각형)다.
void MakeCards(TestMesh& mesh, uint32 count);

// 격자에 놓은 정사각형 카드다. 한 변은 5 cm이고 97장마다 되풀이해 growth(cm)씩 커진다.
void MakeSimilarCards(TestMesh& mesh, uint32 count, float growth);

// 반지름 radius cm 공 안에 고르게 흩어진 잎(한 변 size cm인 사각형)이다. 아무 쪽으로나 향하고,
// 위쪽 절반은 섹션 1이다.
void MakeLeaves(TestMesh& mesh, uint32 count, float radius, float size);

// 계층이 늘 지켜야 하는 것을 확인한다. 조립 메시면 부품과 붙임도 본다. 자른 계층은 잎의 단계와
// 오차가 0이 아니어도 된다.
void CheckHierarchy(const PolyteDag& dag, bool trimmed = false);

// 절단면이 메시를 빈틈없이 한 번씩만 덮는지 본다: 잎마다, 그 잎에서 루트까지 가는 어느 길에서도
// 고른 cluster가 꼭 하나다.
void CheckCovers(const PolyteDag& dag, const PolyteCut& cut, Allocator& allocator);

// 배열의 크기와 번호, 섹션 구간이 맞는지 본다.
void CheckShape(const PolyteFallbackMesh& mesh);

// 이웃이 없는 모서리의 수다. 자리로 이웃을 찾으므로 정점이 나뉜 경계는 세지 않는다.
usize OpenEdges(const PolyteFallbackMesh& mesh, Allocator& allocator);

} // namespace rocks::polyte_test
