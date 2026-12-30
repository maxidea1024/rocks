#pragma once

namespace rocks {

// ReadMeshSource가 무엇을 옮길지다(Docs/Design/DynamicMesh 5.6.2절).
struct MeshReadOptions {
    // UV·법선·접선·색·머티리얼 번호와 묶음·가중치 층을 옮긴다. 모양만 필요하면(충돌, 불리언 연산의
    // 도구 메시) 끈다.
    bool attributes = true;
    // 다각형 번호를 묶음 층 하나에 담는다. 임포트한 사각형이나 n각형을 한꺼번에 고를 때 쓴다. 층의
    // 번호는 MeshReadReport::polygonLayer다. attributes와 상관없다. 늘 마지막 층이므로, 에셋으로
    // 다시 쓸 때 남기지 않으려면 SetGroupLayerCount(polygonLayer)로 먼저 없앤다. 그대로 쓰면 원본에
    // 남고, 읽고 쓰기를 되풀이할 때마다 층이 하나씩 는다.
    bool polygonLayer = false;
};

} // namespace rocks
