"""Generates the Polyte patch tables (Docs/Design/Polyte section 13.5).

Usage: python generate.py

A patch table holds one triangulation of the unit triangle for every set of three edge factors. A factor is the number
of pieces of an edge. Only sets in descending order are stored; the shader rotates and mirrors the patch to match.
There are two tables:

- Patches: factors 1 to 14. Vertices and triangles are separate lists.
- Immediate patches: factors 1 to 8. Triangle i brings vertex i as its first corner, and its other two corners are
  among the 31 entries before it, so a wave of 32 lanes can draw the patch without storing vertices. The first two
  triangles are empty: they only bring a vertex.

How a triangulation is made: equal factors give a regular grid. Otherwise the corners and the points on the edges come
first, and lengths are measured in a triangle whose sides are the three factors. A long thin patch therefore gets few
triangles. Inner edges longer than 4/3 are split in the middle, inner points with an edge shorter than 2/3 are
merged into a neighbor, the edges are flipped until the triangulation is Delaunay, and the inner points move to the
average of their neighbors. All arithmetic is on integers, so the output is
the same on every run.

Writes Engine/Source/Runtime/Renderer/Private/PolytePatchTableData.h. Run clang-format on the output afterwards.
"""

import hashlib
import pathlib
import struct

ROOT = pathlib.Path(__file__).resolve().parents[2]
OUTPUT = ROOT / 'Engine/Source/Runtime/Renderer/Private/PolytePatchTableData.h'
# PolytePatchUnit in Engine/Shaders/Shared/PolyteTessellationLayout.h.
UNIT = 32768
PATCH_FACTOR = 14
IMMEDIATE_FACTOR = 8
WINDOW = 31
ROUNDS = 12
# The sides of the measuring triangle are multiplied by this before squaring.
SIDE_SCALE = 16


def area(a, b, c) -> int:
    """Twice the signed area. Positive when a, b, c turn the same way as the patch corners."""
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])


class Metric:
    """Squared lengths inside a triangle whose sides are the three factors."""

    def __init__(self, factors):
        longest, middle, shortest = (factor * SIDE_SCALE for factor in factors)
        # Factors that do not close a triangle: shorten the long side until they just do.
        longest = min(longest, middle + shortest - SIDE_SCALE // 2)
        self.uu = shortest * shortest
        self.vv = middle * middle
        self.uv = self.uu + self.vv - longest * longest

    def of(self, u: int, v: int) -> int:
        return self.uu * u * u + self.vv * v * v + self.uv * u * v

    def between(self, a, b) -> int:
        return self.of(a[0] - b[0], a[1] - b[1])

    def in_circle(self, a, b, c, d) -> bool:
        """Whether d is strictly inside the circle through a, b and c."""
        ax, ay = a[0] - d[0], a[1] - d[1]
        bx, by = b[0] - d[0], b[1] - d[1]
        cx, cy = c[0] - d[0], c[1] - d[1]
        return (self.of(ax, ay) * (bx * cy - by * cx) - self.of(bx, by) * (ax * cy - ay * cx)
                + self.of(cx, cy) * (ax * by - ay * bx)) > 0


# An inner edge is split when it is longer than 4/3, and an inner point goes when one of its edges is shorter than 2/3.
# Both are squared and scaled, without the division by 9.
SPLIT_LIMIT = 16 * (UNIT * SIDE_SCALE) ** 2
COLLAPSE_LIMIT = 4 * (UNIT * SIDE_SCALE) ** 2


def edge_places(factor: int):
    return [(2 * step * UNIT + factor) // (2 * factor) for step in range(factor)]


def boundary(factors):
    """The corners and the points on the edges, in order around the patch."""
    points = [(UNIT - place, place) for place in edge_places(factors[0])]
    points += [(0, UNIT - place) for place in edge_places(factors[1])]
    points += [(place, 0) for place in edge_places(factors[2])]
    return points


def regular_grid(factor: int):
    points, numbers, triangles = [], {}, []
    for row in range(factor + 1):
        for place in range(row + 1):
            numbers[row, place] = len(points)
            points.append((((factor - row) * UNIT * 2 + factor) // (2 * factor),
                           ((row - place) * UNIT * 2 + factor) // (2 * factor)))

    for row in range(factor):
        for place in range(row + 1):
            triangles.append((numbers[row, place], numbers[row + 1, place], numbers[row + 1, place + 1]))
            if place < row:
                triangles.append((numbers[row, place], numbers[row + 1, place + 1], numbers[row, place + 1]))

    return points, triangles


def cut_ears(points, metric: Metric):
    """Triangulates the boundary without empty triangles, shortest diagonal first."""
    left = list(range(len(points)))
    triangles = []
    while len(left) > 3:
        best = None
        for at, middle in enumerate(left):
            before, after = left[at - 1], left[(at + 1) % len(left)]
            if area(points[before], points[middle], points[after]) <= 0:
                continue

            rest = left[:at] + left[at + 1:]
            if all(area(points[rest[n - 2]], points[rest[n - 1]], points[rest[n]]) <= 0 for n in range(len(rest))):
                continue

            found = (metric.between(points[before], points[after]), middle, at, (before, middle, after))
            if best is None or found < best:
                best = found

        triangles.append(best[3])
        left.pop(best[2])

    triangles.append(tuple(left))
    return triangles


def edges_of(triangles):
    """(from, to) -> (triangle, opposite corner)."""
    return {(t[k], t[(k + 1) % 3]): (n, t[(k + 2) % 3]) for n, t in enumerate(triangles) for k in range(3)}


def flip_edges(points, triangles, metric: Metric) -> None:
    """Flips edges until the triangulation is Delaunay."""
    while True:
        edges = edges_of(triangles)
        touched = set()
        for (i, j), (first, left) in sorted(edges.items()):
            if i > j or (j, i) not in edges:
                continue

            second, right = edges[j, i]
            if first in touched or second in touched:
                continue

            a, b, c, d = points[i], points[j], points[left], points[right]
            if area(c, a, d) > 0 and area(c, d, b) > 0 and metric.in_circle(a, b, c, d):
                triangles[first] = (left, i, right)
                triangles[second] = (left, right, j)
                touched |= {first, second}

        if not touched:
            return


def split_longest(points, triangles, metric: Metric) -> bool:
    edges = edges_of(triangles)
    found = []
    for i, j in edges:
        if i < j and (j, i) in edges:
            length = metric.between(points[i], points[j])
            if 9 * length > SPLIT_LIMIT:
                found.append((-length, i, j))

    for _, i, j in sorted(found):
        middle = ((points[i][0] + points[j][0]) // 2, (points[i][1] + points[j][1]) // 2)
        (first, left), (second, right) = edges[i, j], edges[j, i]
        made = [(i, None, left), (None, j, left), (j, None, right), (None, i, right)]
        if any(area(*(middle if v is None else points[v] for v in t)) <= 0 for t in made):
            continue

        number = len(points)
        points.append(middle)
        made = [tuple(number if v is None else v for v in t) for t in made]
        triangles[first], triangles[second] = made[0], made[2]
        triangles += [made[1], made[3]]
        flip_edges(points, triangles, metric)
        return True

    return False


def smooth(points, triangles, fixed: int) -> None:
    """Moves each inner point to the average of its neighbors unless that turns a triangle over."""
    for number in range(fixed, len(points)):
        ring = [t for t in triangles if number in t]
        around = {v for t in ring for v in t if v != number}
        old = points[number]
        points[number] = tuple((2 * sum(points[v][axis] for v in around) + len(around)) // (2 * len(around))
                               for axis in (0, 1))
        if any(area(*(points[v] for v in t)) <= 0 for t in ring):
            points[number] = old


def collapse_shortest(points, triangles, metric: Metric, fixed: int) -> bool:
    """Merges the inner point of the shortest short edge into the other end."""
    found = []
    for i, j in edges_of(triangles):
        if i >= fixed:
            length = metric.between(points[i], points[j])
            if 9 * length < COLLAPSE_LIMIT:
                found.append((length, i, j))

    for _, gone, kept in sorted(found):
        ring = [t for t in triangles if gone in t and kept not in t]
        moved = [tuple(kept if v == gone else v for v in t) for t in ring]
        if any(area(*(points[v] for v in t)) <= 0 for t in moved):
            continue

        # The last point takes the free number.
        last = len(points) - 1
        triangles[:] = [t for t in triangles if gone not in t] + moved
        triangles[:] = [tuple(gone if v == last else v for v in t) for t in triangles]
        points[gone] = points[last]
        points.pop()
        flip_edges(points, triangles, metric)
        return True

    return False


def triangulate(factors):
    if factors[0] == factors[2]:
        return regular_grid(factors[0])

    metric = Metric(factors)
    points = boundary(factors)
    fixed = len(points)
    triangles = cut_ears(points, metric)
    flip_edges(points, triangles, metric)
    for _ in range(ROUNDS):
        changed = False
        while len(triangles) + 2 <= factors[0] ** 2 and split_longest(points, triangles, metric):
            changed = True

        before = list(points)
        smooth(points, triangles, fixed)
        flip_edges(points, triangles, metric)
        while collapse_shortest(points, triangles, metric, fixed):
            changed = True

        if not changed and points == before:
            break

    return points, triangles


def check(factors, points, triangles) -> None:
    corners = [[points[v] for v in t] for t in triangles]
    assert all(area(*t) > 0 for t in corners), factors
    assert sum(area(*t) for t in corners) == UNIT * UNIT, factors
    assert len(triangles) <= factors[0] ** 2 and len(points) <= (factors[0] + 1) * (factors[0] + 2) // 2, factors
    assert {v for t in triangles for v in t} == set(range(len(points))), factors


def stream(points, triangles):
    """Orders the triangles for the immediate table. Returns the vertex and the other two corners per entry."""
    for axis in range(6):
        sign = 1 if axis < 3 else -1

        def place(n):
            total = [sum(points[v][k] for v in triangles[n]) for k in (0, 1)]
            total.append(3 * UNIT - total[0] - total[1])
            return sign * total[axis % 3]

        for start in sorted(range(len(triangles)), key=lambda n: (place(n), n))[:6]:
            first = triangles[start]
            entries = [(first[0], 0, 0), (first[1], 0, 0), (first[2], 0, 1)]
            last = {first[0]: 0, first[1]: 1, first[2]: 2}
            left = set(range(len(triangles))) - {start}
            while left:
                count = len(entries)
                best = None
                for n in left:
                    missing = [v for v in triangles[n] if v not in last or count - last[v] > WINDOW]
                    if len(missing) > 1:
                        continue

                    # Corners that are about to leave the window go first, then the triangles with few open neighbors.
                    oldest = min(last[v] for v in triangles[n] if v not in missing)
                    near = sum(1 for m in left if set(triangles[m]) & set(triangles[n]))
                    found = (len(missing), oldest if count - oldest > 20 else 0, near, place(n), n, missing)
                    if best is None or found < best:
                        best = found

                if best is None:
                    break

                triangle, missing = triangles[best[4]], best[5]
                own = missing[0] if missing else min(triangle, key=lambda v: last[v])
                turn = triangle.index(own)
                entries.append((own, last[triangle[(turn + 1) % 3]], last[triangle[(turn + 2) % 3]]))
                last[own] = count
                left.discard(best[4])

            if not left:
                return entries

    raise AssertionError('no order keeps the corners inside the window')


def check_stream(factors, points, triangles, entries) -> None:
    assert len(entries) == len(triangles) + 2, factors
    drawn = []
    for n, (own, second, third) in enumerate(entries):
        if n > 1:
            assert all(0 < n - other <= WINDOW for other in (second, third)), factors
            triangle = (own, entries[second][0], entries[third][0])
            turn = triangle.index(min(triangle))
            drawn.append(triangle[turn:] + triangle[:turn])

    wanted = []
    for triangle in triangles:
        turn = triangle.index(min(triangle))
        wanted.append(triangle[turn:] + triangle[:turn])

    assert sorted(drawn) == sorted(wanted), factors


def sets(limit: int):
    for z in range(1, limit + 1):
        for y in range(z, limit + 1):
            for x in range(y, limit + 1):
                yield x, y, z


def vertex_word(point) -> int:
    return point[0] | point[1] << 16


def rows(values, text) -> list:
    return ['    ' + ', '.join(text(v) for v in values[at:at + 8]) + ',' for at in range(0, len(values), 8)]


def main() -> None:
    shapes, words, immediate_shapes, immediate_words = [], [], [], []
    for factors in sets(PATCH_FACTOR):
        points, triangles = triangulate(factors)
        check(factors, points, triangles)
        shapes.append(len(points) | len(triangles) << 8)
        words += [vertex_word(point) for point in points]
        words += [t[0] | t[1] << 10 | t[2] << 20 for t in triangles]
        if factors[0] <= IMMEDIATE_FACTOR:
            entries = stream(points, triangles)
            check_stream(factors, points, triangles, entries)
            # These sets come in the same order as sets(IMMEDIATE_FACTOR).
            immediate_shapes.append(len(entries))
            immediate_words += [vertex_word(points[own]) for own, _, _ in entries]
            immediate_words += [n | second << 10 | third << 20 for n, (_, second, third) in enumerate(entries)]

    everything = shapes + words + immediate_shapes + immediate_words
    digest = hashlib.sha256(struct.pack(f'<{len(everything)}I', *everything)).hexdigest()
    text = '\n'.join([
        '#pragma once',
        '',
        '#include <Base/Types.h>',
        '',
        '// Polyte patch tables (Docs/Design/Polyte section 13.5). Generated by',
        '// Tools/PolytePatchTable/generate.py — do not edit. SHA-256',
        f'// {digest}.',
        'namespace rocks::render::detail {',
        '',
        '// Factors x >= y >= z, x fastest. Vertex count | triangle count << 8.',
        f'inline constexpr uint16 PolytePatchShapes[{len(shapes)}] = {{',
        *rows(shapes, str),
        '};',
        '',
        '// Per set: vertices (x | y << 16), then triangles (three 10 bit vertex numbers).',
        f'inline constexpr uint32 PolytePatchWords[{len(words)}] = {{',
        *rows(words, lambda v: f'{v:#x}'),
        '};',
        '',
        '// The same for immediate patches. The vertex count equals the triangle count.',
        f'inline constexpr uint8 PolyteImmediatePatchShapes[{len(immediate_shapes)}] = {{',
        *rows(immediate_shapes, str),
        '};',
        '',
        f'inline constexpr uint32 PolyteImmediatePatchWords[{len(immediate_words)}] = {{',
        *rows(immediate_words, lambda v: f'{v:#x}'),
        '};',
        '',
        '} // namespace rocks::render::detail',
        '',
    ])
    OUTPUT.write_bytes(text.encode('utf-8'))
    print(f'wrote {OUTPUT} sha256 {digest}')
    print(f'{len(words)} patch words, {len(immediate_words)} immediate words, '
          f'{sum(s >> 8 for s in shapes)} triangles of {sum(f[0] ** 2 for f in sets(PATCH_FACTOR))}, '
          f'{sum(immediate_shapes)} immediate triangles, '
          f'largest {max(s & 255 for s in shapes)} vertices and {max(s >> 8 for s in shapes)} triangles')


if __name__ == '__main__':
    main()
