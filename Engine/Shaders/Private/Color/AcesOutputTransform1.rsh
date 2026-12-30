// ACES 1.3 출력 변환이다(Docs/Design/Renderer 51.8.4절 PP5a, UE ACES/ACES_v1.3.ush): 색역 압축 → RRT 손질(glow·red·채도)
// → SSTS 톤 곡선. 식은 ACES v1.3(https://github.com/ampas/aces-dev/tree/v1.3)이고, 곡선의 계수는 C++
// Renderer/AcesTransform.h MakeAces1ToneCurve가 만든다.
//
// License Terms for Academy Color Encoding System Components
//
// Academy Color Encoding System (ACES) software and tools are provided by the Academy under the following terms and
// conditions: A worldwide, royalty-free, non-exclusive right to copy, modify, create derivatives, and use, in source
// and binary forms, is hereby granted, subject to acceptance of this license.
//
// Copyright (c) 2015 Academy of Motion Picture Arts and Sciences (A.M.P.A.S.). Portions contributed by others as
// indicated. All rights reserved.
//
// Performance of any of the aforementioned acts indicates acceptance to be bound by the following terms and
// conditions:
//
//  * Copies of source code, in whole or in part, must retain the above copyright notice, this list of conditions and
//    the Disclaimer of Warranty.
//  * Use in binary form must retain the above copyright notice, this list of conditions and the Disclaimer of
//    Warranty in the documentation and/or other materials provided with the distribution.
//  * Nothing in this license shall be deemed to grant any rights to trademarks, copyrights, patents, trade secrets or
//    any other intellectual property of A.M.P.A.S. or any contributors, except as expressly stated herein.
//  * Neither the name "A.M.P.A.S." nor the name of any other contributors to this software may be used to endorse or
//    promote products derivative of or based on this software without express prior written permission of A.M.P.A.S.
//    or the contributors, as appropriate.
//
// This license shall be construed pursuant to the laws of the State of California, and any disputes related thereto
// shall be subject to the jurisdiction of the courts therein.
//
// Disclaimer of Warranty: THIS SOFTWARE IS PROVIDED BY A.M.P.A.S. AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED
// WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
// PURPOSE, AND NON-INFRINGEMENT ARE DISCLAIMED. IN NO EVENT SHALL A.M.P.A.S., OR ANY CONTRIBUTORS OR DISTRIBUTORS, BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, RESITUTIONARY, OR CONSEQUENTIAL DAMAGES
// (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR
// BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR
// TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.
//
// WITHOUT LIMITING THE GENERALITY OF THE FOREGOING, THE ACADEMY SPECIFICALLY DISCLAIMS ANY REPRESENTATIONS OR
// WARRANTIES WHATSOEVER RELATED TO PATENT OR OTHER INTELLECTUAL PROPERTY RIGHTS IN THE ACADEMY COLOR ENCODING SYSTEM,
// OR APPLICATIONS THEREOF, HELD BY PARTIES OTHER THAN A.M.P.A.S.,WHETHER DISCLOSED OR UNDISCLOSED.
#pragma once

#include "/Engine/Private/Color/FilmicToneCurve.rsh"

struct Aces1Parameters {
    // log10으로 잰 곡선의 시작 x·y와 끝 x·y다.
    float4 ends;
    // log10 중간 x, 색역 압축의 정도, 곡선의 시작·끝 휘도(nit)다.
    float4 middle;
    // 아래·위 B-spline의 계수 넷과, 다섯째 계수 둘(x 아래, y 위)이다.
    float4 low;
    float4 high;
    float2 last;
};

static const float AcesHalfMaximum = 65504.0;
// 색역 압축의 끝과 시작(청록·자홍·노랑 거리)과 세기다.
static const float3 AcesGamutLimit = float3(1.147, 1.264, 1.312);
static const float3 AcesGamutThreshold = float3(0.815, 0.803, 0.880);
static const float AcesGamutPower = 1.2;
static const float AcesRedWidth = 135.0;
static const float AcesMinLuminance = 1.0e-10;

// 무채색에서 가장 큰 채널까지의 거리를 색역 안으로 누른다.
float3 AcesCompressDistance(float3 reach) {
    const float3 span = AcesGamutLimit - AcesGamutThreshold;
    const float3 ratio = pow((1.0 - AcesGamutThreshold) / span, -AcesGamutPower);
    const float3 scale = span / pow(ratio - 1.0, 1.0 / AcesGamutPower);
    const float3 excess = max(reach - AcesGamutThreshold, 0.0) / scale;
    const float3 compressed =
        AcesGamutThreshold + scale * excess / pow(1.0 + PowPositive(excess, AcesGamutPower), 1.0 / AcesGamutPower);
    return lerp(reach, compressed, step(AcesGamutThreshold, reach));
}

// ACES 1.3 Reference Gamut Compression이다. AP0 밖의 색은 그대로다(뒤에서 잘린다).
float3 AcesCompressReferenceGamut(float3 colorAP0) {
    const float3 ap1 = mul(AP0ToAP1, colorAP0);
    const float achromatic = max(ap1.r, max(ap1.g, ap1.b));
    float3 compressed = ap1;
    if (achromatic >= AcesMinLuminance && min(colorAP0.r, min(colorAP0.g, colorAP0.b)) >= 0.0) {
        compressed = achromatic - AcesCompressDistance((achromatic - ap1) / achromatic) * achromatic;
    }

    return mul(AP1ToAP0, compressed);
}

// 폭 AcesRedWidth(도)의 cubic B-spline이다. 가운데가 1이다.
float AcesRedWeight(float hue) {
    const float position = (hue + 0.5 * AcesRedWidth) * 4.0 / AcesRedWidth;
    const float knot = floor(position);
    const float t = position - knot;
    const float t2 = t * t;
    const float t3 = t2 * t;
    float weight = 0.0;
    if (position > 0.0 && position < 4.0) {
        if (knot < 0.5) {
            weight = t3;
        } else if (knot < 1.5) {
            weight = 1.0 + 3.0 * (t + t2 - t3);
        } else if (knot < 2.5) {
            weight = 4.0 - 6.0 * t2 + 3.0 * t3;
        } else {
            weight = 1.0 - 3.0 * t + 3.0 * t2 - t3;
        }
    }

    return weight / 6.0 * 1.5;
}

// 톤 곡선 앞의 손질이다. 입력은 AP0, 출력은 AP1이다.
float3 AcesSweeten(float3 colorAP0) {
    const float saturation = RocksAcesSaturation(colorAP0);
    const float glow = 0.05 * RocksAcesSigmoidShaper((saturation - 0.4) / 0.2);
    float3 color = colorAP0 * (1.0 + RocksAcesGlowForward(RocksAcesYc(colorAP0), glow, 0.08));
    const float weight = AcesRedWeight(RocksAcesCenterHue(RocksAcesHue(color), 0.0));
    color.r += weight * saturation * (0.03 - color.r) * (1.0 - 0.82);
    const float3 ap1 = clamp(mul(AP0ToAP1, max(color, 0.0)), 0.0, AcesHalfMaximum);
    return lerp(dot(ap1, AP1LuminanceWeights), ap1, 0.96);
}

// 장면 값 → 휘도(nit)다.
float AcesToneSpline(float value, Aces1Parameters aces) {
    const float logX = log10(max(value, AcesMinLuminance));
    const bool below = logX < aces.middle.x;
    const float start = below ? aces.ends.x : aces.middle.x;
    const float end = below ? aces.middle.x : aces.ends.z;
    const float position = clamp(3.0 * (logX - start) / (end - start), 0.0, 3.0);
    const float knot = min(floor(position), 2.0);
    const float t = position - knot;
    const float4 first = below ? aces.low : aces.high;
    const float last = below ? aces.last.x : aces.last.y;
    float3 c = first.xyz;
    if (knot > 1.5) {
        c = float3(first.zw, last);
    } else if (knot > 0.5) {
        c = first.yzw;
    }

    const float logY = (0.5 * c.x - c.y + 0.5 * c.z) * t * t + (c.y - c.x) * t + 0.5 * (c.x + c.y);
    return pow(10.0, logY);
}

// 장면 색(선형 AP0 — 배율을 곱한 뒤)을 화면 색(선형 AP1, nit)으로 옮긴다. 가장 어두운 값은 0이 된다.
float3 AcesOutputTransform1(float3 colorAP0, Aces1Parameters aces) {
    const float3 compressed = lerp(colorAP0, AcesCompressReferenceGamut(colorAP0), aces.middle.y);
    const float3 scene = AcesSweeten(compressed);
    const float3 nits =
        float3(AcesToneSpline(scene.r, aces), AcesToneSpline(scene.g, aces), AcesToneSpline(scene.b, aces));
    return saturate((nits - aces.middle.z) / (aces.middle.w - aces.middle.z)) * aces.middle.w;
}
