#include <IgnisCore/Sky/TraceBakeSky.h>

#include <IgnisCore/Estimate/BakePathEstimator.h>
#include <IgnisCore/Estimate/BakeRadianceSum.h>
#include <IgnisCore/Estimate/BakeRayCandidate.h>
#include <IgnisCore/Estimate/BakeSequence.h>

namespace rocks::ignis {

BakeSkySample TraceBakeSky(const BakeTraceScene& trace, const BakeLighting& lighting,
                           const BakeRayQuery& query, const BakeSkyMedium& medium,
                           const BakeSkyRay& skyRay) noexcept {
    const Vec3 zero(0.0f, 0.0f, 0.0f);
    const BakeRay& ray = skyRay.ray;
    BakeSkySample out;
    BakeRayCandidate last;
    bool hasLast = false;
    uint32 layers = 0;
    for (;;) {
        const BakeRayHit hit = query.TraceVisible(ray, hasLast ? &last : nullptr);
        if (!hit.IsHit()) {
            break;
        }

        const BakeRayCandidate at{hit.distance, hit.instance, hit.triangle, hit.weightB,
                                  hit.weightC};
        const uint32 combo = trace.ComboOf(hit.instance, hit.triangle);
        const bool isLayer =
            IsTranslucentBakeBlend(trace.Scene().materialSurfaces[combo].blendMode);
        // 두 삼각형이 나누는 변을 지나면 한 층이 두 번 온다.
        const bool isRepeated = isLayer && hasLast && trace.IsSameCrossing(last, at);
        last = at;
        hasLast = true;
        if (isRepeated) {
            continue;
        }

        if (isLayer && layers == BakeMaxSkyLayers) {
            out.transmittance = zero;
            out.overflowRays = 1;
            break;
        }

        if (!isLayer && medium.IsBackdrop(combo)) {
            const Vec3d front = trace.FrontOf(hit.instance, hit.triangle);
            out.backdrop.instance = hit.instance;
            out.backdrop.triangle = hit.triangle;
            out.backdrop.materialCombo = combo;
            out.backdrop.weightB = hit.weightB;
            out.backdrop.weightC = hit.weightC;
            out.backdrop.isFront = Dot(front, Vec3d(ray.direction)) <= 0.0;
            break;
        }

        const BakeMediumSample air = medium.Evaluate(ray.direction, hit.distance);
        if (isLayer) {
            const BakeVisibleLayer layer = trace.VisibleLayer(at);
            out.radiance += out.transmittance *
                            (air.scattering * layer.coverage + air.transmittance * layer.emission);
            out.transmittance = out.transmittance * layer.background;
            ++layers;
            if (out.transmittance == zero) {
                break;
            }

            continue;
        }

        const BakeSurfacePoint surface =
            trace.EvaluateHit(hit, ray.direction, BakeSurfaceView::Visible);
        BakeReflectedSample reflected;
        if (!skyRay.isEmissiveOnly) {
            const BakePathEstimator estimator(trace, lighting, query);
            reflected = estimator.EstimateReflected(surface, hit.distance, medium,
                                                    BakeSequence(skyRay.seed, skyRay.sampleIndex));
        }

        out.overflowRays += reflected.overflowRays;
        out.isValid = reflected.isValid;
        out.radiance +=
            out.transmittance *
            (air.scattering + air.transmittance * (surface.emissive + reflected.radiance));
        out.transmittance = zero;
        break;
    }

    out.isValid = out.isValid && IsBakeRadiance(out.radiance) && IsBakeRadiance(out.transmittance);
    return out;
}

} // namespace rocks::ignis
