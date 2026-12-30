// Copyright 2009 Intel Corporation
// SPDX-License-Identifier: Apache-2.0

#include "tasking.h"
#include <exception>
#include <mutex>

OIDN_NAMESPACE_BEGIN

  namespace
  {
    // Carries the first exception of a loop body across the caller's function, which must not see exceptions
    struct GuardedBody
    {
      void* bodyPtr;
      OIDNParallelForBody body;
      std::mutex mutex;
      std::exception_ptr error;

      static void run(void* userPtr, size_t begin, size_t end)
      {
        GuardedBody& self = *static_cast<GuardedBody*>(userPtr);
        try
        {
          self.body(self.bodyPtr, begin, end);
        }
        catch (...)
        {
          std::lock_guard<std::mutex> lock(self.mutex);
          if (!self.error)
            self.error = std::current_exception();
        }
      }
    };
  }

  const Tasking*& Tasking::current()
  {
    static thread_local const Tasking* tasking = nullptr;
    return tasking;
  }

  void parallel_for_range(size_t count, void* bodyPtr, OIDNParallelForBody body)
  {
    const Tasking* tasking = Tasking::current();
    if (count <= 1 || !tasking || !tasking->function)
    {
      if (count > 0)
        body(bodyPtr, 0, count);
      return;
    }

    GuardedBody guarded{bodyPtr, body, {}, {}};
    tasking->function(tasking->userPtr, count, &guarded, &GuardedBody::run);
    if (guarded.error)
      std::rethrow_exception(guarded.error);
  }

OIDN_NAMESPACE_END
