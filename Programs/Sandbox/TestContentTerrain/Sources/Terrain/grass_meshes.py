"""산맥 지형에 놓는 풀과 돌의 메시다(Docs/Design/Terrain 6.8.7절 6).

make_terrain.py가 쓴다. 함수는 write_glb의 (positions, normals, uvs, indices)를 낸다. 단위 m,
Y 위, 원점은 땅에 닿는 자리다. 난수는 이름에서 정한 seed만 쓰므로 결과가 늘 같다.
"""
import math
import random

# 풀잎 하나의 마디 수다. 마디마다 정점 둘이고 끝은 하나다.
BLADE_SEGMENTS = 3
# 풀잎의 법선이 위를 보는 정도다. 땅과 같은 밝기를 받아 풀밭이 하나로 보인다.
BLADE_UP = 0.8
# 정이십면체를 나누는 횟수다(삼각형 20 x 4^3 = 1280개).
STONE_SUBDIVISIONS = 3
# 돌을 깎는 평면의 수와 가운데에서 떨어진 거리(반지름 1 기준)다.
STONE_CUTS = 16
STONE_CUT_RANGE = (0.55, 0.92)
# 돌의 반지름과 세로 비율이다. 아래 반쪽의 SINK만큼을 땅에 묻는다. 얕게 묻으면 비탈에서 볼록한
# 밑면이 드러나 떠 보인다.
STONE_RADIUS = 0.25
STONE_FLATNESS = 0.72
STONE_SINK = 0.6
# 돌 텍스처 한 장이 덮는 크기(m)다.
STONE_TEXTURE_SIZE = 1.2


def normalize(v):
    length = math.sqrt(sum(c * c for c in v))
    return tuple(c / length for c in v)


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def grass_tuft(name, blades, radius, heights, width, bend):
    """한 뿌리에서 난 풀잎 묶음이다. U는 풀잎마다 다른 0-1 난수, V는 뿌리 0에서 끝 1이다."""
    rng = random.Random(name)
    positions, normals, uvs, indices = [], [], [], []
    for _ in range(blades):
        angle = rng.uniform(0.0, 2.0 * math.pi)
        offset = radius * math.sqrt(rng.random())
        root = (offset * math.cos(angle), offset * math.sin(angle))
        # 바깥쪽 풀잎은 바깥으로 눕는다.
        lean = angle + rng.uniform(-0.9, 0.9)
        forward = (math.cos(lean), math.sin(lean))
        side = (-forward[1], forward[0])
        height = rng.uniform(*heights)
        reach = height * bend * rng.uniform(0.5, 1.2)
        half = 0.5 * width * rng.uniform(0.75, 1.2)
        shade = rng.random()
        first = len(positions)
        for step in range(BLADE_SEGMENTS + 1):
            t = step / BLADE_SEGMENTS
            along = reach * t * t
            up = height * (t - 0.18 * t * t)
            slope = normalize((height * (1.0 - 0.36 * t), 2.0 * reach * t))
            face = (-forward[0] * slope[0], slope[1], -forward[1] * slope[0])
            normal = normalize((face[0] * (1.0 - BLADE_UP), BLADE_UP + face[1] * (1.0 - BLADE_UP),
                                face[2] * (1.0 - BLADE_UP)))
            taper = half * (1.0 - t ** 1.6)
            for sign in ((0.0,) if step == BLADE_SEGMENTS else (-1.0, 1.0)):
                positions.append((root[0] + forward[0] * along + side[0] * taper * sign, up,
                                  root[1] + forward[1] * along + side[1] * taper * sign))
                normals.append(normal)
                uvs.append((shade, t))
        for step in range(BLADE_SEGMENTS - 1):
            a = first + step * 2
            indices += [a, a + 1, a + 2, a + 1, a + 3, a + 2]
        last = first + (BLADE_SEGMENTS - 1) * 2
        indices += [last, last + 1, last + 2]
    return positions, normals, uvs, indices


def sphere_directions(subdivisions):
    """정이십면체를 나눈 방향과 삼각형이다. 삼각형은 바깥에서 볼 때 시계 반대 방향이다."""
    g = (1.0 + math.sqrt(5.0)) * 0.5
    points = [normalize(p) for p in (
        (-1, g, 0), (1, g, 0), (-1, -g, 0), (1, -g, 0), (0, -1, g), (0, 1, g),
        (0, -1, -g), (0, 1, -g), (g, 0, -1), (g, 0, 1), (-g, 0, -1), (-g, 0, 1))]
    faces = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4),
             (11, 10, 2), (10, 7, 6), (7, 1, 8), (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8),
             (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
    for _ in range(subdivisions):
        middles = {}

        def middle(a, b):
            key = (min(a, b), max(a, b))
            if key not in middles:
                middles[key] = len(points)
                points.append(normalize(tuple(x + y for x, y in zip(points[a], points[b]))))
            return middles[key]

        split = []
        for a, b, c in faces:
            ab, bc, ca = middle(a, b), middle(b, c), middle(c, a)
            split += [(a, ab, ca), (ab, b, bc), (ca, bc, c), (ab, bc, ca)]
        faces = split
    return points, faces


def stone(name):
    """공을 여러 평면으로 깎은 돌이다. UV는 삼각형이 가장 많이 보는 축에서 투영한다."""
    rng = random.Random(name)
    cuts = []
    for _ in range(STONE_CUTS):
        z = rng.uniform(-1.0, 1.0)
        angle = rng.uniform(0.0, 2.0 * math.pi)
        ring = math.sqrt(1.0 - z * z)
        cuts.append(((ring * math.cos(angle), z, ring * math.sin(angle)),
                     rng.uniform(*STONE_CUT_RANGE)))

    directions, faces = sphere_directions(STONE_SUBDIVISIONS)
    points = []
    for direction in directions:
        distance = 1.0
        for normal, plane in cuts:
            facing = dot(direction, normal)
            if facing > plane:
                distance = min(distance, plane / facing)
        points.append((direction[0] * distance * STONE_RADIUS,
                       direction[1] * distance * STONE_RADIUS * STONE_FLATNESS,
                       direction[2] * distance * STONE_RADIUS))

    face_normals = []
    smooth = [[0.0, 0.0, 0.0] for _ in points]
    for face in faces:
        a, b, c = (points[index] for index in face)
        normal = cross(tuple(x - y for x, y in zip(b, a)), tuple(x - y for x, y in zip(c, a)))
        face_normals.append(normal)
        for index in face:
            for axis in range(3):
                smooth[index][axis] += normal[axis]

    lift = -min(p[1] for p in points) * (1.0 - STONE_SINK)
    positions, normals, uvs, indices = [], [], [], []
    corners = {}
    for face, normal in zip(faces, face_normals):
        axis = max(range(3), key=lambda index: abs(normal[index]))
        across, down = [index for index in range(3) if index != axis]
        for index in face:
            # 투영 축이 다른 삼각형은 정점을 나누어 갖지 않는다.
            if (index, axis) not in corners:
                corners[(index, axis)] = len(positions)
                point = points[index]
                positions.append((point[0], point[1] + lift, point[2]))
                normals.append(normalize(smooth[index]))
                uvs.append((point[across] / STONE_TEXTURE_SIZE, point[down] / STONE_TEXTURE_SIZE))
            indices.append(corners[(index, axis)])
    return positions, normals, uvs, indices
