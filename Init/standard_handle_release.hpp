#pragma once

#include <stdint.h>

namespace init {

template<typename Handle, typename Get, typename Close, typename Report>
bool release_standard_handles(Get get, Close close, Report report) {
  Handle handles[3]{};
  bool found[3]{};
  bool success = true;
  for (unsigned i = 0; i < 3; ++i) {
    const uint32_t status = get(i, handles[i]);
    found[i] = status == 0;
    if (!found[i]) {
      success = false;
      report(i, status, true);
    }
  }
  for (unsigned i = 0; i < 3; ++i) {
    if (!found[i]) continue;
    bool duplicate = false;
    for (unsigned j = 0; j < i; ++j)
      if (found[j] && handles[j] == handles[i]) duplicate = true;
    if (duplicate) continue;
    const uint32_t status = close(handles[i]);
    if (status != 0) {
      success = false;
      report(i, status, false);
    }
  }
  return success;
}

}
