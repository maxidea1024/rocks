#include "PolyteWindowOrder.h"

#include <Shared/PolyteLayout.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_window_order {

constexpr uint32 Window = polyte_layout::PolyteVertexWindow;
constexpr uint32 MaxVertices = PolyteClusterMaxVertices;
constexpr uint16 NoVertex = 0xffff;

class Orderer {
public:
    Orderer(Span<const uint8> triangles, Span<const uint16> sections, Span<const uint8> chosen,
            WindowOrder& out) noexcept
        : triangles_(triangles), sections_(sections), chosen_(chosen), out_(out) {
        for (uint16& place : places_) {
            place = NoVertex;
        }
    }

    void Run() noexcept {
        out_.vertexCount = 0;
        out_.triangleCount = 0;
        const uint32 count = static_cast<uint32>(chosen_.Size());
        for (uint32 begin = 0; begin < count;) {
            uint32 end = begin + 1;
            while (end < count && sections_[chosen_[end]] == sections_[chosen_[begin]]) {
                ++end;
            }

            for (uint32 step = begin; step < end; ++step) {
                const uint32 best = Best(begin, end);
                placed_[best] = true;
                Append(chosen_[best]);
            }

            begin = end;
        }
    }

private:
    // 창 안의 정점을 많이 쓰는 삼각형이 먼저다. 곧 창을 벗어날 정점일수록 점수가 크다. 점수가
    // 같으면 앞의 것이다.
    uint32 Best(uint32 begin, uint32 end) const noexcept {
        uint32 best = end;
        uint32 bestScore = 0;
        for (uint32 index = begin; index < end; ++index) {
            if (placed_[index]) {
                continue;
            }

            uint32 score = 1;
            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint16 place = places_[triangles_[chosen_[index] * 3u + corner]];
                const uint32 age = out_.vertexCount - place;
                score += place != NoVertex && age < Window ? Window * 2 + age : 0;
            }

            if (score > bestScore) {
                bestScore = score;
                best = index;
            }
        }

        return best;
    }

    void Append(uint32 triangle) noexcept {
        uint16* corners[3] = {};
        uint32 total = out_.vertexCount;
        for (uint32 corner = 0; corner < 3; ++corner) {
            corners[corner] = &places_[triangles_[triangle * 3 + corner]];
            total += *corners[corner] == NoVertex ? 1 : 0;
        }

        // 새 정점을 더하면 다른 꼭짓점이 창을 벗어날 수 있으므로 바뀌지 않을 때까지 본다.
        for (uint32 corner = 0; corner < 3;) {
            if (*corners[corner] != NoVertex && total - *corners[corner] > Window) {
                *corners[corner] = NoVertex;
                ++total;
                corner = 0;
            } else {
                ++corner;
            }
        }

        const uint32 number = out_.triangleCount++;
        out_.sources[number] = static_cast<uint8>(triangle);
        for (uint32 corner = 0; corner < 3; ++corner) {
            if (*corners[corner] == NoVertex) {
                out_.vertices[out_.vertexCount] = triangles_[triangle * 3 + corner];
                *corners[corner] = static_cast<uint16>(out_.vertexCount++);
            }

            out_.corners[number][corner] = *corners[corner];
        }
    }

    Span<const uint8> triangles_;
    Span<const uint16> sections_;
    Span<const uint8> chosen_;
    WindowOrder& out_;
    uint16 places_[MaxVertices];
    bool placed_[PolyteClusterMaxTriangles] = {};
};

} // namespace polyte_window_order

} // namespace

void OrderForWindow(Span<const uint8> triangles, Span<const uint16> sections,
                    Span<const uint8> chosen, WindowOrder& out) noexcept {
    polyte_window_order::Orderer(triangles, sections, chosen, out).Run();
}

} // namespace rocks::polyte_build
