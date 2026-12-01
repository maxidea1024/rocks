#pragma once

#include <TextLayout/FontTypes.h>
#include <TextLayout/ParagraphGlyph.h>
#include <TextLayout/TextLayoutModel.h>

namespace rocks::text {

// ShapeParagraphRuns의 결과다(Docs/Design/UiToolkit 27.6절).
// - clusters: 논리 순서 클러스터(모두 hasMetrics — ascent = 그 run 글꼴 ascender, descent = 그 글꼴
//   lineHeight − ascender, 객체는 run 값). 경계·BiDi 수준·줄바꿈은 문단 전체로 찾았다.
// - glyphs: 클러스터 순(같은 클러스터 안은 시각 순서) 글리프.
// - clusterRuns: 클러스터마다 그 run 번호, runMetrics: run마다 글꼴 metrics(객체 run은 0).
// - paragraph: 기본 글꼴 metrics(문단 기준선·빈 줄 값).
// - rightToLeft: 문단 기본 방향(옵션 direction, Auto면 첫 강한 문자 — 레이블 배치의 기본 방향).
struct ShapedParagraph {
    explicit ShapedParagraph(Allocator& allocator) noexcept
        : clusters(allocator), glyphs(allocator), clusterRuns(allocator), runMetrics(allocator) {
    }

    Array<TextCluster> clusters;
    Array<ParagraphGlyph> glyphs;
    Array<usize> clusterRuns;
    Array<FontMetrics> runMetrics;
    FontMetrics paragraph{};
    bool rightToLeft = false;
};

} // namespace rocks::text
