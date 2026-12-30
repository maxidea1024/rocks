// Copyright 2018 Intel Corporation
// SPDX-License-Identifier: Apache-2.0

#include "cpu_autoexposure.h"
#include "cpu_autoexposure_ispc.h"
#include "cpu_common.h"

OIDN_NAMESPACE_BEGIN

  CPUAutoexposure::CPUAutoexposure(CPUEngine* engine, const ImageDesc& srcDesc)
    : Autoexposure(srcDesc),
      engine(engine)
  {}

  void CPUAutoexposure::submitKernels(const Ref<CancellationToken>& ct)
  {
    if (!src)
      throw std::logic_error("autoexposure source not set");
    if (!dst)
      throw std::logic_error("autoexposure destination not set");

    // Downsample the image to minimize sensitivity to noise
    ispc::ImageAccessor srcAcc = *src;
    float* dstPtr = getDstPtr();

    engine->submitFunc([=, this]()
    {
      // Compute the average log luminance of the downsampled image
      // Rocks: one sum per row of bins, added in row order, so the split across threads does not matter
      using Sum = std::pair<float, int>;
      std::vector<Sum> rowSums(numBinsH, Sum(0.f, 0));

      parallel_for(numBinsH, [&](int i)
      {
        Sum& sum = rowSums[i];
        for (int j = 0; j < numBinsW; ++j)
        {
          // Compute the average luminance in the current bin
          const int beginH = int(ptrdiff_t(i)   * srcAcc.H / numBinsH);
          const int beginW = int(ptrdiff_t(j)   * srcAcc.W / numBinsW);
          const int endH   = int(ptrdiff_t(i+1) * srcAcc.H / numBinsH);
          const int endW   = int(ptrdiff_t(j+1) * srcAcc.W / numBinsW);

          const float L = ispc::autoexposureDownsample(srcAcc, beginH, endH, beginW, endW);

          // Accumulate the log luminance
          if (L > eps)
          {
            sum.first += ispc::autoexposureLog(L);
            sum.second++;
          }
        }
      });

      Sum sum(0.f, 0);
      for (const Sum& rowSum : rowSums)
      {
        sum.first  += rowSum.first;
        sum.second += rowSum.second;
      }

      *dstPtr = (sum.second > 0) ? (key / ispc::autoexposureExp(sum.first / float(sum.second))) : 1.f;
    }, ct);
  }

OIDN_NAMESPACE_END