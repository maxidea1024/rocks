"""정적 메시를 glb 파일로 쓰는 도구다.

콘텐츠 생성기(쇼케이스 make_showcase.py, 산맥 make_terrain.py)가 함께 쓴다. 같은 입력은 byte까지
같은 파일을 만든다.

사용 예:
    sys.path.insert(0, os.path.join(REPO, "Tools", "Mesh"))
    from glb_writer import write_glb

    write_glb("SM_Triangle.glb", "SM_Triangle", positions, normals, uvs, [0, 1, 2], "my tool")
"""
import json
import struct


def write_glb(path, name, positions, normals, uvs, indices, generator):
    """한 primitive(POSITION·NORMAL·TEXCOORD_0·uint32 index)짜리 glb를 쓴다. 단위 m, Y 위.
    glTF 머티리얼은 두지 않는다(임포터가 머티리얼 에셋을 따로 만들지 않게 — 쓰는 쪽이 머티리얼을 준다).
    generator는 파일을 만든 도구의 이름이다."""
    count = len(positions)
    assert len(normals) == count and len(uvs) == count
    pos_bytes = b"".join(struct.pack("<3f", *p) for p in positions)
    nrm_bytes = b"".join(struct.pack("<3f", *n) for n in normals)
    uv_bytes = b"".join(struct.pack("<2f", *t) for t in uvs)
    idx_bytes = b"".join(struct.pack("<I", i) for i in indices)
    views = []
    blob = b""
    for data in (pos_bytes, nrm_bytes, uv_bytes, idx_bytes):
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)})
        blob += data
        blob += b"\0" * ((4 - len(blob) % 4) % 4)
    lo = [min(p[i] for p in positions) for i in range(3)]
    hi = [max(p[i] for p in positions) for i in range(3)]
    doc = {
        "asset": {"version": "2.0", "generator": generator},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": name}],
        "meshes": [{"name": name, "primitives": [{
            "attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
            "indices": 3}]}],
        "buffers": [{"byteLength": len(blob)}],
        "bufferViews": [dict(views[0], target=34962), dict(views[1], target=34962),
                        dict(views[2], target=34962), dict(views[3], target=34963)],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": count, "type": "VEC3",
             "min": lo, "max": hi},
            {"bufferView": 1, "componentType": 5126, "count": count, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": count, "type": "VEC2"},
            {"bufferView": 3, "componentType": 5125, "count": len(indices), "type": "SCALAR"},
        ],
    }
    js = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    js += b" " * ((4 - len(js) % 4) % 4)
    total = 12 + 8 + len(js) + 8 + len(blob)
    with open(path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, total))
        f.write(struct.pack("<II", len(js), 0x4E4F534A))
        f.write(js)
        f.write(struct.pack("<II", len(blob), 0x004E4942))
        f.write(blob)
