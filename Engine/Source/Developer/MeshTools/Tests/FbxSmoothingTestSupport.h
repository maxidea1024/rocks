#pragma once

#include <Core/Text/String.h>
#include <MeshSource/MeshSource.h>
#include <TestSupport/Test.h>

namespace rocks::fbx_smoothing_tests {

// 90도로 만나는 두 삼각형의 공통 변은 컨트롤 포인트 0–1이다. FBX Edges의 각 값은
// 포인트 번호가 아니라 PolygonVertexIndex 안의 시작 코너 번호다. 오른쪽 축 부호 양쪽을
// 써서 ufbx가 winding을 실제로 뒤집는 경우에도 같은 변에 ByEdge 값이 붙는지 검사한다.
template <class LoadMesh>
void CheckSmoothingCases(Allocator& allocator, LoadMesh loadMesh) noexcept {
    constexpr StringView header = R"fbx(; FBX 7.4.0 project file
FBXHeaderExtension: {
    FBXHeaderVersion: 1003
    FBXVersion: 7400
}
GlobalSettings: {
    Properties70: {
        P: "UpAxis","int","Integer","",1
        P: "UpAxisSign","int","Integer","",1
        P: "FrontAxis","int","Integer","",2
        P: "FrontAxisSign","int","Integer","",1
        P: "CoordAxis","int","Integer","",0
        P: "CoordAxisSign","int","Integer","",)fbx";
    constexpr StringView geometry = R"fbx(
    }
}
Objects: {
    Model: 1,"Model::Corner","Mesh" {}
    Geometry: 2,"Geometry::Corner","Mesh" {
        Vertices: *12 { a: 0,0,0,1,0,0,0,1,0,0,0,1 }
        PolygonVertexIndex: *6 { a: 0,1,-3,1,0,-4 }
        Edges: *5 { a: 0,1,2,4,5 }
)fbx";
    constexpr StringView footer = R"fbx(
    }
}
Connections: {
    C: "OO",1,0
    C: "OO",2,1
}
)fbx";
    constexpr StringView splitNormals = R"fbx(
        LayerElementNormal: 0 {
            MappingInformationType: "ByPolygonVertex"
            ReferenceInformationType: "Direct"
            Normals: *18 { a: 0,0,1,0,0,1,0,0,1,0,1,0,0,0,1,0,1,0 }
        }
)fbx";

    struct Case {
        StringView smoothing;
        bool authored;
        bool hard;
    };

    constexpr Case cases[] = {
        {R"fbx(LayerElementSmoothing: 0 {
            MappingInformationType: "ByPolygon"
            ReferenceInformationType: "Direct"
            Smoothing: *2 { a: 1,2 }
        })fbx",
         false, true},
        {R"fbx(LayerElementSmoothing: 0 {
            MappingInformationType: "ByPolygon"
            ReferenceInformationType: "Direct"
            Smoothing: *2 { a: 1,3 }
        })fbx",
         false, false},
        {R"fbx(LayerElementSmoothing: 0 {
            MappingInformationType: "ByEdge"
            ReferenceInformationType: "Direct"
            Smoothing: *5 { a: 0,1,1,1,1 }
        })fbx",
         false, true},
        {R"fbx(LayerElementSmoothing: 0 {
            MappingInformationType: "ByEdge"
            ReferenceInformationType: "Direct"
            Smoothing: *5 { a: 1,0,0,0,0 }
        })fbx",
         false, false},
        {{}, true, true},
    };

    // 두 직교면이 같은 스무딩 그룹이어도 숨은 면은 렌더 면의 생성 법선에 기여하면 안 된다.
    String holed(allocator);
    REQUIRE(holed.TryAssign(header));
    REQUIRE(holed.TryAppend("1"));
    REQUIRE(holed.TryAppend(geometry));
    REQUIRE(holed.TryAppend(R"fbx(
        LayerElementHole: 0 {
            MappingInformationType: "ByPolygon"
            ReferenceInformationType: "Direct"
            Hole: *2 { a: 0,1 }
        }
        LayerElementSmoothing: 0 {
            MappingInformationType: "ByPolygon"
            ReferenceInformationType: "Direct"
            Smoothing: *2 { a: 1,1 }
        }
)fbx"));
    REQUIRE(holed.TryAppend(footer));
    MeshSource visible(allocator);
    REQUIRE(loadMesh(holed.View(), visible));
    REQUIRE(visible.Count(MeshElement::Triangle) == 1);
    const uint32 normals = visible.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
    REQUIRE(normals != MeshNoAttribute);
    const auto& triangle = visible.TriangleCorners()[0];
    const auto position = [&](uint32 corner) {
        return visible.Positions()[visible.CornerVertices()[corner]];
    };
    const Vec3 a = position(triangle.corners[0]);
    const Vec3 faceNormal =
        Cross(position(triangle.corners[2]) - a, position(triangle.corners[1]) - a);
    for (uint32 corner : triangle.corners) {
        CHECK(math::Abs(Dot(faceNormal, visible.GetVec3(normals, 0, corner))) >
              0.999f * faceNormal.Length());
    }

    constexpr StringView axisSigns[] = {"1", "-1"};
    for (StringView sign : axisSigns) {
        for (const Case& entry : cases) {
            String file(allocator);
            REQUIRE(file.TryAssign(header));
            REQUIRE(file.TryAppend(sign));
            REQUIRE(file.TryAppend(geometry));
            REQUIRE(file.TryAppend(entry.smoothing));
            if (entry.authored) {
                REQUIRE(file.TryAppend(splitNormals));
            }

            REQUIRE(file.TryAppend(footer));
            MeshSource mesh(allocator);
            REQUIRE(loadMesh(file.View(), mesh));
            REQUIRE(mesh.Count(MeshElement::Triangle) == 2);
            REQUIRE(mesh.Count(MeshElement::Edge) == 5);
            const uint32 hard = mesh.FindAttribute(MeshElement::Edge, MeshAttributeName::IsHard);
            const uint32 normal =
                mesh.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
            REQUIRE(hard != MeshNoAttribute);
            REQUIRE(normal != MeshNoAttribute);

            bool shared = false;
            for (uint32 i = 0; i < mesh.Edges().Size(); ++i) {
                const auto edge = mesh.Edges()[i];
                if ((edge.first == 0 && edge.second == 1) ||
                    (edge.first == 1 && edge.second == 0)) {
                    CHECK((mesh.BoolValues(hard, 0)[i] != 0) == entry.hard);
                    shared = true;
                }
            }

            REQUIRE(shared);
            // 직접 작성한 법선은 한 끝(1)에서만 직교한다. 자동 생성은 양 끝에 같은 규칙을 쓴다.
            for (uint32 vertex = 0; vertex < 2; ++vertex) {
                Vec3 normals[2];
                uint32 count = 0;
                for (uint32 corner = 0; corner < mesh.CornerVertices().Size(); ++corner) {
                    if (mesh.CornerVertices()[corner] == vertex) {
                        REQUIRE(count < 2);
                        normals[count++] = mesh.GetVec3(normal, 0, corner);
                    }
                }

                REQUIRE(count == 2);
                const float agreement = Dot(normals[0], normals[1]);
                const bool split = entry.authored ? vertex == 1 : entry.hard;
                CHECK(split ? math::Abs(agreement) < 0.001f : agreement > 0.999f);
            }
        }
    }
}

} // namespace rocks::fbx_smoothing_tests
