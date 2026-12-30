// Copyright 2018 Intel Corporation
// SPDX-License-Identifier: Apache-2.0

#include "color.h"
#include "exception.h"

OIDN_NAMESPACE_BEGIN

  constexpr float TransferFunction::yMax;

  TransferFunction::TransferFunction(Type type)
    : type(type)
  {
    // Rocks: the C runtime logarithm depends on the CPU, so the value of log(yMax + 1) is written out. The other curves
    // belong to the RT filter, which is not imported.
    if (type != Type::Linear && type != Type::Log)
      throw Exception(Error::InvalidArgument, "unsupported transfer function");
    const float xMax = type == Type::Log ? 11.0898818f : yMax;
    normScale    = 1./xMax;
    rcpNormScale = xMax;
  }

OIDN_NAMESPACE_END
