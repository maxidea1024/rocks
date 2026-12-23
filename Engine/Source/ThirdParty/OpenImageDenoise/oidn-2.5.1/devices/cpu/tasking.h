// Copyright 2009 Intel Corporation
// SPDX-License-Identifier: Apache-2.0

// Rocks: the TBB backend is replaced by a parallel-for function of the caller (oidnSetDeviceParallelFor). Without one, every
// loop runs on the calling thread. The split never affects the results: no loop body reads what another iteration writes.

#pragma once

#include "common/common.h"

OIDN_NAMESPACE_BEGIN

  // Parallel-for function of a device
  struct Tasking
  {
    OIDNParallelForFunction function = nullptr;
    void* userPtr = nullptr;

    // Tasking of the device whose operation runs on this thread
    static const Tasking*& current();
  };

  // Makes the tasking of a device current while its operation runs
  class TaskingScope
  {
  public:
    explicit TaskingScope(const Tasking& tasking) : previous(Tasking::current()) { Tasking::current() = &tasking; }
    ~TaskingScope() { Tasking::current() = previous; }

    TaskingScope(const TaskingScope&) = delete;
    TaskingScope& operator =(const TaskingScope&) = delete;

  private:
    const Tasking* previous;
  };

  void parallel_for_range(size_t count, void* bodyPtr, OIDNParallelForBody body);

  template<typename T0, typename F>
  oidn_inline void parallel_for(const T0& D0, const F& f)
  {
    parallel_for_range(size_t(D0), const_cast<F*>(&f), [](void* bodyPtr, size_t begin, size_t end)
    {
      const F& func = *static_cast<const F*>(bodyPtr);
      for (size_t i = begin; i < end; ++i)
        func(T0(i));
    });
  }

  template<typename T0, typename T1, typename F>
  oidn_inline void parallel_for(const T0& D0, const T1& D1, const F& f)
  {
    parallel_for(size_t(D0) * size_t(D1), [&](size_t i)
    {
      f(T0(i / size_t(D1)), T1(i % size_t(D1)));
    });
  }

OIDN_NAMESPACE_END
