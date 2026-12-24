#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// self-test가 프로젝트에 임포트하는 스킨 메시다(Docs/Design/MeshEditor 13.9절 — glTF, 버퍼는 파일
// 안에 있다). 위로 좁아지는 높이 1m 기둥이고, 아래와 위 절반이 섹션 하나씩(슬롯 Lower·Upper), 본은
// Root와 높이 0.5m의 Upper 둘이다.
inline constexpr StringView ShellSelfTestSkeletalMesh =
    // clang-format off
    R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],"nodes":[{"mesh":0,"skin)"
    R"(":0},{"name":"Root","children":[2]},{"name":"Upper","translation":[0,0.5,0]}],"skins":[{)"
    R"("joints":[1,2],"inverseBindMatrices":8}],"materials":[{"name":"Lower"},{"name":"Upper"}])"
    R"(,"meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2},"indic)"
    R"(es":3,"material":0},{"attributes":{"POSITION":4,"JOINTS_0":5,"WEIGHTS_0":6},"indices":7,)"
    R"("material":1}]}],"accessors":[{"bufferView":0,"componentType":5126,"count":8,"type":"VEC)"
    R"(3","min":[-0.2,0,-0.2],"max":[0.2,0.5,0.2]},{"bufferView":1,"componentType":5121,"count")"
    R"(:8,"type":"VEC4"},{"bufferView":2,"componentType":5126,"count":8,"type":"VEC4"},{"buffer)"
    R"(View":3,"componentType":5123,"count":30,"type":"SCALAR"},{"bufferView":4,"componentType")"
    R"(:5126,"count":8,"type":"VEC3","min":[-0.14,0.5,-0.14],"max":[0.14,1.0,0.14]},{"bufferVie)"
    R"(w":5,"componentType":5121,"count":8,"type":"VEC4"},{"bufferView":6,"componentType":5126,)"
    R"("count":8,"type":"VEC4"},{"bufferView":7,"componentType":5123,"count":30,"type":"SCALAR")"
    R"(},{"bufferView":8,"componentType":5126,"count":2,"type":"MAT4"}],"bufferViews":[{"buffer)"
    R"(":0,"byteOffset":0,"byteLength":96},{"buffer":0,"byteOffset":96,"byteLength":32},{"buffe)"
    R"(r":0,"byteOffset":128,"byteLength":128},{"buffer":0,"byteOffset":256,"byteLength":60},{")"
    R"(buffer":0,"byteOffset":316,"byteLength":96},{"buffer":0,"byteOffset":412,"byteLength":32)"
    R"(},{"buffer":0,"byteOffset":444,"byteLength":128},{"buffer":0,"byteOffset":572,"byteLengt)"
    R"(h":60},{"buffer":0,"byteOffset":632,"byteLength":128}],"buffers":[{"byteLength":760,"uri)"
    R"(":"data:application/octet-stream;base64,zcxMvgAAAADNzEy+zcxMPgAAAADNzEy+zcxMPgAAAADNzEw+)"
    R"(zcxMvgAAAADNzEw+KVwPvgAAAD8pXA++KVwPPgAAAD8pXA++KVwPPgAAAD8pXA8+KVwPvgAAAD8pXA8+AAEAAAAB)"
    R"(AAAAAQAAAAEAAAABAAAAAQAAAAEAAAABAAAAAIA/AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA)"
    R"(AAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAPwAAAD8AAAAAAAAAAAAAAD8AAAA/AAAAAAAAAAAAAAA/AAAAPwAA)"
    R"(AAAAAAAAAAAAPwAAAD8AAAAAAAAAAAAABAABAAEABAAFAAEABQACAAIABQAGAAIABgADAAMABgAHAAMABwAAAAAA)"
    R"(BwAEAAAAAQACAAAAAgADAClcD74AAAA/KVwPvilcDz4AAAA/KVwPvilcDz4AAAA/KVwPPilcD74AAAA/KVwPPgrX)"
    R"(o70AAIA/CtejvQrXoz0AAIA/CtejvQrXoz0AAIA/CtejPQrXo70AAIA/CtejPQABAAAAAQAAAAEAAAABAAAAAQAA)"
    R"(AAEAAAABAAAAAQAAAAAAPwAAAD8AAAAAAAAAAAAAAD8AAAA/AAAAAAAAAAAAAAA/AAAAPwAAAAAAAAAAAAAAPwAA)"
    R"(AD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/)"
    R"(AAAAAAAAAAAAAAQAAQABAAQABQABAAUAAgACAAUABgACAAYAAwADAAYABwADAAcAAAAAAAcABAAEAAYABQAEAAcA)"
    R"(BgAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/)"
    R"(AACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAL8AAAAAAACAPw==)"
    R"("}]})";
// clang-format on

} // namespace rocks::editor
